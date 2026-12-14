/********************************** (C) COPYRIGHT *******************************
* File Name          : d30_print.c
* Description        : CH32V208 BLE Central -> D30 标签打印机
*
* 协议参考：d:/CH582F-ST7789/docs/D30_BLE_PROTOCOL.md
*   MAC      : 30:19:69:74:22:D8 (Public, 小端数组)
*   Service  : 0xFF00
*   Write    : 0xFF02 (ATT Write Request，等 WRITE_RSP 再发下一包)
*   Notify   : 0xFF03 (CCCD 0x2902 = 0x0001)
*   Payload  : ESC7 + ESC@/GSv0 + 96x400 1-bit raster + ESCd0
*
* 本文件不改变手机用的 Peripheral 角色；Central 角色在首次菜单打印时懒启动。
*******************************************************************************/
#include "d30_print.h"
#include "CONFIG.h"
#include "HAL.h"
#include "board_io.h"
#include "sys_time.h"
#include "net_app.h"
#include "label_report.h"
#include "ble_link.h"
#include "d30_cn_glyphs.h"

#include <stdio.h>
#include <string.h>

/* WCH 库内部符号：组合角色下需要手动重跑 GAP_DeviceInit(role=12)。
 * wchble.h 未导出这些声明，按 libwchble.a 的反汇编签名声明。 */
extern bStatus_t GAP_DeviceInit(uint8_t taskID, uint8_t profileRole, uint8_t maxScanRes,
                                uint8_t *pIRK, uint8_t *pSRK, uint32_t *pSignCounter);
extern uint8_t  gapRole_IRK[16];
extern uint8_t  gapRole_SRK[16];
extern uint32_t gapRole_signCounter;
extern uint8_t  gapMaxScanRes;
extern uint16_t l2capMtuSize;      /* libwchble.a 内部：L2CAP 当前 MTU */

/* ---------------- D30 协议常量 ---------------- */
#define D30_SVC_UUID              0xFF00
#define D30_WRITE_UUID            0xFF02
#define D30_NOTIFY_UUID           0xFF03
#define D30_CCCD_UUID             0x2902

#define RASTER_W_BYTES            12        /* 96 px / 8 */
#define RASTER_H_LINES            400       /* 50 mm 纸 */
#define RASTER_SIZE               (RASTER_W_BYTES * RASTER_H_LINES)
#define PAYLOAD_MAX               (5 + 10 + RASTER_SIZE + 3)

#define DISC_SCAN_DURATION        2400      /* 0.625 ms 单位 -> 1.5 s */
#define DISC_MODE                 DEVDISC_MODE_ALL
#define DISC_ACTIVE_SCAN          TRUE
#define DISC_WHITE_LIST           FALSE

#define CONN_INT_MIN              6         /* 7.5 ms */
#define CONN_INT_MAX              24        /* 30 ms */
#define CONN_LATENCY              0
#define CONN_TIMEOUT              600       /* 6 s */

#define LINK_TIMEOUT_TICKS        16000     /* 10 s */
#define SVC_DISC_DELAY_TICKS      1600      /* 1 s */
#define WRITE_CCCD_DELAY_TICKS    1600
#define SEND_NEXT_DELAY_TICKS     4         /* 2.5 ms */
#define FAST_SEND_DELAY_TICKS     1         /* 0.625 ms，快速模式包间延时 */
#define SCAN_RETRY_MAX            3

#define EVT_START_DEVICE          0x0001
#define EVT_START_DISCOVERY       0x0002
#define EVT_LINK_TIMEOUT          0x0004
#define EVT_START_SVC_DISC        0x0008
#define EVT_WRITE_CCCD            0x0010
#define EVT_SEND_NEXT             0x0020
#define EVT_PRINT_TIMEOUT         0x0040

#define PRINT_TIMEOUT_TICKS       32000     /* 20 s：打印完成后释放忙标志的兜底 */

#define D30_DETAIL_NUM            6
#define D30_DETAIL_LEN            40

/* ---------------- 状态 ---------------- */
enum
{
    D30_STATE_IDLE = 0,
    D30_STATE_INIT,
    D30_STATE_SCANNING,
    D30_STATE_CONNECTING,
    D30_STATE_CONNECTED
};

enum
{
    D30_DISC_IDLE = 0,
    D30_DISC_SVC,
    D30_DISC_CHARS,
    D30_DISC_CCCD
};

static uint8_t  s_task           = INVALID_TASK_ID;
static uint8_t  s_role_started   = 0;
static uint8_t  s_state          = D30_STATE_IDLE;
static uint8_t  s_disc           = D30_DISC_IDLE;
static uint16_t s_conn           = GAP_CONNHANDLE_INIT;

/* 显示 MAC 30:19:69:74:22:D8，WCH 栈用小端数组 */
static uint8_t  s_peer_addr[B_ADDR_LEN] = {0xD8, 0x22, 0x74, 0x69, 0x19, 0x30};
static uint8_t  s_found         = 0;
static uint8_t  s_want_scan     = 0;
static uint8_t  s_scan_retry    = 0;
static uint8_t  s_busy          = 0;
static uint8_t  s_ready         = 0;
static uint8_t  s_printing      = 0;
static uint8_t  s_result        = 0;        /* 1=成功 2=失败 */
static int8_t   s_rssi          = 0;
static uint16_t s_noti_0101     = 0;        /* D30 打印中持续回的 01 01 计数 */
static uint8_t  s_noti_logged   = 0;        /* 01 01 只打一条汇总，避免刷屏 */
static uint8_t  s_fast_mode     = 0;        /* 1 = Write Without Response 快速模式 */

static uint16_t s_svc_start      = 0;
static uint16_t s_svc_end        = 0;
static uint16_t s_write_hdl      = 0;
static uint16_t s_notify_hdl     = 0;
static uint16_t s_cccd_hdl       = 0;
static uint16_t s_mtu            = ATT_MTU_SIZE;

static uint8_t  s_raster[RASTER_SIZE];
static uint8_t  s_payload[PAYLOAD_MAX];
static uint16_t s_payload_len    = 0;
static uint16_t s_tx_offset      = 0;
static uint16_t s_chunk_len      = 0;

static char     s_fw[16]         = "V2.9.15";
static char     s_detail[D30_DETAIL_NUM][D30_DETAIL_LEN];

/* ---------------- 前置声明 ---------------- */
static void d30_event_cb(gapRoleEvent_t *pEvent);
static void d30_rssi_cb(uint16_t connHandle, int8_t rssi);
static void d30_hci_cb(uint16_t connHandle, uint16_t maxTxOctets, uint16_t maxRxOctets);
static uint16_t d30_process_event(uint8_t task_id, uint16_t events);
static void d30_start_discovery(void);
static void d30_start_svc_discovery(void);
static void d30_discover_chars(void);
static void d30_discover_cccd(void);
static void d30_write_cccd(void);
static void d30_send_next_chunk(void);
static void d30_process_gatt(gattMsgEvent_t *pMsg);
static void d30_gatt_discovery(gattMsgEvent_t *pMsg);
static void d30_build_payload(void);
static void d30_set_pixel(uint16_t x, uint16_t y);
static void d30_draw_text(uint16_t x, uint16_t y, const char *s, uint8_t scale);
static uint8_t d30_font_index(uint8_t ch);
static void d30_refresh_detail(void);
static void d30_dump_hex(const uint8_t *p, uint16_t len);

/* ---------------- WCH 栈回调结构 ---------------- */
static gapCentralRoleCB_t s_role_cb =
{
    d30_rssi_cb,
    d30_event_cb,
    d30_hci_cb
};

static gapBondCBs_t s_bond_cb =
{
    NULL,
    NULL,
    NULL
};

/* ================================================================== */
/* 5x7 ASCII 字库：字符表顺序必须与点阵一一对应                        */
/* ================================================================== */
static const char s_font_chars[] =
    " 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ%.:-/_+";

static const uint8_t s_font[][7] =
{
    {0x00,0x00,0x00,0x00,0x00,0x00,0x00}, /* space */
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
    {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, /* 2 */
    {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E}, /* 3 */
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
    {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
    {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
    {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, /* A */
    {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}, /* B */
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, /* C */
    {0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}, /* D */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, /* E */
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}, /* F */
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0E}, /* G */
    {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}, /* H */
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, /* I */
    {0x01,0x01,0x01,0x01,0x11,0x11,0x0E}, /* J */
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, /* K */
    {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}, /* L */
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, /* M */
    {0x11,0x19,0x15,0x13,0x11,0x11,0x11}, /* N */
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, /* O */
    {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}, /* P */
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, /* Q */
    {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}, /* R */
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, /* S */
    {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}, /* T */
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, /* U */
    {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}, /* V */
    {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}, /* W */
    {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}, /* X */
    {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}, /* Y */
    {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}, /* Z */
    {0x19,0x19,0x02,0x04,0x08,0x13,0x13}, /* % */
    {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}, /* . */
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, /* : */
    {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}, /* - */
    {0x01,0x01,0x02,0x04,0x08,0x10,0x10}, /* / */
    {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}, /* _ */
    {0x00,0x04,0x04,0x1F,0x04,0x04,0x00}  /* + */
};

static uint8_t d30_font_index(uint8_t ch)
{
    uint8_t i;

    if((ch >= 'a') && (ch <= 'z'))
    {
        ch = (uint8_t)(ch - 'a' + 'A');
    }
    for(i = 0; i < (uint8_t)(sizeof(s_font_chars) - 1); i++)
    {
        if(s_font_chars[i] == (char)ch)
        {
            return i;
        }
    }
    return 0xFF;
}

/* 逻辑画布 400(长) x 96(宽) -> 打印机栅格：
 * dstX = 95 - srcY, dstY = srcX, 1-bit MSB first, 黑=1 */
static void d30_set_pixel(uint16_t x, uint16_t y)
{
    uint16_t dx;
    uint16_t dy;

    if((x >= RASTER_H_LINES) || (y >= 96))
    {
        return;
    }
    dx = (uint16_t)(95 - y);
    dy = x;
    s_raster[(uint16_t)(dy * RASTER_W_BYTES + (dx >> 3))] |=
        (uint8_t)(1u << (7 - (dx & 7)));
}

static void d30_draw_text(uint16_t x, uint16_t y, const char *s, uint8_t scale)
{
    while(s && (*s != 0))
    {
        uint8_t idx = d30_font_index((uint8_t)*s);

        if(idx != 0xFF)
        {
            uint8_t row;
            uint8_t col;

            for(row = 0; row < 7; row++)
            {
                for(col = 0; col < 5; col++)
                {
                    if(s_font[idx][row] & (1u << (4 - col)))
                    {
                        uint8_t dy;
                        uint8_t dx;
                        /* 每个字模像素多画一行一列，数字时间整体加粗 */
                        for(dy = 0; dy <= scale; dy++)
                        {
                            for(dx = 0; dx <= scale; dx++)
                            {
                                d30_set_pixel((uint16_t)(x + col * scale + dx),
                                              (uint16_t)(y + row * scale + dy));
                            }
                        }
                    }
                }
            }
        }
        x = (uint16_t)(x + 6 * scale);
        s++;
    }
}

/* 字符串在 400 点长度方向上的实际宽度（5x7 字库，固定 6 点步进） */
static uint16_t d30_text_width(const char *s, uint8_t scale)
{
    return (uint16_t)(strlen(s) * 6 * scale);
}

static void d30_draw_hline(uint16_t x0, uint16_t x1, uint16_t y)
{
    uint16_t x;

    for(x = x0; x <= x1; x++)
    {
        d30_set_pixel(x, y);
    }
}

static void d30_draw_vline(uint16_t x, uint16_t y0, uint16_t y1)
{
    uint16_t y;

    for(y = y0; y <= y1; y++)
    {
        d30_set_pixel(x, y);
    }
}

static void d30_draw_rect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    d30_draw_hline(x0, x1, y0);
    d30_draw_hline(x0, x1, y1);
    d30_draw_vline(x0, y0, y1);
    d30_draw_vline(x1, y0, y1);
}

static const uint8_t *d30_cn32_lookup(uint16_t code)
{
    uint8_t i;

    for(i = 0; i < (uint8_t)(sizeof(d30_cn32) / sizeof(d30_cn32[0])); i++)
    {
        if(d30_cn32[i].code == code)
        {
            return d30_cn32[i].data;
        }
    }
    return NULL;
}

static const uint8_t *d30_cn24_lookup(uint16_t code)
{
    uint8_t i;

    for(i = 0; i < (uint8_t)(sizeof(d30_cn24) / sizeof(d30_cn24[0])); i++)
    {
        if(d30_cn24[i].code == code)
        {
            return d30_cn24[i].data;
        }
    }
    return NULL;
}

static void d30_draw_glyph1(const uint8_t *data, uint16_t x, uint16_t y,
                            uint8_t w, uint8_t h)
{
    uint16_t row;
    uint8_t  col;
    uint8_t  bytes = (uint8_t)((w + 7) / 8);

    if(data == NULL)
    {
        return;
    }

    for(row = 0; row < h; row++)
    {
        for(col = 0; col < w; col++)
        {
            if(data[row * bytes + (col >> 3)] & (uint8_t)(0x80u >> (col & 7)))
            {
                d30_set_pixel((uint16_t)(x + col), (uint16_t)(y + row));
            }
        }
    }
}

static void d30_draw_cn32(uint16_t code, uint16_t x, uint16_t y)
{
    d30_draw_glyph1(d30_cn32_lookup(code), x, y, 32, 32);
}

static void d30_draw_cn24(uint16_t code, uint16_t x, uint16_t y)
{
    d30_draw_glyph1(d30_cn24_lookup(code), x, y, 24, 24);
}

static void d30_make_datetime(char *ys, char *ms, char *ds, char *ts)
{
    sys_time_t t;

    SYS_TIME_Get(&t);

    snprintf(ys, 6, "%04u", (unsigned int)t.year);
    snprintf(ms, 4, "%u",   (unsigned int)t.month);
    snprintf(ds, 4, "%u",   (unsigned int)t.day);
    snprintf(ts, 9, "%02u:%02u:%02u",
             (unsigned int)(t.hour % 100u),
             (unsigned int)(t.minute % 100u),
             (unsigned int)(t.second % 100u));
}

static void d30_draw_datetime(void)
{
    char     ys[6];
    char     ms[4];
    char     ds[4];
    char     ts[9];
    uint16_t total;
    uint16_t x;

    d30_make_datetime(ys, ms, ds, ts);

    total = (uint16_t)(d30_text_width(ys, 3) + 24 + d30_text_width(ms, 3) + 24 +
                       d30_text_width(ds, 3) + 24 + 18 + d30_text_width(ts, 3));
    x = (total < RASTER_H_LINES) ? (uint16_t)((RASTER_H_LINES - total) / 2) : 0;

    d30_draw_text(x, 60, ys, 3);
    x = (uint16_t)(x + d30_text_width(ys, 3));
    d30_draw_cn24(0x5E74, x, 58);          /* 年 */
    x = (uint16_t)(x + 24);
    d30_draw_text(x, 60, ms, 3);
    x = (uint16_t)(x + d30_text_width(ms, 3));
    d30_draw_cn24(0x6708, x, 58);          /* 月 */
    x = (uint16_t)(x + 24);
    d30_draw_text(x, 60, ds, 3);
    x = (uint16_t)(x + d30_text_width(ds, 3));
    d30_draw_cn24(0x65E5, x, 58);          /* 日 */
    x = (uint16_t)(x + 24 + 18);           /* 日 + 空格 */
    d30_draw_text(x, 60, ts, 3);
}

/* ================================================================== */
/* 标签内容：按参考图输出（不打印 MAC）                                */
/* ================================================================== */
static void d30_build_payload(void)
{
    uint16_t pos = 0;
    unsigned int pct = (unsigned int)Board_Battery_Percent();
    unsigned int mv  = (unsigned int)Board_Battery_mV();

    memset(s_raster, 0, sizeof(s_raster));

    /* 按参考图：外框 + 32x32 标题 + 分隔线 + 24x24 日期时间 */
    d30_draw_rect(2, 2, 397, 93);
    d30_draw_cn32(0x6253, 120, 8);          /* 打 */
    d30_draw_cn32(0x5370, 152, 8);          /* 印 */
    d30_draw_cn32(0x673A, 184, 8);          /* 机 */
    d30_draw_cn32(0x6D4B, 216, 8);          /* 测 */
    d30_draw_cn32(0x8BD5, 248, 8);          /* 试 */
    d30_draw_hline(6, 393, 47);
    d30_draw_hline(6, 393, 48);
    d30_draw_hline(6, 393, 49);
    d30_draw_datetime();

    /* ESC 7 热敏参数 */
    s_payload[pos++] = 0x1B;
    s_payload[pos++] = 0x37;
    s_payload[pos++] = 0x07;
    s_payload[pos++] = 0x64;
    s_payload[pos++] = 0x02;

    /* ESC @ + GS v 0, mode 0, 12 字节/行, 400 行 */
    s_payload[pos++] = 0x1B;
    s_payload[pos++] = 0x40;
    s_payload[pos++] = 0x1D;
    s_payload[pos++] = 0x76;
    s_payload[pos++] = 0x30;
    s_payload[pos++] = 0x00;
    s_payload[pos++] = LO_UINT16(RASTER_W_BYTES);
    s_payload[pos++] = HI_UINT16(RASTER_W_BYTES);
    s_payload[pos++] = LO_UINT16(RASTER_H_LINES);
    s_payload[pos++] = HI_UINT16(RASTER_H_LINES);

    memcpy(&s_payload[pos], s_raster, RASTER_SIZE);
    pos = (uint16_t)(pos + RASTER_SIZE);

    /* ESC d 0 进纸 */
    s_payload[pos++] = 0x1B;
    s_payload[pos++] = 0x64;
    s_payload[pos++] = 0x00;

    s_payload_len = pos;
    s_tx_offset   = 0;
    s_chunk_len   = 0;
    printf("[D30 ] payload built: %u bytes, BAT %u%% / %u mV, FW %s\r\n",
           (unsigned int)s_payload_len, pct, mv, s_fw);
}

/* ================================================================== */
/* 对外 API                                                            */
/* ================================================================== */
void D30_PrintInfo(const char *fw_version)
{
    if(fw_version && *fw_version)
    {
        strncpy(s_fw, fw_version, sizeof(s_fw) - 1);
        s_fw[sizeof(s_fw) - 1] = '\0';
    }

    d30_build_payload();
    s_result = 0;

    if(s_busy || s_printing)
    {
        printf("[D30 ] busy, ignore new print request\r\n");
        return;
    }

    if((s_state == D30_STATE_CONNECTED) && s_ready)
    {
        char archive[512];
        char ts[24];
        int  n = 0;
        uint8_t i;

        SYS_TIME_Format(ts, sizeof(ts));
        n += snprintf(archive + n, sizeof(archive) - n,
                      "网络标签打印机\n时间: %s\n", ts);
        for(i = 0; (i < 6) && (n < (int)sizeof(archive)); i++)
        {
            n += snprintf(archive + n, sizeof(archive) - n,
                          "%s\n", D30_DetailLine(i));
        }
        LABEL_ReportPrint("D30 信息标签", archive);

        s_busy = 0;
        s_printing = 1;
        s_noti_0101 = 0;
        s_noti_logged = 0;
        tmos_start_task(s_task, EVT_PRINT_TIMEOUT, PRINT_TIMEOUT_TICKS);
        tmos_set_event(s_task, EVT_SEND_NEXT);
        return;
    }

    if(!s_role_started)
    {
        uint8_t pairMode = GAPBOND_PAIRING_MODE_NO_PAIRING;
        uint8_t mitm     = FALSE;
        uint8_t ioCap    = GAPBOND_IO_CAP_NO_INPUT_NO_OUTPUT;
        uint8_t bonding  = FALSE;
        uint32_t passkey = 0;
        bStatus_t ci;

        s_task = TMOS_ProcessEventRegister(d30_process_event);

        GATT_InitClient();
        GATT_RegisterForInd(s_task);

        GAP_SetParamValue(TGAP_DISC_SCAN, DISC_SCAN_DURATION);
        GAP_SetParamValue(TGAP_CONN_EST_INT_MIN, CONN_INT_MIN);
        GAP_SetParamValue(TGAP_CONN_EST_INT_MAX, CONN_INT_MAX);
        GAP_SetParamValue(TGAP_CONN_EST_LATENCY, CONN_LATENCY);
        GAP_SetParamValue(TGAP_CONN_EST_SUPERV_TIMEOUT, CONN_TIMEOUT);

        GAPBondMgr_SetParameter(GAPBOND_CENT_DEFAULT_PASSCODE, sizeof(uint32_t), &passkey);
        GAPBondMgr_SetParameter(GAPBOND_CENT_PAIRING_MODE, sizeof(uint8_t), &pairMode);
        GAPBondMgr_SetParameter(GAPBOND_CENT_MITM_PROTECTION, sizeof(uint8_t), &mitm);
        GAPBondMgr_SetParameter(GAPBOND_CENT_IO_CAPABILITIES, sizeof(uint8_t), &ioCap);
        GAPBondMgr_SetParameter(GAPBOND_CENT_BONDING_ENABLED, sizeof(uint8_t), &bonding);

        s_role_started = 1;
        s_state = D30_STATE_INIT;
        s_want_scan = 1;
        ci = GAPRole_CentralInit();
        tmos_set_event(s_task, EVT_START_DEVICE);
        printf("[D30 ] CentralInit=0x%02X, wait StartDevice\r\n", ci);
        return;
    }

    if(s_state == D30_STATE_INIT)
    {
        /* 组合角色下 GAP_DEVICE_INIT_DONE 由 Peripheral 启动时产生，
         * Central 可能收不到；从旧状态恢复时直接允许扫描。 */
        s_state = D30_STATE_IDLE;
    }

    if(s_state == D30_STATE_IDLE)
    {
        s_want_scan = 1;
        s_state = D30_STATE_SCANNING;   /* 扫描已排定，避免重复触发 */
        tmos_set_event(s_task, EVT_START_DISCOVERY);
        printf("[D30 ] scan requested\r\n");
    }
}

void D30_BuildPreview(void)
{
    d30_build_payload();
}

uint8_t D30_PreviewBit(uint16_t lx, uint16_t ly)
{
    uint16_t rx;
    uint16_t ry;

    if((lx >= RASTER_H_LINES) || (ly >= 96))
    {
        return 0;
    }

    /* 反向旋转：逻辑画布 (长,宽) -> 打印机栅格 (宽,长) */
    rx = (uint16_t)(95 - ly);
    ry = lx;
    return (uint8_t)((s_raster[(uint16_t)(ry * RASTER_W_BYTES + (rx >> 3))] >>
                      (7 - (rx & 7))) & 1u);
}

void D30_SetFastMode(uint8_t on)
{
    s_fast_mode = on ? 1 : 0;
    printf("[D30 ] fast mode = %s\r\n", s_fast_mode ? "ON" : "OFF");
}

uint8_t D30_FastMode(void)
{
    return s_fast_mode;
}

const char *D30_StatusText(void)
{
    if(s_printing)                              return "PRINT";
    if(s_busy)                                  return "BUSY";
    if((s_state == D30_STATE_CONNECTED) && s_ready) return "READY";
    if(s_state == D30_STATE_CONNECTING)         return "LINK";
    if(s_state == D30_STATE_SCANNING)           return "SCAN";
    if(s_result == 1)                           return "DONE";
    if(s_result == 2)                           return "FAIL";
    return "IDLE";
}

const char *D30_DetailLine(uint8_t idx)
{
    if(idx >= D30_DETAIL_NUM)
    {
        return "";
    }

    d30_refresh_detail();
    return s_detail[idx];
}

static void d30_refresh_detail(void)
{
    char ip[16];
    unsigned int pct = (unsigned int)Board_Battery_Percent();
    unsigned int mv  = (unsigned int)Board_Battery_mV();

    if(Net_DhcpOk())
    {
        Net_FormatIP(ip, Net_IP());
    }
    else
    {
        strcpy(ip, "0.0.0.0");
    }

    snprintf(s_detail[0], sizeof(s_detail[0]), "STATE  %s", D30_StatusText());
    snprintf(s_detail[1], sizeof(s_detail[1]), "MAC 30:19:69:74:22:D8");
    snprintf(s_detail[2], sizeof(s_detail[2]), "BAT    %u%%  %u mV", pct, mv);
    snprintf(s_detail[3], sizeof(s_detail[3]), "FW     %s", s_fw);
    snprintf(s_detail[4], sizeof(s_detail[4]), "IP     %s", ip);
    snprintf(s_detail[5], sizeof(s_detail[5]), "PAYLOAD %u B  TX %u",
             (unsigned int)s_payload_len, (unsigned int)s_tx_offset);
}

/* ================================================================== */
/* TMOS 任务                                                           */
/* ================================================================== */
static uint16_t d30_process_event(uint8_t task_id, uint16_t events)
{
    (void)task_id;

    if(events & SYS_EVENT_MSG)
    {
        uint8_t *pMsg = tmos_msg_receive(s_task);

        if(pMsg != NULL)
        {
            if(((tmos_event_hdr_t *)pMsg)->event == GATT_MSG_EVENT)
            {
                d30_process_gatt((gattMsgEvent_t *)pMsg);
            }
            tmos_msg_deallocate(pMsg);
        }
        return (events ^ SYS_EVENT_MSG);
    }

    if(events & EVT_START_DEVICE)
    {
        bStatus_t st = GAPRole_CentralStartDevice(s_task, &s_bond_cb, &s_role_cb);
        bStatus_t di;

        printf("[D30 ] StartDevice=0x%02X\r\n", st);
        if(st != SUCCESS)
        {
            s_state = D30_STATE_IDLE;
            s_want_scan = 0;
            s_result = 2;
            return (events ^ EVT_START_DEVICE);
        }

        /* 组合角色下 StartDevice 不再重跑 GAP_DeviceInit，GAP 角色位仍是
         * Peripheral(4)，导致扫描返回 bleIncorrectMode(0x12)。
         * 这里用 Peripheral|Central = 4|8 = 12 重新初始化 GAP 角色位。 */
        di = GAP_DeviceInit(s_task, 12, gapMaxScanRes,
                            gapRole_IRK, gapRole_SRK, &gapRole_signCounter);
        printf("[D30 ] DeviceInit(12)=0x%02X\r\n", di);
        if(di != SUCCESS)
        {
            s_state = D30_STATE_IDLE;
            s_want_scan = 0;
            s_result = 2;
            return (events ^ EVT_START_DEVICE);
        }

        /* 等 GAP_DEVICE_INIT_DONE_EVENT 再扫描 */
        s_state = D30_STATE_INIT;
        return (events ^ EVT_START_DEVICE);
    }

    if(events & EVT_START_DISCOVERY)
    {
        if(s_want_scan)
        {
            d30_start_discovery();
        }
        return (events ^ EVT_START_DISCOVERY);
    }

    if(events & EVT_LINK_TIMEOUT)
    {
        if(s_state == D30_STATE_CONNECTING)
        {
            printf("[D30 ] link timeout, terminate\r\n");
            GAPRole_TerminateLink(INVALID_CONNHANDLE);
            s_result = 2;
        }
        return (events ^ EVT_LINK_TIMEOUT);
    }

    if(events & EVT_START_SVC_DISC)
    {
        d30_start_svc_discovery();
        return (events ^ EVT_START_SVC_DISC);
    }

    if(events & EVT_WRITE_CCCD)
    {
        if(s_busy == 0)
        {
            d30_write_cccd();
        }
        return (events ^ EVT_WRITE_CCCD);
    }

    if(events & EVT_SEND_NEXT)
    {
        if(s_busy == 0)
        {
            d30_send_next_chunk();
        }
        return (events ^ EVT_SEND_NEXT);
    }

    if(events & EVT_PRINT_TIMEOUT)
    {
        if(s_printing)
        {
            tmos_stop_task(s_task, EVT_SEND_NEXT);
            s_printing = 0;
            s_busy = 0;
            s_tx_offset = 0;
            s_result = 1;
            printf("[D30 ] print timeout, force done (%u/%u)\r\n",
                   (unsigned int)s_tx_offset, (unsigned int)s_payload_len);
        }
        return (events ^ EVT_PRINT_TIMEOUT);
    }

    return 0;
}

/* ================================================================== */
/* GAP Central 事件                                                    */
/* ================================================================== */
static void d30_rssi_cb(uint16_t connHandle, int8_t rssi)
{
    if(connHandle == s_conn)
    {
        s_rssi = rssi;
    }
}

static void d30_hci_cb(uint16_t connHandle, uint16_t maxTxOctets, uint16_t maxRxOctets)
{
    (void)connHandle;
    (void)maxTxOctets;
    (void)maxRxOctets;
    s_busy = 0;
}

static void d30_start_discovery(void)
{
    bStatus_t st;

    s_found = 0;
    s_state = D30_STATE_SCANNING;
    s_scan_retry++;
    printf("[D30 ] scanning 30:19:69:74:22:D8 (try %u)\r\n",
           (unsigned int)s_scan_retry);
    st = GAPRole_CentralStartDiscovery(DISC_MODE, DISC_ACTIVE_SCAN, DISC_WHITE_LIST);
    printf("[D30 ] StartDiscovery=0x%02X\r\n", st);
    if(st != SUCCESS)
    {
        s_state = D30_STATE_IDLE;
        s_want_scan = 0;
        s_result = 2;
    }
}

static void d30_event_cb(gapRoleEvent_t *pEvent)
{
    switch(pEvent->gap.opcode)
    {
        case GAP_DEVICE_INIT_DONE_EVENT:
            printf("[D30 ] central init done event\r\n");
            /* 组合角色下这个事件只属于 Peripheral 启动；扫描通常已在
             * EVT_START_DEVICE 中排定，这里只在尚未启动时补一次。 */
            if((s_state == D30_STATE_INIT) || (s_state == D30_STATE_IDLE))
            {
                s_state = D30_STATE_IDLE;
                if(s_want_scan)
                {
                    tmos_set_event(s_task, EVT_START_DISCOVERY);
                }
            }
            break;

        case GAP_DEVICE_INFO_EVENT:
            if((memcmp(pEvent->deviceInfo.addr, s_peer_addr, B_ADDR_LEN) == 0) &&
               (s_found == 0))
            {
                s_found = 1;
                /* 实测只有 Public(0) 能连上，忽略扫描上报的地址类型 */
                GAPRole_CentralCancelDiscovery();
                printf("[D30 ] found, rawAddrType=%u, stop scan\r\n",
                       (unsigned int)pEvent->deviceInfo.addrType);
            }
            break;

        case GAP_DEVICE_DISCOVERY_EVENT:
            if(s_found == 0)
            {
                if(s_state == D30_STATE_SCANNING)
                {
                    if(s_scan_retry < SCAN_RETRY_MAX)
                    {
                        tmos_set_event(s_task, EVT_START_DISCOVERY);
                    }
                    else
                    {
                        s_want_scan = 0;
                        s_state = D30_STATE_IDLE;
                        s_result = 2;
                        printf("[D30 ] not found after %u scans\r\n",
                               (unsigned int)s_scan_retry);
                    }
                }
            }
            else if(s_state == D30_STATE_SCANNING)
            {
                uint8_t status;

                s_state = D30_STATE_CONNECTING;
                status = GAPRole_CentralEstablishLink(FALSE, FALSE,
                                                      ADDRTYPE_PUBLIC, s_peer_addr);
                printf("[D30 ] establish status=0x%02X\r\n", status);
                if(status == SUCCESS)
                {
                    tmos_start_task(s_task, EVT_LINK_TIMEOUT, LINK_TIMEOUT_TICKS);
                }
                else
                {
                    s_state = D30_STATE_SCANNING;
                    s_found = 0;
                    s_result = 2;
                    tmos_set_event(s_task, EVT_START_DISCOVERY);
                }
            }
            break;

        case GAP_LINK_ESTABLISHED_EVENT:
            /* 组合角色下手机连 Peripheral 的事件也会到这里，必须过滤掉，
             * 否则会把手机连接误记成 D30 连接并让打印入口一直显示 busy。 */
            if((pEvent->linkCmpl.connRole != GAP_PROFILE_CENTRAL) ||
               (memcmp(pEvent->linkCmpl.devAddr, s_peer_addr, B_ADDR_LEN) != 0))
            {
                printf("[D30 ] ignore other link role=%u\r\n",
                       (unsigned int)pEvent->linkCmpl.connRole);
                break;
            }
            tmos_stop_task(s_task, EVT_LINK_TIMEOUT);
            if(pEvent->gap.hdr.status == SUCCESS)
            {
                attExchangeMTUReq_t req;
                bStatus_t mtuRet;
                bStatus_t upRet;

                s_state = D30_STATE_CONNECTED;
                s_conn  = pEvent->linkCmpl.connectionHandle;
                s_busy  = 1;
                s_want_scan = 0;
                s_scan_retry = 0;
                printf("[D30 ] conn interval=%u units (%u ms), latency=%u\r\n",
                       (unsigned int)pEvent->linkCmpl.connInterval,
                       (unsigned int)((pEvent->linkCmpl.connInterval * 125) / 100),
                       (unsigned int)pEvent->linkCmpl.connLatency);
                /* libwchble.a 的 ATT_ExchangeMTUReq() 会检查
                 * clientRxMTU <= L2CAP_GetMTU()。本栈默认把 L2CAP MTU 锁在 23，
                 * 直接提升栈内部值，才能发起大 MTU 交换。 */
                l2capMtuSize = (uint16_t)(BLE_BUFF_MAX_LEN - 4);
                printf("[D30 ] L2CAP MTU forced=%u\r\n", (unsigned int)l2capMtuSize);
                req.clientRxMTU = (uint16_t)(BLE_BUFF_MAX_LEN - 4);
                mtuRet = GATT_ExchangeMTU(s_conn, &req, s_task);
                printf("[D30 ] connected, ExchangeMTU req=%u ret=0x%02X\r\n",
                       (unsigned int)req.clientRxMTU, mtuRet);
                /* 尝试把连接间隔压到 7.5ms，D30 可能会拒绝或改用其它值 */
                upRet = GAPRole_UpdateLink(s_conn, 6, 6, 0, 600);
                printf("[D30 ] UpdateLink(7.5ms) ret=0x%02X\r\n", upRet);
                tmos_start_task(s_task, EVT_START_SVC_DISC, SVC_DISC_DELAY_TICKS);
            }
            else
            {
                printf("[D30 ] connect failed 0x%02X\r\n", pEvent->gap.hdr.status);
                s_state = D30_STATE_IDLE;
                s_conn  = GAP_CONNHANDLE_INIT;
                s_result = 2;
            }
            break;

        case GAP_LINK_PARAM_UPDATE_EVENT:
            if(pEvent->linkUpdate.connectionHandle == s_conn)
            {
                printf("[D30 ] param update status=0x%02X interval=%u units (%u ms) latency=%u\r\n",
                       pEvent->linkUpdate.status,
                       (unsigned int)pEvent->linkUpdate.connInterval,
                       (unsigned int)((pEvent->linkUpdate.connInterval * 125) / 100),
                       (unsigned int)pEvent->linkUpdate.connLatency);
            }
            break;

        case GAP_LINK_TERMINATED_EVENT:
            if(pEvent->linkTerminate.connectionHandle != s_conn)
            {
                printf("[D30 ] ignore other disconnect hdl=%04X\r\n",
                       (unsigned int)pEvent->linkTerminate.connectionHandle);
                break;
            }
            printf("[D30 ] disconnected 0x%02X\r\n", pEvent->linkTerminate.reason);
            s_state = D30_STATE_IDLE;
            s_disc  = D30_DISC_IDLE;
            s_conn  = GAP_CONNHANDLE_INIT;
            s_write_hdl = s_notify_hdl = s_cccd_hdl = 0;
            s_busy = 0;
            s_ready = 0;
            s_printing = 0;
            s_want_scan = 0;
            break;

        default:
            break;
    }
}

/* ================================================================== */
/* GATT 处理                                                           */
/* ================================================================== */
static void d30_process_gatt(gattMsgEvent_t *pMsg)
{
    uint8_t mtuMsg;

    mtuMsg = (uint8_t)((pMsg->method == ATT_EXCHANGE_MTU_RSP) ||
                       (pMsg->method == ATT_MTU_UPDATED_EVENT) ||
                       ((pMsg->method == ATT_ERROR_RSP) &&
                        (pMsg->msg.errorRsp.reqOpcode == ATT_EXCHANGE_MTU_REQ)));

    if((pMsg->connHandle != s_conn) && (!mtuMsg))
    {
        /* 手机连 Peripheral 的 GATT 消息不要误吃 */
        printf("[D30 ] drop GATT method=%02X conn=%04X expect=%04X\r\n",
               (unsigned int)pMsg->method, (unsigned int)pMsg->connHandle,
               (unsigned int)s_conn);
        GATT_bm_free(&pMsg->msg, pMsg->method);
        return;
    }

    if(mtuMsg)
    {
        printf("[D30 ] MTU msg method=%02X conn=%04X\r\n",
               (unsigned int)pMsg->method, (unsigned int)pMsg->connHandle);
    }

    if((pMsg->method == ATT_EXCHANGE_MTU_RSP) ||
       ((pMsg->method == ATT_ERROR_RSP) &&
        (pMsg->msg.errorRsp.reqOpcode == ATT_EXCHANGE_MTU_REQ)))
    {
        if(pMsg->method == ATT_EXCHANGE_MTU_RSP)
        {
            /* CH32V208 栈不一定送 ATT_MTU_UPDATED_EVENT，
             * 这里直接从 Exchange MTU Response 取 serverRxMTU。 */
            s_mtu = pMsg->msg.exchangeMTURsp.serverRxMTU;
            if(s_mtu > BLE_BUFF_MAX_LEN) s_mtu = BLE_BUFF_MAX_LEN;
            if(s_mtu < ATT_MTU_SIZE) s_mtu = ATT_MTU_SIZE;
            printf("[D30 ] ATT MTU=%u\r\n", (unsigned int)s_mtu);
        }
        else
        {
            printf("[D30 ] ExchangeMTU failed 0x%02X\r\n",
                   pMsg->msg.errorRsp.errCode);
        }
        s_busy = 0;
    }
    else if(pMsg->method == ATT_MTU_UPDATED_EVENT)
    {
        s_mtu = pMsg->msg.mtuEvt.MTU;
        s_busy = 0;
        printf("[D30 ] ATT MTU=%u\r\n", (unsigned int)s_mtu);
    }
    else if((pMsg->method == ATT_WRITE_RSP) ||
            ((pMsg->method == ATT_ERROR_RSP) &&
             (pMsg->msg.errorRsp.reqOpcode == ATT_WRITE_REQ)))
    {
        uint8_t err = (pMsg->method == ATT_ERROR_RSP) ?
                      pMsg->msg.errorRsp.errCode : 0;

        if(err != 0)
        {
            printf("[D30 ] write error 0x%02X\r\n", err);
            s_result = 2;
        }
        s_busy = 0;

        if(s_disc == D30_DISC_CCCD)
        {
            if(err == 0)
            {
                s_disc = D30_DISC_IDLE;
                s_ready = 1;
                s_result = 0;
                printf("[D30 ] notify enabled, ready to print\r\n");
            }
            else
            {
                s_disc = D30_DISC_IDLE;
            }
        }
        else if(s_printing)
        {
            if(err != 0)
            {
                tmos_stop_task(s_task, EVT_PRINT_TIMEOUT);
                tmos_stop_task(s_task, EVT_SEND_NEXT);
                s_printing = 0;
                s_tx_offset = 0;
            }
            else
            {
                printf("[D30 ] tx %u/%u chunk=%u\r\n",
                       (unsigned int)s_tx_offset, (unsigned int)s_payload_len,
                       (unsigned int)s_chunk_len);
                if(s_tx_offset < s_payload_len)
                {
                    s_tx_offset = (uint16_t)(s_tx_offset + s_chunk_len);
                    tmos_start_task(s_task, EVT_SEND_NEXT, SEND_NEXT_DELAY_TICKS);
                }
                else
                {
                    tmos_stop_task(s_task, EVT_PRINT_TIMEOUT);
                    s_printing = 0;
                    s_result = 1;
                    s_tx_offset = 0;
                    printf("[D30 ] print done: %u bytes\r\n",
                           (unsigned int)s_payload_len);
                }
            }
        }
    }
    else if(pMsg->method == ATT_HANDLE_VALUE_NOTI)
    {
        uint8_t n = pMsg->msg.handleValueNoti.len;

        if((n >= 2) && (pMsg->msg.handleValueNoti.pValue[0] == 0x01) &&
           (pMsg->msg.handleValueNoti.pValue[1] == 0x01))
        {
            /* 打印过程中 D30 会每包回 01 01，只记一条汇总，避免 CDC 刷屏 */
            s_noti_0101++;
            if(!s_noti_logged)
            {
                printf("[D30 ] NOTI 01 01 (printing...)\r\n");
                s_noti_logged = 1;
            }
        }
        else
        {
            printf("[D30 ] NOTI:");
            d30_dump_hex(pMsg->msg.handleValueNoti.pValue, n);
            printf("\r\n");

            /* 非 01 01 通知（实测 1A 0F 0C）视为一次打印结束 */
            if(s_printing)
            {
                tmos_stop_task(s_task, EVT_PRINT_TIMEOUT);
                tmos_stop_task(s_task, EVT_SEND_NEXT);
                s_printing = 0;
                s_busy = 0;
                s_tx_offset = 0;
                s_result = 1;
                printf("[D30 ] print done by notify (01 01 x%u)\r\n",
                       (unsigned int)s_noti_0101);
            }
        }
    }
    else if(s_disc != D30_DISC_IDLE)
    {
        d30_gatt_discovery(pMsg);
    }

    GATT_bm_free(&pMsg->msg, pMsg->method);
}

static void d30_start_svc_discovery(void)
{
    uint8_t uuid[ATT_BT_UUID_SIZE] =
    {
        LO_UINT16(D30_SVC_UUID), HI_UINT16(D30_SVC_UUID)
    };

    s_svc_start = s_svc_end = 0;
    s_disc = D30_DISC_SVC;
    printf("[D30 ] discovering service 0xFF00...\r\n");
    GATT_DiscPrimaryServiceByUUID(s_conn, uuid, ATT_BT_UUID_SIZE, s_task);
}

static void d30_discover_chars(void)
{
    s_write_hdl = 0;
    s_notify_hdl = 0;
    s_disc = D30_DISC_CHARS;
    printf("[D30 ] discovering chars %04X~%04X...\r\n", s_svc_start, s_svc_end);
    GATT_DiscAllChars(s_conn, s_svc_start, s_svc_end, s_task);
}

static void d30_discover_cccd(void)
{
    attReadByTypeReq_t req;

    req.startHandle = s_svc_start;
    req.endHandle   = s_svc_end;
    req.type.len    = ATT_BT_UUID_SIZE;
    req.type.uuid[0] = LO_UINT16(D30_CCCD_UUID);
    req.type.uuid[1] = HI_UINT16(D30_CCCD_UUID);

    s_disc = D30_DISC_CCCD;
    printf("[D30 ] discovering CCCD...\r\n");
    GATT_ReadUsingCharUUID(s_conn, &req, s_task);
}

static void d30_gatt_discovery(gattMsgEvent_t *pMsg)
{
    if(s_disc == D30_DISC_SVC)
    {
        if((pMsg->method == ATT_FIND_BY_TYPE_VALUE_RSP) &&
           (pMsg->msg.findByTypeValueRsp.numInfo > 0))
        {
            s_svc_start = ATT_ATTR_HANDLE(pMsg->msg.findByTypeValueRsp.pHandlesInfo, 0);
            s_svc_end   = ATT_GRP_END_HANDLE(pMsg->msg.findByTypeValueRsp.pHandlesInfo, 0);
            printf("[D30 ] service handles %04X~%04X\r\n", s_svc_start, s_svc_end);
        }
        if(((pMsg->method == ATT_FIND_BY_TYPE_VALUE_RSP) &&
            (pMsg->hdr.status == bleProcedureComplete)) ||
           (pMsg->method == ATT_ERROR_RSP))
        {
            if(s_svc_start != 0)
            {
                d30_discover_chars();
            }
            else
            {
                printf("[D30 ] service not found, retry...\r\n");
                tmos_start_task(s_task, EVT_START_SVC_DISC, SVC_DISC_DELAY_TICKS);
            }
        }
    }
    else if(s_disc == D30_DISC_CHARS)
    {
        if((pMsg->method == ATT_READ_BY_TYPE_RSP) &&
           (pMsg->msg.readByTypeRsp.numPairs > 0))
        {
            uint8_t  pairLen = pMsg->msg.readByTypeRsp.len;
            uint8_t *p = pMsg->msg.readByTypeRsp.pDataList;
            uint8_t  i;

            /* 16-bit UUID 的 characteristic declaration 长度是 7：
             * [handle:2][props:1][value handle:2][uuid:2] */
            for(i = 0; i < pMsg->msg.readByTypeRsp.numPairs; i++)
            {
                if(pairLen >= 7)
                {
                    uint16_t valueHdl = BUILD_UINT16(p[3], p[4]);
                    uint16_t uuid16 = BUILD_UINT16(p[5], p[6]);

                    printf("[D30 ] char uuid=%04X valueHdl=%04X props=0x%02X\r\n",
                           uuid16, valueHdl, p[2]);
                    if(uuid16 == D30_WRITE_UUID)
                    {
                        s_write_hdl = valueHdl;
                    }
                    else if(uuid16 == D30_NOTIFY_UUID)
                    {
                        s_notify_hdl = valueHdl;
                    }
                }
                p = (uint8_t *)(p + pairLen);
            }
        }
        if(((pMsg->method == ATT_READ_BY_TYPE_RSP) &&
            (pMsg->hdr.status == bleProcedureComplete)) ||
           (pMsg->method == ATT_ERROR_RSP))
        {
            d30_discover_cccd();
        }
    }
    else if(s_disc == D30_DISC_CCCD)
    {
        if((pMsg->method == ATT_READ_BY_TYPE_RSP) &&
           (pMsg->msg.readByTypeRsp.numPairs > 0))
        {
            s_cccd_hdl = BUILD_UINT16(pMsg->msg.readByTypeRsp.pDataList[0],
                                      pMsg->msg.readByTypeRsp.pDataList[1]);
            printf("[D30 ] CCCD handle=%04X\r\n", s_cccd_hdl);
        }
        if(((pMsg->method == ATT_READ_BY_TYPE_RSP) &&
            (pMsg->hdr.status == bleProcedureComplete)) ||
           (pMsg->method == ATT_ERROR_RSP))
        {
            if((s_write_hdl != 0) && (s_cccd_hdl != 0))
            {
                tmos_start_task(s_task, EVT_WRITE_CCCD, WRITE_CCCD_DELAY_TICKS);
            }
            else
            {
                printf("[D30 ] char discovery failed\r\n");
                s_disc = D30_DISC_IDLE;
                s_result = 2;
            }
            /* 保持 D30_DISC_CCCD 直到 CCCD 写响应到达 */
        }
    }
}

static void d30_write_cccd(void)
{
    attWriteReq_t req;

    req.cmd   = FALSE;
    req.sig   = FALSE;
    req.handle = s_cccd_hdl;
    req.len   = 2;
    req.pValue = GATT_bm_alloc(s_conn, ATT_WRITE_REQ, req.len, NULL, 0);
    if(req.pValue == NULL)
    {
        printf("[D30 ] CCCD alloc failed\r\n");
        return;
    }
    req.pValue[0] = 0x01;
    req.pValue[1] = 0x00;

    if(GATT_WriteCharValue(s_conn, &req, s_task) == SUCCESS)
    {
        s_busy = 1;
    }
    else
    {
        GATT_bm_free((gattMsg_t *)&req, ATT_WRITE_REQ);
        printf("[D30 ] CCCD write failed\r\n");
        s_result = 2;
    }
}

static void d30_send_next_chunk(void)
{
    attWriteReq_t req;
    uint16_t remain;
    uint16_t maxPayload;

    if(s_payload_len == 0 || s_tx_offset >= s_payload_len || s_write_hdl == 0)
    {
        return;
    }

    maxPayload = (s_mtu > BLE_BUFF_MAX_LEN) ? BLE_BUFF_MAX_LEN : s_mtu;
    if(maxPayload <= 3)
    {
        maxPayload = ATT_MTU_SIZE;
    }
    maxPayload = (uint16_t)(maxPayload - 3);   /* ATT opcode + handle */

    remain = (uint16_t)(s_payload_len - s_tx_offset);
    s_chunk_len = (remain > maxPayload) ? maxPayload : remain;

    req.cmd    = s_fast_mode ? TRUE : FALSE;
    req.sig    = FALSE;
    req.handle = s_write_hdl;
    req.len    = s_chunk_len;
    req.pValue = GATT_bm_alloc(s_conn,
                               s_fast_mode ? ATT_WRITE_CMD : ATT_WRITE_REQ,
                               req.len, NULL, 0);
    if(req.pValue == NULL)
    {
        tmos_start_task(s_task, EVT_SEND_NEXT, SEND_NEXT_DELAY_TICKS);
        return;
    }
    memcpy(req.pValue, &s_payload[s_tx_offset], s_chunk_len);

    if(s_fast_mode)
    {
        /* Write Without Response：不等 WRITE_RSP，直接推进 offset。
         * 若 D30 或协议栈缓冲满，GATT_WriteNoRsp 会返回错误，下一 tick 重试。 */
        if(GATT_WriteNoRsp(s_conn, &req) == SUCCESS)
        {
            s_tx_offset = (uint16_t)(s_tx_offset + s_chunk_len);
            printf("[D30 ] fast tx %u/%u\r\n",
                   (unsigned int)s_tx_offset, (unsigned int)s_payload_len);
            if(s_tx_offset < s_payload_len)
            {
                tmos_start_task(s_task, EVT_SEND_NEXT, FAST_SEND_DELAY_TICKS);
            }
            else
            {
                printf("[D30 ] fast send done, wait notify\r\n");
            }
        }
        else
        {
            GATT_bm_free((gattMsg_t *)&req, ATT_WRITE_CMD);
            tmos_start_task(s_task, EVT_SEND_NEXT, SEND_NEXT_DELAY_TICKS);
        }
    }
    else
    {
        if(GATT_WriteCharValue(s_conn, &req, s_task) == SUCCESS)
        {
            s_busy = 1;
        }
        else
        {
            GATT_bm_free((gattMsg_t *)&req, ATT_WRITE_REQ);
            tmos_start_task(s_task, EVT_SEND_NEXT, SEND_NEXT_DELAY_TICKS);
        }
    }
}

static void d30_dump_hex(const uint8_t *p, uint16_t len)
{
    uint16_t i;

    for(i = 0; i < len; i++)
    {
        printf(" %02X", (unsigned int)p[i]);
    }
}
