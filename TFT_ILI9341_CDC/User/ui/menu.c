/********************************** (C) COPYRIGHT *******************************
* File Name          : menu.c
* Description        : 竖屏 240x320 上下翻动菜单（UP/DOWN/OK/CANCEL）
*
* 【无闪烁刷新的做法】
*   1. 不再“先清一块黑再画字”：所有文字都用自己的背景色整块覆盖重绘；
*   2. 加了字段缓存（ui_text）：内容没变的字段直接跳过，1 秒一次的状态栏根本不重画；
*   3. 数值控件只重画变化的像素：电量条只补/擦变化的那一段，电池图标同色；
*   4. 菜单上下移动只重画“原来选中”和“新的选中”两行，不刷整屏。
*   这样除了切换页面（必然要清屏），常态刷新时屏幕是稳定的，看不到闪。
*******************************************************************************/
#include "menu.h"
#include "ili9341.h"
#include "board_io.h"
#include "net_app.h"
#include "ble_link.h"
#include "d30_print.h"
#include "w25q128.h"
#include "gbk_font.h"
#include "tof200f.h"
#include "lte_at.h"
#include "sys_time.h"
#include "calendar.h"
#include "debug.h"

#include <stdio.h>
#include <string.h>

#define MENU_FW_VERSION     "V2.9.15"

/* ---------------- 布局 / 配色 ---------------- */
#define HDR_H               32
#define ROW_H               28
#define LIST_Y              (HDR_H + 4)
#define FOOTER_H            24

/* ---- 亮色主题（默认）---- */
#define CLR_BG              TFT_WHITE                     /* 页面底色 */
#define CLR_HEADER          TFT_RGB565(0, 110, 190)       /* 标题栏：蓝底白字 */
#define CLR_ACCENT          TFT_RGB565(0, 170, 220)
#define CLR_SEL             TFT_RGB565(0, 120, 215)       /* 选中行：蓝底白字 */
#define CLR_SEL_BAR         TFT_RGB565(255, 170, 0)
#define CLR_TEXT            TFT_RGB565(25, 30, 38)        /* 正文：近黑 */
#define CLR_TEXT_DIM        TFT_RGB565(110, 120, 130)
#define CLR_VALUE           TFT_RGB565(0, 130, 110)       /* 数值：深青绿 */
#define CLR_SEP             TFT_RGB565(212, 218, 224)     /* 分隔线：浅灰 */
#define CLR_CARD            TFT_RGB565(236, 241, 246)     /* 卡片：浅灰蓝 */
#define CLR_GREEN           TFT_RGB565(0, 150, 70)
#define CLR_RED             TFT_RGB565(200, 45, 45)
#define CLR_YELLOW          TFT_RGB565(216, 130, 0)       /* 浅底上用的橙黄 */

/* ---------------- 视图 ---------------- */
typedef enum
{
    VIEW_MENU = 0,
    VIEW_DISPLAY,
    VIEW_D30MENU,
    VIEW_INFO,
    VIEW_NET,
    VIEW_BLESCAN,
    VIEW_D30,
    VIEW_KEYTEST,
    VIEW_W25Q,
    VIEW_GBK,
    VIEW_TOF,
    VIEW_LTEMENU,
    VIEW_LTEINFO,
    VIEW_LTESIGNAL,
    VIEW_LTEPING,
    VIEW_LTETCP,
    VIEW_CALENDAR,
    VIEW_LBSLOC,
    VIEW_TIMESYNC,
    VIEW_BATTERY,
    VIEW_ABOUT
} menu_view_t;

typedef struct
{
    const char *name;
    const char *(*value)(void);
    void (*action)(void);
} menu_item_t;

static menu_view_t s_view = VIEW_MENU;
static uint8_t     s_idx  = 0;
static uint8_t     s_top  = 0;
static uint8_t     s_sub_sel = 0;
static uint8_t     s_parent_sel = 0;
static uint8_t     s_parent_count = 0;
#define NAV_STACK_MAX   4
static uint8_t     s_nav_stack[NAV_STACK_MAX];
static uint8_t     s_nav_depth = 0;
static uint8_t     s_bright = 100;   /* 背光亮度 0~100（PWM） */
static uint8_t     s_inv  = 0;
static uint8_t     s_bgr  = 0;   /* 0 = RGB（默认） 1 = BGR */

static uint32_t    s_last_slow = 0;
static uint32_t    s_last_fast = 0;
static uint8_t     s_last_btn  = 0xFF;
static uint16_t    s_last_bar  = 0xFFFF;
static uint16_t    s_icon_pct  = 0xFF;
static uint8_t     s_w25q_result = 0;   /* 0=未测 1=PASS 2=FAIL */
static uint8_t     s_font_mask   = 0;   /* bit0=12px bit1=16px bit2=20px */
static uint8_t     s_ascii_mask  = 0;
static char        s_tof_last[16] = "";
static uint8_t     s_tof_state = 0;   /* 0=未画 1=有效 2=无数据 */
static uint8_t     s_tof_body_origin = 0;  /* 0=激光头 1=机身 */
static uint8_t     s_tof_set_loaded = 0;

#define TOF_SET_ADDR   0x00FE000UL

static uint8_t     s_lte_pending = 0;
static uint8_t     s_lte_ok = 0;
static uint8_t     s_lte_open_ok = 0;
static uint8_t     s_lte_send_ok = 0;
static uint8_t     s_lte_csq = 99;
static uint8_t     s_lte_creg = 0;
static lte_info_t  s_lte_info;

static uint16_t    s_cal_year = 0;
static uint8_t     s_cal_month = 0;
static uint8_t     s_cal_last_day = 0;
static uint8_t     s_cal_last_sec = 0xFF;

static uint8_t     s_time_pending = 0;
static uint8_t     s_time_ok = 0;

static uint8_t     s_lbs_pending = 0;
static uint8_t     s_lbs_state = 0;      /* 0=等待 1=成功 2=失败 */
static lte_loc_t   s_lbs;

/* 根据实际屏幕高度动态计算的菜单可见行数 */
static uint8_t     s_rows_visible = 7;
static uint16_t    s_list_h       = (ROW_H * 7);

extern volatile uint32_t g_ms_tick;

static void Menu_Draw(void);
static void ui_battery_icon(uint16_t x, uint16_t y, uint8_t pct, uint16_t color, uint16_t bg);
static void ui_header_battery(void);
static void Menu_RedrawCurrent(void);
static void Menu_Enter(menu_view_t next);
static void Menu_Back(void);
static void View_DisplayMenu(void);
static void View_D30Menu(void);
static void View_InfoMenu(void);
static void View_Net(void);
static void View_NetUpdate(void);
static void View_KeyTest(void);
static void View_KeyTestUpdate(void);
static void View_W25Q(void);
static void View_W25QUpdate(void);
static void View_GbkFont(void);
static void View_Tof(void);
static void View_TofUpdate(void);
static void View_LteMenu(void);
static void View_LteInfo(void);
static void View_LteInfoUpdate(void);
static void View_LteSignal(void);
static void View_LteSignalUpdate(void);
static void View_LtePing(void);
static void View_LtePingUpdate(void);
static void View_LteTcp(void);
static void View_LteTcpUpdate(void);
static void View_Calendar(void);
static void View_CalendarUpdate(void);
static void View_LbsLoc(void);
static void View_LbsLocUpdate(void);
static void View_TimeSync(void);
static void View_TimeSyncUpdate(void);
static void View_Battery(void);
static void View_BatteryUpdate(void);
static void View_About(void);
static void View_BleLink(void);
static void View_BleLinkUpdate(void);
static void View_D30(void);
static void View_D30Update(void);
static void View_D30Preview(void);

/* ================================================================== */
/* 字段缓存：内容没变就不重画（消闪的关键）                            */
/* ================================================================== */
#define UI_FIELD_NUM        12
#define UI_FIELD_LEN        24

typedef struct
{
    uint8_t  used;
    uint16_t x, y;
    uint16_t fg, bg;
    char     text[UI_FIELD_LEN];
} ui_field_t;

static ui_field_t s_fields[UI_FIELD_NUM];

static void ui_fields_reset(void)
{
    memset(s_fields, 0, sizeof(s_fields));
}

/*********************************************************************
 * @fn      ui_text
 *
 * @brief   带缓存的文字输出（slot 复用：同一位置用同一个 slot）
 *          内容/颜色/位置都没变则直接返回，避免无谓重绘造成的闪烁
 *
 * @return  none
 */
static void ui_text(uint8_t slot, uint16_t x, uint16_t y, const char *text, uint16_t fg, uint16_t bg)
{
    ui_field_t *f;
    char        buf[UI_FIELD_LEN];
    uint16_t    len, oldlen, i;

    if(slot >= UI_FIELD_NUM)
    {
        return;
    }
    f = &s_fields[slot];

    len = (uint16_t)strlen(text);
    if(len >= UI_FIELD_LEN)
    {
        len = UI_FIELD_LEN - 1;
    }
    memcpy(buf, text, len);
    buf[len] = '\0';

    if((f->used != 0) && (f->x == x) && (f->y == y) && (f->fg == fg) && (f->bg == bg) &&
       (strcmp(f->text, buf) == 0))
    {
        return;                     /* 完全一样，不用画 */
    }

    /* 新串比旧串短时，用空格补齐把残留字擦掉（不整块清屏） */
    oldlen = f->used ? (uint16_t)strlen(f->text) : 0;
    if((oldlen > len) && ((uint16_t)(len + (UI_FIELD_LEN - 1 - len)) >= oldlen))
    {
        for(i = len; (i < oldlen) && (i < (UI_FIELD_LEN - 1)); i++)
        {
            buf[i] = ' ';
        }
        buf[i] = '\0';
    }

    TFT_ShowString(x, y, buf, fg, bg);

    f->used = 1;
    f->x    = x;
    f->y    = y;
    f->fg   = fg;
    f->bg   = bg;
    strncpy(f->text, buf, UI_FIELD_LEN - 1);
    f->text[UI_FIELD_LEN - 1] = '\0';
}

/* 重复画同一个位置但允许强制重画（换页后用） */
static void ui_invalidate(void)
{
    ui_fields_reset();
}

/* ================================================================== */
/* 图形小工具                                                          */
/* ================================================================== */
static void ui_round_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    if((w < 6) || (h < 6))
    {
        TFT_FillRect(x, y, w, h, color);
        return;
    }
    TFT_FillRect((uint16_t)(x + 2), y, (uint16_t)(w - 4), h, color);
    TFT_FillRect(x, (uint16_t)(y + 2), w, (uint16_t)(h - 4), color);
}

static void ui_draw_clock(void)
{
    sys_time_t t;
    char       buf[12];

    SYS_TIME_Get(&t);
    sprintf(buf, "%02u:%02u:%02u",
            (unsigned int)t.hour, (unsigned int)t.minute, (unsigned int)t.second);
    TFT_ShowString(120, 7, buf, TFT_WHITE, CLR_HEADER);
}

static void ui_page_count(uint8_t cur, uint8_t total)
{
    uint16_t w = TFT_Width();
    char     buf[16];
    uint16_t len;

    if((cur == 0) || (total == 0))
    {
        return;
    }

    sprintf(buf, "%u/%u", (unsigned int)cur, (unsigned int)total);
    len = (uint16_t)strlen(buf);
    TFT_FillRect((uint16_t)(w - 8 - len * 8), (uint16_t)(TFT_Height() - 22),
                 (uint16_t)(len * 8 + 2), 18, CLR_BG);
    TFT_ShowString((uint16_t)(w - 8 - len * 8), (uint16_t)(TFT_Height() - 20),
                   buf, CLR_TEXT_DIM, CLR_BG);
}

static void ui_header_signal(void)
{
    uint8_t csq = LTE_AT_LastCsq();
    uint8_t level;
    uint8_t i;

    if(csq >= 20)      level = 4;
    else if(csq >= 15) level = 3;
    else if(csq >= 10) level = 2;
    else if(csq >= 5)  level = 1;
    else               level = 0;

    for(i = 0; i < 4; i++)
    {
        uint16_t h = (uint16_t)(4 + i * 2);
        uint16_t x = (uint16_t)(190 + i * 5);
        uint16_t y = (uint16_t)(23 - h);

        TFT_FillRect(x, y, 3, h,
                     (i < level) ? TFT_WHITE : TFT_RGB565(70, 145, 205));
    }
}

static void ui_header_battery(void)
{
    uint8_t pct = Board_Battery_Percent();

    ui_header_signal();
    s_icon_pct = 0xFF;
    ui_battery_icon(214, 10, pct, TFT_WHITE, CLR_HEADER);
}

static void ui_header(const char *title, const char *right)
{
    uint16_t w = TFT_Width();

    (void)right;

    TFT_FillRect(0, 0, w, HDR_H, CLR_HEADER);
    TFT_HLine(0, HDR_H - 2, w, CLR_ACCENT);
    TFT_HLine(0, HDR_H - 1, w, TFT_RGB565(0, 110, 150));

    GBK_DrawUtf8(8, 7, title, TFT_WHITE, CLR_HEADER, 16);
    ui_draw_clock();
    ui_header_battery();

    if(s_parent_count)
    {
        TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
        ui_page_count((uint8_t)(s_parent_sel + 1), s_parent_count);
    }
}

/* 电池图标：只重画内部填充区（变化部分），不整块清 */
static void ui_battery_icon(uint16_t x, uint16_t y, uint8_t pct, uint16_t color, uint16_t bg)
{
    uint16_t w = 22, h = 11;
    uint16_t oldfill, newfill;

    if(pct > 100)
    {
        pct = 100;
    }

    if(s_icon_pct == 0xFF)
    {
        TFT_Rect(x, y, w, h, color);
        TFT_FillRect((uint16_t)(x + w), (uint16_t)(y + 3), 2, 5, color);
        oldfill = 0;
        s_icon_pct = 0;
    }
    else
    {
        oldfill = (uint16_t)(((w - 4) * s_icon_pct) / 100);
    }

    newfill = (uint16_t)(((w - 4) * pct) / 100);

    if(newfill > oldfill)
    {
        TFT_FillRect((uint16_t)(x + 2 + oldfill), (uint16_t)(y + 2), (uint16_t)(newfill - oldfill), (uint16_t)(h - 4), color);
    }
    else if(newfill < oldfill)
    {
        TFT_FillRect((uint16_t)(x + 2 + newfill), (uint16_t)(y + 2), (uint16_t)(oldfill - newfill), (uint16_t)(h - 4), bg);
    }

    s_icon_pct = pct;
}

static void tri_up(uint16_t x, uint16_t y, uint8_t size, uint16_t color)
{
    uint8_t i;

    for(i = 0; i < size; i++)
    {
        TFT_HLine((uint16_t)(x - i), (uint16_t)(y + i), (uint16_t)(2 * i + 1), color);
    }
}

static void tri_down(uint16_t x, uint16_t y, uint8_t size, uint16_t color)
{
    uint8_t i;

    for(i = 0; i < size; i++)
    {
        TFT_HLine((uint16_t)(x - (size - 1) + i), (uint16_t)(y + i),
                  (uint16_t)(2 * (size - 1 - i) + 1), color);
    }
}

/* ================================================================== */
/* 菜单项                                                              */
/* ================================================================== */
static const char *val_inv(void)
{
    return s_inv ? "ON" : "OFF";
}

static const char *val_bgr(void)
{
    return s_bgr ? "BGR" : "RGB";
}

static const char *val_bat(void)
{
    static char buf[24];

    sprintf(buf, "%u.%02uV", (unsigned int)(Board_Battery_mV() / 1000),
            (unsigned int)((Board_Battery_mV() % 1000) / 10));
    return buf;
}

static const char *val_bright(void)
{
    static char buf[8];

    sprintf(buf, "%u%%", (unsigned int)s_bright);
    return buf;
}

static const char *val_d30(void)
{
    return D30_StatusText();
}

static const char *val_d30fast(void)
{
    return D30_FastMode() ? "ON" : "OFF";
}

static const char *val_screen(void)
{
    return TFT_PanelShortName(TFT_GetPanelType());
}

/* 亮度循环：100 -> 80 -> 60 -> 40 -> 20 -> 5 -> 100 */
static void act_bright(void)
{
    static const uint8_t step[] = {100, 80, 60, 40, 20, 5};
    uint8_t i;

    for(i = 0; i < sizeof(step); i++)
    {
        if(s_bright == step[i])
        {
            break;
        }
    }
    s_bright = step[(i + 1) % sizeof(step)];

    TFT_BacklightLevel(s_bright);
    printf("[MENU] brightness = %u%%\r\n", (unsigned int)s_bright);
}

static void act_inv(void)
{
    s_inv = (uint8_t)(!s_inv);
    TFT_SetInvert(s_inv);
    printf("[MENU] invert = %u\r\n", (unsigned int)s_inv);
}

static void act_bgr(void)
{
    s_bgr = (uint8_t)(!s_bgr);
    TFT_SetColorOrder(s_bgr);
    printf("[MENU] color = %s\r\n", s_bgr ? "BGR" : "RGB");
}

static void act_net(void)
{
    Menu_Enter(VIEW_NET);
}

static void act_keytest(void)
{
    Menu_Enter(VIEW_KEYTEST);
}

static void act_battery(void)
{
    Menu_Enter(VIEW_BATTERY);
}

static void act_w25q(void)
{
    Menu_Enter(VIEW_W25Q);
}

static void act_gbk(void)
{
    Menu_Enter(VIEW_GBK);
}

static void act_tof(void)
{
    Menu_Enter(VIEW_TOF);
}

static void act_lte_menu(void)
{
    s_sub_sel = 0;
    Menu_Enter(VIEW_LTEMENU);
}

static void act_lte_info(void)
{
    s_lte_pending = 1;
    Menu_Enter(VIEW_LTEINFO);
}

static void act_lte_signal(void)
{
    s_lte_pending = 1;
    Menu_Enter(VIEW_LTESIGNAL);
}

static void act_lte_ping(void)
{
    s_lte_pending = 1;
    Menu_Enter(VIEW_LTEPING);
}

static void act_lte_tcp(void)
{
    s_lte_pending = 1;
    Menu_Enter(VIEW_LTETCP);
}

static void act_calendar(void)
{
    sys_time_t t;

    SYS_TIME_Get(&t);
    s_cal_year = t.year;
    s_cal_month = t.month;
    s_cal_last_day = 0;
    s_cal_last_sec = 0xFF;
    Menu_Enter(VIEW_CALENDAR);
}

static void act_time_sync(void)
{
    s_time_pending = 1;
    s_time_ok = 0;
    Menu_Enter(VIEW_TIMESYNC);
}

static void act_lbs_loc(void)
{
    memset(&s_lbs, 0, sizeof(s_lbs));
    s_lbs_state = 0;
    s_lbs_pending = 1;
    Menu_Enter(VIEW_LBSLOC);
}

static void act_about(void)
{
    Menu_Enter(VIEW_ABOUT);
}

static void act_display_menu(void)
{
    s_sub_sel = 0;
    Menu_Enter(VIEW_DISPLAY);
}

static void act_d30_menu(void)
{
    s_sub_sel = 0;
    Menu_Enter(VIEW_D30MENU);
}

static void act_info_menu(void)
{
    s_sub_sel = 0;
    Menu_Enter(VIEW_INFO);
}

static void act_blescan(void)
{
    Menu_Enter(VIEW_BLESCAN);
}

static void act_d30preview(void)
{
    D30_BuildPreview();
    Menu_Enter(VIEW_D30);
}

static void act_d30(void)
{
    D30_PrintInfo(MENU_FW_VERSION);
    Menu_Enter(VIEW_D30);
}

static void act_d30fast(void)
{
    D30_SetFastMode((uint8_t)(!D30_FastMode()));
}

static void act_screen(void)
{
    uint8_t next = (TFT_GetPanelType() == TFT_CTRL_ILI9341) ?
                   TFT_CTRL_ST7796 : TFT_CTRL_ILI9341;
    uint8_t ok = TFT_SavePanelType(next);
    uint16_t y = (uint16_t)(TFT_Height() / 2 - 30);

    TFT_Fill(CLR_BG);
    ui_header("屏幕设置", 0);
    GBK_DrawUtf8(16, y,
                 ok ? "设置已保存" : "保存失败",
                 ok ? CLR_GREEN : CLR_RED, CLR_BG, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 30), "关机，更换屏幕，", CLR_TEXT, CLR_BG, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 50), "然后重新开机。", CLR_TEXT, CLR_BG, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 80),
                 ok ? "下次启动" : "设置未改变", CLR_TEXT_DIM, CLR_BG, 16);
    TFT_ShowString(16, (uint16_t)(y + 100), TFT_PanelShortName(next),
                   CLR_VALUE, CLR_BG);
    Delay_Ms(1800);

    Menu_RedrawCurrent();
}

static const menu_item_t s_display_items[] =
{
    {"亮度",        val_bright, act_bright},
    {"反显",        val_inv, act_inv},
    {"色彩模式",    val_bgr, act_bgr},
    {"屏幕选择",    val_screen, act_screen},
};

static const menu_item_t s_d30_items[] =
{
    {"预览",        0,       act_d30preview},
    {"打印",        val_d30, act_d30},
    {"快速模式",    val_d30fast, act_d30fast},
};

static const menu_item_t s_lte_items[] =
{
    {"模块信息",    0, act_lte_info},
    {"信号测试",    0, act_lte_signal},
    {"Ping 服务器", 0, act_lte_ping},
    {"TCP HTTP",    0, act_lte_tcp},
};

static const menu_item_t s_info_items[] =
{
    {"网络校时",    0,       act_time_sync},
    {"关于",        0,       act_about},
    {"电池",        val_bat, act_battery},
    {"系统测试",    0,       act_keytest},
    {"存储测试",    0,       act_w25q},
    {"字库测试",    0,       act_gbk},
};

static const menu_item_t s_items[] =
{
    {"RJ45网口测试",   0, act_net},
    {"蓝牙通讯测试",   0, act_blescan},
    {"D30打印机测试",  0, act_d30_menu},
    {"4G模组通讯测试", 0, act_lte_menu},
    {"TOF激光测距测试", 0, act_tof},
    {"万年历",         0, act_calendar},
    {"基站定位信息",   0, act_lbs_loc},
    {"屏幕显示设置",   0, act_display_menu},
    {"系统信息",       0, act_info_menu},
};

#define MENU_ITEM_NUM   ((uint8_t)(sizeof(s_items) / sizeof(s_items[0])))

static uint8_t ui_tall(void)
{
    return (TFT_Height() > 320) ? 1 : 0;
}

/* 240x320 -> 7 行；320x480 -> 12 行（全部显示） */
static void menu_layout_update(void)
{
    uint16_t avail;
    uint8_t  rows;

    avail = (uint16_t)(TFT_Height() - LIST_Y - FOOTER_H);
    rows  = (uint8_t)(avail / ROW_H);

    if(rows > MENU_ITEM_NUM)
    {
        rows = MENU_ITEM_NUM;
    }
    if(rows < 4)
    {
        rows = 4;
    }

    s_rows_visible = rows;
    s_list_h       = (uint16_t)(rows * ROW_H);
}

/* ================================================================== */
/* 主菜单绘制                                                          */
/* ================================================================== */
static void draw_root_icon(uint8_t idx, uint16_t x, uint16_t y, uint16_t color)
{
    switch(idx)
    {
        case 0:     /* RJ45 网口 */
            TFT_Rect(x + 1, (uint16_t)(y + 3), 14, 10, color);
            TFT_VLine(x + 4, (uint16_t)(y + 13), 3, color);
            TFT_VLine(x + 7, (uint16_t)(y + 13), 3, color);
            TFT_VLine(x + 10, (uint16_t)(y + 13), 3, color);
            TFT_VLine(x + 13, (uint16_t)(y + 13), 3, color);
            break;

        case 1:     /* 蓝牙 */
            TFT_VLine(x + 7, y, 16, color);
            TFT_Line(x + 7, y, x + 13, (int16_t)(y + 5), color);
            TFT_Line(x + 13, (int16_t)(y + 5), x + 3, (int16_t)(y + 12), color);
            TFT_Line(x + 7, (int16_t)(y + 8), x + 13, (int16_t)(y + 12), color);
            TFT_Line(x + 13, (int16_t)(y + 12), x + 7, (int16_t)(y + 16), color);
            break;

        case 2:     /* 打印机 */
            TFT_FillRect(x + 4, y, 8, 4, color);
            TFT_Rect(x + 1, (uint16_t)(y + 4), 14, 7, color);
            TFT_FillRect(x + 4, (uint16_t)(y + 11), 8, 4, color);
            break;

        case 3:     /* 4G 信号 */
            TFT_FillRect(x + 1, (uint16_t)(y + 11), 2, 5, color);
            TFT_FillRect(x + 5, (uint16_t)(y + 8), 2, 8, color);
            TFT_FillRect(x + 9, (uint16_t)(y + 5), 2, 11, color);
            TFT_FillRect(x + 13, (uint16_t)(y + 2), 2, 14, color);
            break;

        case 4:     /* TOF 激光 */
            TFT_Rect(x + 1, (uint16_t)(y + 4), 6, 8, color);
            TFT_HLine(x + 7, (uint16_t)(y + 8), 8, color);
            TFT_FillRect(x + 13, (uint16_t)(y + 7), 3, 3, color);
            break;

        case 5:     /* 万年历 */
            TFT_Rect(x + 1, (uint16_t)(y + 2), 14, 13, color);
            TFT_HLine(x + 1, (uint16_t)(y + 6), 14, color);
            TFT_VLine(x + 5, (uint16_t)(y + 2), 4, color);
            TFT_VLine(x + 10, (uint16_t)(y + 2), 4, color);
            TFT_FillRect(x + 4, (uint16_t)(y + 9), 2, 2, color);
            TFT_FillRect(x + 8, (uint16_t)(y + 9), 2, 2, color);
            TFT_FillRect(x + 12, (uint16_t)(y + 9), 2, 2, color);
            break;

        case 6:     /* 基站定位 */
            TFT_Rect(x + 4, (uint16_t)(y + 1), 8, 8, color);
            TFT_FillRect(x + 7, (uint16_t)(y + 9), 2, 2, color);
            TFT_FillRect(x + 6, (uint16_t)(y + 11), 4, 2, color);
            break;

        case 7:     /* 显示器 */
            TFT_Rect(x + 1, (uint16_t)(y + 1), 14, 11, color);
            TFT_VLine(x + 8, (uint16_t)(y + 12), 2, color);
            TFT_HLine(x + 4, (uint16_t)(y + 15), 9, color);
            break;

        case 8:     /* 信息 */
            TFT_Rect(x + 2, (uint16_t)(y + 1), 12, 14, color);
            TFT_FillRect(x + 7, (uint16_t)(y + 4), 2, 2, color);
            TFT_VLine(x + 7, (uint16_t)(y + 7), 6, color);
            break;

        default:
            break;
    }
}

static void draw_item_ex(const menu_item_t *item, uint8_t sel, uint16_t y, uint8_t icon)
{
    uint16_t w   = TFT_Width();
    uint16_t bg  = sel ? CLR_SEL : CLR_BG;
    uint16_t fg  = sel ? TFT_WHITE : CLR_TEXT;
    uint16_t tx  = (icon < 9) ? 32 : 16;
    const char *v;

    /* 行底色：只清这一行（30px 高），不是整屏 */
    TFT_FillRect(0, y, w, ROW_H, CLR_BG);

    if(sel)
    {
        ui_round_fill(4, (uint16_t)(y + 1), (uint16_t)(w - 8), (uint16_t)(ROW_H - 2), CLR_SEL);
        TFT_FillRect(6, (uint16_t)(y + 5), 3, (uint16_t)(ROW_H - 10), CLR_SEL_BAR);
    }

    if(icon < 9)
    {
        draw_root_icon(icon, 10, (uint16_t)(y + 7), sel ? TFT_WHITE : CLR_ACCENT);
    }

    GBK_DrawUtf8(tx, (uint16_t)(y + 7), item->name, fg, bg, 16);

    if(item->value)
    {
        v = item->value();
        if(v && *v)
        {
            uint16_t len = (uint16_t)strlen(v);
            TFT_ShowString((uint16_t)(w - 12 - len * 8), (uint16_t)(y + 7), v,
                           sel ? CLR_YELLOW : CLR_VALUE, bg);
        }
    }

    TFT_HLine(14, (uint16_t)(y + ROW_H - 1), (uint16_t)(w - 26), CLR_SEP);
}

static void draw_item(const menu_item_t *item, uint8_t sel, uint16_t y)
{
    draw_item_ex(item, sel, y, 0xFF);
}

static void draw_row(uint8_t idx, uint16_t y)
{
    draw_item_ex(&s_items[idx], (uint8_t)(idx == s_idx), y, idx);
}

static void Menu_DrawList(void)
{
    uint8_t  i;
    uint16_t y = LIST_Y;

    for(i = 0; i < s_rows_visible; i++)
    {
        uint8_t idx = (uint8_t)(s_top + i);

        TFT_FillRect(0, y, TFT_Width(), ROW_H, CLR_BG);
        if(idx < MENU_ITEM_NUM)
        {
            draw_row(idx, y);
        }
        y = (uint16_t)(y + ROW_H);
    }

    TFT_FillRect((uint16_t)(TFT_Width() - 10), (uint16_t)(LIST_Y + 1), 10, 8, CLR_BG);
    TFT_FillRect((uint16_t)(TFT_Width() - 10), (uint16_t)(LIST_Y + s_list_h - 9), 10, 8, CLR_BG);

    if(s_top > 0)
    {
        tri_up((uint16_t)(TFT_Width() - 5), (uint16_t)(LIST_Y + 2), 4, CLR_ACCENT);
    }
    if((uint8_t)(s_top + s_rows_visible) < MENU_ITEM_NUM)
    {
        tri_down((uint16_t)(TFT_Width() - 5), (uint16_t)(LIST_Y + s_list_h - 7), 4, CLR_ACCENT);
    }
}

/* 顶栏电量 + 底部页码 */
static void Menu_DrawFooter(void)
{
    uint16_t w = TFT_Width();
    uint16_t y = (uint16_t)(TFT_Height() - 20);
    char     buf[24];

    ui_header_battery();

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    sprintf(buf, "%u/%u", (unsigned int)(s_idx + 1), (unsigned int)MENU_ITEM_NUM);
    ui_text(1, (uint16_t)(w - 8 - (uint16_t)strlen(buf) * 8), y, buf,
            CLR_TEXT_DIM, CLR_BG);
}

static void Menu_Draw(void)
{
    menu_layout_update();
    ui_invalidate();
    s_icon_pct = 0xFF;
    s_parent_count = 0;

    TFT_Fill(CLR_BG);

    ui_header("设置", 0);

    Menu_DrawList();

    ui_fields_reset();
    Menu_DrawFooter();
}

/* ================================================================== */
/* 通用子菜单                                                          */
/* ================================================================== */
static void View_SubMenu(const char *title, const menu_item_t *items, uint8_t count)
{
    uint8_t  i;
    uint16_t y = LIST_Y;

    ui_invalidate();
    s_parent_count = 0;
    TFT_Fill(CLR_BG);

    ui_header(title, 0);

    for(i = 0; i < count; i++)
    {
        draw_item(&items[i], (uint8_t)(i == s_sub_sel), y);
        y = (uint16_t)(y + ROW_H);
    }

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), TFT_Width(), CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20),
                 "OK 操作   CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);
    ui_page_count((uint8_t)(s_sub_sel + 1), count);
}

static void View_DisplayMenu(void)
{
    View_SubMenu("显示设置", s_display_items,
                 (uint8_t)(sizeof(s_display_items) / sizeof(s_display_items[0])));
}

static void View_D30Menu(void)
{
    View_SubMenu("D30 打印机", s_d30_items,
                 (uint8_t)(sizeof(s_d30_items) / sizeof(s_d30_items[0])));
}

static void View_InfoMenu(void)
{
    View_SubMenu("系统信息", s_info_items,
                 (uint8_t)(sizeof(s_info_items) / sizeof(s_info_items[0])));
}

static void View_LteMenu(void)
{
    View_SubMenu("4G 模组", s_lte_items,
                 (uint8_t)(sizeof(s_lte_items) / sizeof(s_lte_items[0])));
}

static void Menu_RedrawCurrent(void)
{
    switch(s_view)
    {
        case VIEW_DISPLAY: View_DisplayMenu(); break;
        case VIEW_D30MENU: View_D30Menu();     break;
        case VIEW_INFO:    View_InfoMenu();    break;
        case VIEW_NET:     View_Net();         break;
        case VIEW_BLESCAN: View_BleLink();     break;
        case VIEW_D30:     View_D30();         break;
        case VIEW_KEYTEST: View_KeyTest();     break;
        case VIEW_W25Q:    View_W25Q();        break;
        case VIEW_GBK:     View_GbkFont();     break;
        case VIEW_TOF:     View_Tof();         break;
        case VIEW_LTEMENU: View_LteMenu();     break;
        case VIEW_LTEINFO: View_LteInfo();     break;
        case VIEW_LTESIGNAL: View_LteSignal(); break;
        case VIEW_LTEPING: View_LtePing();     break;
        case VIEW_LTETCP:  View_LteTcp();      break;
        case VIEW_CALENDAR: View_Calendar();   break;
        case VIEW_LBSLOC:   View_LbsLoc();     break;
        case VIEW_TIMESYNC: View_TimeSync();   break;
        case VIEW_BATTERY: View_Battery();     break;
        case VIEW_ABOUT:   View_About();       break;
        default:           Menu_Draw();        break;
    }
}

static void Menu_Enter(menu_view_t next)
{
    if(s_nav_depth < NAV_STACK_MAX)
    {
        s_nav_stack[s_nav_depth++] = (uint8_t)s_view;
    }
    s_view = next;
    Menu_RedrawCurrent();
}

static void Menu_Back(void)
{
    if(s_nav_depth == 0)
    {
        s_view = VIEW_MENU;
        Menu_Draw();
        return;
    }

    s_nav_depth--;
    s_view = (menu_view_t)s_nav_stack[s_nav_depth];
    Menu_RedrawCurrent();
}

/* ================================================================== */
/* 网络信息页                                                          */
/* ================================================================== */
static void View_Net(void)
{
    uint16_t w = TFT_Width();
    uint16_t card1_y = ui_tall() ? 56 : 44;
    uint16_t card2_y = ui_tall() ? 126 : 78;

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("NETWORK", 0);

    ui_round_fill(8, card1_y, (uint16_t)(w - 16), 26, CLR_CARD);
    TFT_ShowString(16, (uint16_t)(card1_y + 5), "LINK", CLR_TEXT_DIM, CLR_CARD);

    ui_round_fill(8, card2_y, (uint16_t)(w - 16), 56, CLR_CARD);
    TFT_ShowString(16, (uint16_t)(card2_y + 6), "IP ADDRESS", CLR_TEXT_DIM, CLR_CARD);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    TFT_ShowString(8, (uint16_t)(TFT_Height() - 20), "OK: renew DHCP   CAN: back",
                   CLR_TEXT_DIM, CLR_BG);

    View_NetUpdate();
}

static void View_NetUpdate(void)
{
    uint16_t w = TFT_Width();
    char     buf[40];
    uint16_t card1_y = ui_tall() ? 56 : 44;
    uint16_t card2_y = ui_tall() ? 126 : 78;
    uint16_t y       = ui_tall() ? 260 : 152;
    uint16_t gap     = ui_tall() ? 34 : 22;

    /* 链路状态 */
    ui_text(0, (uint16_t)(w - 60), (uint16_t)(card1_y + 5), Net_LinkUp() ? "UP" : "DOWN",
            Net_LinkUp() ? CLR_GREEN : CLR_RED, CLR_CARD);

    /* IP */
    if(Net_DhcpOk())
    {
        Net_FormatIP(buf, Net_IP());
        ui_text(1, 16, (uint16_t)(card2_y + 26), buf, CLR_TEXT, CLR_CARD);
    }
    else
    {
        ui_text(1, 16, (uint16_t)(card2_y + 26), Net_LinkUp() ? "obtaining..." : "0.0.0.0",
                CLR_TEXT_DIM, CLR_CARD);
    }

    ui_text(2, 8, y, "MASK", CLR_TEXT_DIM, CLR_BG);
    Net_FormatIP(buf, Net_Mask());
    ui_text(3, 60, y, buf, CLR_VALUE, CLR_BG);

    ui_text(4, 8, (uint16_t)(y + gap), "GATE", CLR_TEXT_DIM, CLR_BG);
    Net_FormatIP(buf, Net_Gw());
    ui_text(5, 60, (uint16_t)(y + gap), buf, CLR_VALUE, CLR_BG);

    ui_text(6, 8, (uint16_t)(y + 2 * gap), "MAC", CLR_TEXT_DIM, CLR_BG);
    Net_FormatMac(buf, Net_Mac());
    ui_text(7, 60, (uint16_t)(y + 2 * gap), buf, CLR_VALUE, CLR_BG);

    ui_text(8, 8, (uint16_t)(y + 3 * gap), "DHCP", CLR_TEXT_DIM, CLR_BG);
    ui_text(9, 60, (uint16_t)(y + 3 * gap), Net_DhcpOk() ? "OK" : "waiting",
            Net_DhcpOk() ? CLR_GREEN : CLR_YELLOW, CLR_BG);
}

/* ================================================================== */
/* 按键测试页                                                          */
/* ================================================================== */
#define KT_W        48
#define KT_H        54

static uint16_t kt_y(void)
{
    return ui_tall() ? 150 : 80;
}

static void View_KeyTest(void)
{
    uint8_t i;

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("系统测试", 0);

    for(i = 0; i < 4; i++)
    {
        uint16_t x = (uint16_t)(10 + i * 57);

        ui_round_fill(x, kt_y(), KT_W, KT_H, CLR_CARD);
        TFT_Rect(x, kt_y(), KT_W, KT_H, CLR_SEP);
    }

    TFT_ShowString(10, (uint16_t)(kt_y() + KT_H + 12), "PC1  PC0  PD4  PA3", CLR_TEXT_DIM, CLR_BG);
    GBK_DrawUtf8(10,  (uint16_t)(kt_y() + KT_H + 30), "上",   CLR_ACCENT, CLR_BG, 16);
    GBK_DrawUtf8(67,  (uint16_t)(kt_y() + KT_H + 30), "下",   CLR_ACCENT, CLR_BG, 16);
    GBK_DrawUtf8(124, (uint16_t)(kt_y() + KT_H + 30), "确定", CLR_ACCENT, CLR_BG, 16);
    GBK_DrawUtf8(181, (uint16_t)(kt_y() + KT_H + 30), "返回", CLR_ACCENT, CLR_BG, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), TFT_Width(), CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20),
                 "OK 蜂鸣器   CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    s_last_btn = 0xFF;          /* 强制首帧全画 */
    View_KeyTestUpdate();
}

static void View_KeyTestUpdate(void)
{
    uint8_t i;
    uint8_t btn = Board_Buttons();

    if(btn == s_last_btn)
    {
        return;                 /* 没变化就不重画，零闪烁 */
    }
    s_last_btn = btn;

    for(i = 0; i < 4; i++)
    {
        uint16_t x  = (uint16_t)(10 + i * 57);
        uint8_t  on = (uint8_t)((btn >> i) & 0x01);

        TFT_FillRect((uint16_t)(x + 3), (uint16_t)(kt_y() + 3), (uint16_t)(KT_W - 6), (uint16_t)(KT_H - 6),
                     on ? CLR_GREEN : CLR_CARD);
        TFT_ShowBig((uint16_t)(x + 16), (uint16_t)(kt_y() + 15), on ? "1" : "0",
                    on ? CLR_BG : CLR_TEXT_DIM, on ? CLR_GREEN : CLR_CARD);
    }
}

/* ================================================================== */
/* W25Q128 测试页                                                      */
/* ================================================================== */
static void View_W25Q(void)
{
    uint16_t w = TFT_Width();
    uint8_t  tall = ui_tall();
    uint16_t card_y = tall ? 56 : 44;
    uint16_t card_h = tall ? 270 : 150;

    s_w25q_result = 0;
    s_font_mask = W25Q_DetectFonts();
    s_ascii_mask = W25Q_DetectAsciiFonts();
    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("存储测试", 0);

    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20),
                 "OK 自检   CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    View_W25QUpdate();
}

static void View_W25QUpdate(void)
{
    char     buf[24];
    char     fbuf[16];
    char     abuf[16];
    uint32_t id = W25Q_ReadJedecID();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t row1 = (uint16_t)(card_y + 12);
    uint16_t row2 = (uint16_t)(card_y + 42);
    uint16_t row3 = (uint16_t)(card_y + 72);
    uint16_t row4 = (uint16_t)(card_y + 102);
    uint16_t row5 = (uint16_t)(card_y + 132);

    sprintf(buf, "%06lX", (unsigned long)id);
    GBK_DrawUtf8(16, row1, "芯片编号", CLR_TEXT_DIM, CLR_CARD, 16);
    ui_text(1, 120, row1, buf, CLR_VALUE, CLR_CARD);

    GBK_DrawUtf8(16, row2, "容量", CLR_TEXT_DIM, CLR_CARD, 16);
    ui_text(3, 120, row2, "16 MB", CLR_VALUE, CLR_CARD);

    GBK_DrawUtf8(16, row3, "自检", CLR_TEXT_DIM, CLR_CARD, 16);
    TFT_FillRect(116, (uint16_t)(row3 - 2), 110, 20, CLR_CARD);
    if(s_w25q_result == 1)
    {
        GBK_DrawUtf8(120, row3, "通过", CLR_GREEN, CLR_CARD, 16);
    }
    else if(s_w25q_result == 2)
    {
        GBK_DrawUtf8(120, row3, "失败", CLR_RED, CLR_CARD, 16);
    }
    else
    {
        GBK_DrawUtf8(120, row3, "未测试", CLR_YELLOW, CLR_CARD, 16);
    }

    W25Q_FontMaskString(s_font_mask, fbuf, sizeof(fbuf));
    GBK_DrawUtf8(16, row4, "中文字库", CLR_TEXT_DIM, CLR_CARD, 16);
    ui_text(7, 120, row4, fbuf,
            (s_font_mask == 0x07) ? CLR_GREEN : CLR_YELLOW, CLR_CARD);

    W25Q_FontMaskString(s_ascii_mask, abuf, sizeof(abuf));
    GBK_DrawUtf8(16, row5, "ASCII字库", CLR_TEXT_DIM, CLR_CARD, 16);
    ui_text(9, 120, row5, abuf,
            (s_ascii_mask == 0x07) ? CLR_GREEN : CLR_YELLOW, CLR_CARD);

    if(ui_tall())
    {
        GBK_DrawUtf8(16, (uint16_t)(card_y + 170),
                     "自检使用最后一个 4KB 扇区", CLR_TEXT_DIM, CLR_CARD, 16);
        GBK_DrawUtf8(16, (uint16_t)(card_y + 192),
                     "测试完成后会自动擦除", CLR_TEXT_DIM, CLR_CARD, 16);
    }
}

/* ================================================================== */
/* GBK 中文显示测试页                                                  */
/* ================================================================== */
static void View_GbkFont(void)
{
    uint16_t w = TFT_Width();
    uint8_t  tall = ui_tall();
    uint16_t y20 = tall ? 80 : 60;
    uint16_t y16 = tall ? 190 : 120;
    uint16_t y12 = tall ? 290 : 180;

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("字库测试", 0);

    GBK_DrawUtf8(8, y20, "20px", CLR_TEXT_DIM, CLR_BG, 20);
    GBK_DrawUtf8(56, y20, "中文字库", CLR_TEXT, CLR_BG, 20);

    GBK_DrawUtf8(8, y16, "16px", CLR_TEXT_DIM, CLR_BG, 16);
    GBK_DrawUtf8(56, y16, "三套字库", CLR_TEXT, CLR_BG, 16);

    GBK_DrawUtf8(8, y12, "12px", CLR_TEXT_DIM, CLR_BG, 12);
    GBK_DrawUtf8(56, y12, "中文字库", CLR_TEXT, CLR_BG, 12);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20), "CAN 返回",
                 CLR_TEXT_DIM, CLR_BG, 16);
}

/* ================================================================== */
/* TOF200F 测距页                                                      */
/* ================================================================== */
static void View_TofDiagram(uint16_t dy)
{
    uint16_t marker_x;

    /* 机身 */
    ui_round_fill(16, (uint16_t)(dy + 18), 120, 34, CLR_BG);
    TFT_HLine(16, (uint16_t)(dy + 18), 120, CLR_TEXT_DIM);
    TFT_HLine(16, (uint16_t)(dy + 51), 120, CLR_TEXT_DIM);
    TFT_VLine(16, (uint16_t)(dy + 18), 34, CLR_TEXT_DIM);
    TFT_VLine(135, (uint16_t)(dy + 18), 34, CLR_TEXT_DIM);

    /* 激光头 */
    ui_round_fill(136, (uint16_t)(dy + 22), 24, 26, CLR_SEL);

    /* 激光束 */
    TFT_HLine(160, (uint16_t)(dy + 35), 56, CLR_ACCENT);
    TFT_HLine(210, (uint16_t)(dy + 31), 8, CLR_ACCENT);
    TFT_HLine(210, (uint16_t)(dy + 39), 8, CLR_ACCENT);

    /* 当前测量起点 */
    marker_x = s_tof_body_origin ? 16 : 160;
    TFT_VLine(marker_x, (uint16_t)(dy + 12), 44, CLR_RED);
    TFT_ShowString((uint16_t)(marker_x + 3), dy,
                   s_tof_body_origin ? "+72" : "0",
                   CLR_RED, CLR_CARD);
}

static void View_Tof(void)
{
    uint16_t w = TFT_Width();
    uint8_t  tall = ui_tall();
    uint16_t card_y = tall ? 56 : 44;
    uint16_t card_h = tall ? 260 : 238;
    uint16_t set_y = (uint16_t)(card_y + 142);
    uint16_t dia_y = (uint16_t)(card_y + 180);

    if(!s_tof_set_loaded)
    {
        uint8_t v = 0xFF;

        s_tof_set_loaded = 1;
        if(W25Q_Read(TOF_SET_ADDR, &v, 1) && (v <= 1))
        {
            s_tof_body_origin = v;
        }
    }

    ui_invalidate();
    s_tof_last[0] = '\0';
    s_tof_state = 0;
    TFT_Fill(CLR_BG);
    ui_header("TOF 测距", 0);

    ui_round_fill(4, card_y, (uint16_t)(w - 8), card_h, CLR_CARD);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 10), "距离", CLR_TEXT_DIM, CLR_CARD, 16);

    TFT_HLine(8, (uint16_t)(card_y + 116), (uint16_t)(w - 16), CLR_SEP);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 122), "测量起点", CLR_TEXT_DIM, CLR_CARD, 16);

    /* 激光头选项 */
    ui_round_fill(12, set_y, 100, 28,
                  s_tof_body_origin ? CLR_BG : CLR_SEL);
    GBK_DrawUtf8(24, (uint16_t)(set_y + 6), "激光头",
                 s_tof_body_origin ? CLR_TEXT : TFT_WHITE,
                 s_tof_body_origin ? CLR_BG : CLR_SEL, 16);

    /* 机身选项 */
    ui_round_fill(128, set_y, 100, 28,
                  s_tof_body_origin ? CLR_SEL : CLR_BG);
    GBK_DrawUtf8(150, (uint16_t)(set_y + 6), "机身",
                 s_tof_body_origin ? TFT_WHITE : CLR_TEXT,
                 s_tof_body_origin ? CLR_SEL : CLR_BG, 16);

    View_TofDiagram(dia_y);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20),
                 "OK 切换   CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    View_TofUpdate();
}

static void View_TofUpdate(void)
{
    uint16_t mm;
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t big_y = (uint16_t)(card_y + 30);
    uint8_t  ok = TOF200F_GetDistance(&mm);
    char     num[12];
    uint16_t num_w;
    uint16_t x;

    if(ok)
    {
        if(s_tof_body_origin)
        {
            mm = (uint16_t)(mm + 72u);
        }

        snprintf(num, sizeof(num), "%u.%u",
                 (unsigned int)(mm / 10), (unsigned int)(mm % 10));

        if((s_tof_state != 1) || (strcmp(num, s_tof_last) != 0))
        {
            if(s_tof_state != 1)
            {
                TFT_FillRect(4, big_y, (uint16_t)(w - 8), 84, CLR_CARD);
            }
            else if(strlen(num) != strlen(s_tof_last))
            {
                TFT_FillRect(4, big_y, (uint16_t)(w - 8), 66, CLR_CARD);
            }

            num_w = TFT_MeasureBig64(num);
            x = (uint16_t)((w > num_w) ? ((w - num_w) / 2) : 4);

            TFT_ShowBig64(x, big_y, num, CLR_GREEN, CLR_CARD);

            if(s_tof_state != 1)
            {
                TFT_ShowString((uint16_t)((w - 16) / 2), (uint16_t)(big_y + 68),
                               "cm", CLR_TEXT_DIM, CLR_CARD);
            }

            strcpy(s_tof_last, num);
            s_tof_state = 1;
        }
    }
    else
    {
        if(s_tof_state != 2)
        {
            TFT_FillRect(4, big_y, (uint16_t)(w - 8), 84, CLR_CARD);
            TFT_ShowString(16, (uint16_t)(big_y + 24), "NO DATA",
                           CLR_YELLOW, CLR_CARD);
            s_tof_last[0] = '\0';
            s_tof_state = 2;
        }
    }
}

/* ================================================================== */
/* 4G 模组测试页                                                       */
/* ================================================================== */
static void View_LteInfo(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t card_h = ui_tall() ? 240 : 220;
    uint16_t y;

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("4G 模块信息", 0);
    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);

    y = (uint16_t)(card_y + 8);
    GBK_DrawUtf8(12, y, "型号", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(12, (uint16_t)(y + 24), "固件", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(12, (uint16_t)(y + 48), "SIM", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(12, (uint16_t)(y + 72), "信号", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(12, (uint16_t)(y + 96), "注册", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(12, (uint16_t)(y + 120), "附着", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(12, (uint16_t)(y + 144), "IP", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(12, (uint16_t)(y + 168), "IMEI", CLR_TEXT_DIM, CLR_CARD, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20), "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    View_LteInfoUpdate();
}

static void View_LteInfoUpdate(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t y = (uint16_t)(card_y + 8);
    char buf[24];

    if(s_lte_pending)
    {
        ui_text(0, 64, y, "READING...", CLR_YELLOW, CLR_CARD);
        return;
    }
    if(!s_lte_ok)
    {
        ui_text(0, 64, y, "NO RESPONSE", CLR_RED, CLR_CARD);
        return;
    }

    ui_text(0, 64, y, s_lte_info.model, CLR_TEXT, CLR_CARD);
    ui_text(1, 64, (uint16_t)(y + 24), s_lte_info.fw, CLR_TEXT, CLR_CARD);
    ui_text(2, 64, (uint16_t)(y + 48), s_lte_info.sim_ready ? "READY" : "NO", CLR_VALUE, CLR_CARD);
    snprintf(buf, sizeof(buf), "%u", (unsigned int)s_lte_info.csq);
    ui_text(3, 64, (uint16_t)(y + 72), buf, CLR_VALUE, CLR_CARD);
    snprintf(buf, sizeof(buf), "%u", (unsigned int)s_lte_info.creg);
    ui_text(4, 64, (uint16_t)(y + 96), buf, CLR_VALUE, CLR_CARD);
    ui_text(5, 64, (uint16_t)(y + 120), s_lte_info.attached ? "YES" : "NO", CLR_VALUE, CLR_CARD);
    ui_text(6, 64, (uint16_t)(y + 144), s_lte_info.ip, CLR_TEXT, CLR_CARD);
    ui_text(7, 64, (uint16_t)(y + 168), s_lte_info.imei, CLR_TEXT, CLR_CARD);

    (void)w;
}

static void View_LteSignal(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t card_h = ui_tall() ? 170 : 140;
    uint16_t y = (uint16_t)(card_y + 12);

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("4G 信号测试", 0);
    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);

    GBK_DrawUtf8(16, y, "CSQ", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 34), "CEREG", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 68), "状态", CLR_TEXT_DIM, CLR_CARD, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20), "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    View_LteSignalUpdate();
}

static void View_LteSignalUpdate(void)
{
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t y = (uint16_t)(card_y + 12);
    char buf[24];

    if(s_lte_pending)
    {
        ui_text(0, 88, y, "READING...", CLR_YELLOW, CLR_CARD);
        return;
    }
    if(!s_lte_ok)
    {
        ui_text(0, 88, y, "NO RESPONSE", CLR_RED, CLR_CARD);
        return;
    }

    snprintf(buf, sizeof(buf), "%u", (unsigned int)s_lte_csq);
    ui_text(0, 88, y, buf, CLR_VALUE, CLR_CARD);
    snprintf(buf, sizeof(buf), "%u", (unsigned int)s_lte_creg);
    ui_text(1, 88, (uint16_t)(y + 34), buf, CLR_VALUE, CLR_CARD);
    ui_text(2, 88, (uint16_t)(y + 68),
            ((s_lte_creg == 1) || (s_lte_creg == 5)) ? "REGISTERED" : "NOT REG",
            ((s_lte_creg == 1) || (s_lte_creg == 5)) ? CLR_GREEN : CLR_RED,
            CLR_CARD);
}

static void View_LtePing(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t card_h = ui_tall() ? 150 : 120;
    uint16_t y = (uint16_t)(card_y + 14);

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("Ping 服务器", 0);
    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);

    GBK_DrawUtf8(16, y, "目标", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 38), "结果", CLR_TEXT_DIM, CLR_CARD, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20), "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    View_LtePingUpdate();
}

static void View_LtePingUpdate(void)
{
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t y = (uint16_t)(card_y + 14);

    ui_text(0, 72, y, "106.52.59.186", CLR_TEXT, CLR_CARD);
    if(s_lte_pending)
    {
        ui_text(1, 72, (uint16_t)(y + 38), "TESTING...", CLR_YELLOW, CLR_CARD);
    }
    else
    {
        ui_text(1, 72, (uint16_t)(y + 38),
                s_lte_ok ? "PING OK" : "PING FAIL",
                s_lte_ok ? CLR_GREEN : CLR_RED, CLR_CARD);
    }
}

static void View_LteTcp(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t card_h = ui_tall() ? 180 : 150;
    uint16_t y = (uint16_t)(card_y + 14);

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("TCP HTTP 测试", 0);
    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);

    GBK_DrawUtf8(16, y, "目标", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 38), "连接", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(y + 72), "发送", CLR_TEXT_DIM, CLR_CARD, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20), "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    View_LteTcpUpdate();
}

static void View_LteTcpUpdate(void)
{
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t y = (uint16_t)(card_y + 14);

    ui_text(0, 72, y, "106.52.59.186:80", CLR_TEXT, CLR_CARD);
    if(s_lte_pending)
    {
        ui_text(1, 72, (uint16_t)(y + 38), "TESTING...", CLR_YELLOW, CLR_CARD);
        return;
    }
    ui_text(1, 72, (uint16_t)(y + 38),
            s_lte_open_ok ? "OPEN OK" : "OPEN FAIL",
            s_lte_open_ok ? CLR_GREEN : CLR_RED, CLR_CARD);
    ui_text(2, 72, (uint16_t)(y + 72),
            s_lte_send_ok ? "SEND OK" : "SEND FAIL",
            s_lte_send_ok ? CLR_GREEN : CLR_RED, CLR_CARD);
}

/* ================================================================== */
/* 万年历                                                              */
/* ================================================================== */
static uint8_t calendar_term_for_day(uint16_t y, uint8_t m, uint8_t d, uint8_t *idx)
{
    uint8_t k;

    for(k = 0; k < 2; k++)
    {
        uint8_t i = (uint8_t)((m - 1) * 2 + k);

        if(SolarTerm_Day(y, m, i) == d)
        {
            if(idx)
            {
                *idx = i;
            }
            return 1;
        }
    }
    return 0;
}

static uint8_t calendar_next_term(uint16_t y, uint8_t m, uint8_t d,
                                  uint8_t *idx, uint8_t *tm, uint8_t *td)
{
    uint8_t pass;
    uint8_t i;

    for(pass = 0; pass < 2; pass++)
    {
        uint16_t yy = (uint16_t)(y + pass);

        for(i = 0; i < 24; i++)
        {
            uint8_t mm = (uint8_t)(i / 2 + 1);
            uint8_t dd = SolarTerm_Day(yy, mm, i);

            if(dd == 0)
            {
                continue;
            }
            if((pass == 0) && ((mm < m) || ((mm == m) && (dd < d))))
            {
                continue;
            }
            if(idx) *idx = i;
            if(tm)  *tm = mm;
            if(td)  *td = dd;
            return 1;
        }
    }
    return 0;
}

static void calendar_draw_top(void)
{
    sys_time_t  t;
    lunar_date_t ld;
    char        timebuf[12];
    char        buf[48];
    uint8_t     term_idx;
    uint8_t     next_m, next_d;
    uint16_t    top_y = ui_tall() ? 40 : 38;

    SYS_TIME_Get(&t);

    snprintf(timebuf, sizeof(timebuf), "%02u:%02u:%02u",
             (unsigned int)t.hour, (unsigned int)t.minute, (unsigned int)t.second);
    TFT_ShowBig(12, (uint16_t)(top_y + 2), timebuf, CLR_TEXT, CLR_CARD);

    snprintf(buf, sizeof(buf), "%04u-%02u-%02u",
             (unsigned int)t.year, (unsigned int)t.month, (unsigned int)t.day);
    TFT_ShowString(12, (uint16_t)(top_y + 30), buf, CLR_TEXT, CLR_CARD);

    snprintf(buf, sizeof(buf), "周%s", Calendar_WeekdayName(
             Calendar_Weekday(t.year, t.month, t.day)));
    GBK_DrawUtf8(100, (uint16_t)(top_y + 30), buf, CLR_TEXT, CLR_CARD, 16);

    if(Lunar_FromSolar(t.year, t.month, t.day, &ld))
    {
        snprintf(buf, sizeof(buf), "农历%s%s%s",
                 Lunar_YearName(ld.year),
                 Lunar_MonthName(ld.month, ld.leap),
                 Lunar_DayName(ld.day));
    }
    else
    {
        snprintf(buf, sizeof(buf), "农历--");
    }
    GBK_DrawUtf8(12, (uint16_t)(top_y + 47), buf, CLR_TEXT_DIM, CLR_CARD, 12);

    if(calendar_term_for_day(t.year, t.month, t.day, &term_idx))
    {
        snprintf(buf, sizeof(buf), "节气%s", SolarTerm_Name(term_idx));
    }
    else if(calendar_next_term(t.year, t.month, t.day, &term_idx, &next_m, &next_d))
    {
        snprintf(buf, sizeof(buf), "下个%s%u/%u",
                 SolarTerm_Name(term_idx), (unsigned int)next_m, (unsigned int)next_d);
    }
    else
    {
        buf[0] = '\0';
    }
    GBK_DrawUtf8(136, (uint16_t)(top_y + 47), buf, CLR_RED, CLR_CARD, 12);
}

static void View_Calendar(void)
{
    uint16_t w = TFT_Width();
    uint8_t  tall = ui_tall();
    uint16_t top_y = tall ? 40 : 38;
    uint16_t top_h = tall ? 72 : 64;
    uint16_t month_y = (uint16_t)(top_y + top_h + 2);
    uint16_t week_y = (uint16_t)(month_y + 20);
    uint16_t grid_y = (uint16_t)(week_y + 18);
    uint16_t row_h = tall ? 32 : 24;
    uint16_t cell_w = (uint16_t)(w / 7);
    uint16_t start_x = (uint16_t)((w - cell_w * 7) / 2);
    uint8_t  first;
    uint8_t  days;
    uint8_t  i;
    char     buf[24];
    sys_time_t t;

    SYS_TIME_Get(&t);

    if((s_cal_year == 0) || (s_cal_month == 0))
    {
        s_cal_year = t.year;
        s_cal_month = t.month;
    }

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("万年历", 0);

    ui_round_fill(4, top_y, (uint16_t)(w - 8), top_h, CLR_CARD);
    calendar_draw_top();

    /* 月份标题 */
    TFT_ShowString(8, (uint16_t)(month_y + 2), "<", CLR_TEXT_DIM, CLR_BG);
    TFT_ShowString((uint16_t)(w - 16), (uint16_t)(month_y + 2), ">", CLR_TEXT_DIM, CLR_BG);
    snprintf(buf, sizeof(buf), "%u年%u月",
             (unsigned int)s_cal_year, (unsigned int)s_cal_month);
    GBK_DrawUtf8(80, (uint16_t)(month_y + 2), buf, CLR_TEXT, CLR_BG, 16);

    /* 星期 */
    for(i = 0; i < 7; i++)
    {
        uint16_t x = (uint16_t)(start_x + i * cell_w + (cell_w - 12) / 2);
        uint16_t clr = (i == 0) ? CLR_RED : ((i == 6) ? CLR_SEL : CLR_TEXT_DIM);

        GBK_DrawUtf8(x, (uint16_t)(week_y + 2), Calendar_WeekdayName(i),
                     clr, CLR_BG, 12);
    }
    TFT_HLine(0, (uint16_t)(week_y + 16), w, CLR_SEP);

    /* 日期格 */
    TFT_FillRect(0, grid_y, w, (uint16_t)(row_h * 6), CLR_BG);
    first = Calendar_Weekday(s_cal_year, s_cal_month, 1);
    days = Calendar_DaysInMonth(s_cal_year, s_cal_month);

    for(i = 0; i < 42; i++)
    {
        int16_t day = (int16_t)(i - first + 1);
        uint16_t y = (uint16_t)(grid_y + (i / 7) * row_h);
        uint16_t x = (uint16_t)(start_x + (i % 7) * cell_w);
        uint8_t in_month = 1;
        uint8_t term_idx;
        uint8_t is_today;
        uint16_t fg;
        uint16_t bg;
        uint16_t tx;
        uint8_t  len;

        if(day <= 0)
        {
            in_month = 0;
            day = (int16_t)(Calendar_DaysInMonth(
                  (s_cal_month == 1) ? (uint16_t)(s_cal_year - 1) : s_cal_year,
                  (s_cal_month == 1) ? 12 : (uint8_t)(s_cal_month - 1)) + day);
        }
        else if(day > days)
        {
            in_month = 0;
            day = (int16_t)(day - days);
        }

        is_today = (in_month && (s_cal_year == t.year) &&
                    (s_cal_month == t.month) && (day == t.day)) ? 1 : 0;

        if(is_today)
        {
            ui_round_fill((uint16_t)(x + 2), (uint16_t)(y + 1),
                          (uint16_t)(cell_w - 4), (uint16_t)(row_h - 2), CLR_SEL);
            bg = CLR_SEL;
            fg = TFT_WHITE;
        }
        else
        {
            bg = CLR_BG;
            fg = in_month ? CLR_TEXT : CLR_TEXT_DIM;
        }

        snprintf(buf, sizeof(buf), "%u", (unsigned int)day);
        len = (uint8_t)strlen(buf);
        tx = (uint16_t)(x + (cell_w - len * 8) / 2);
        TFT_ShowString(tx, (uint16_t)(y + (row_h - 16) / 2), buf, fg, bg);

        if(in_month && calendar_term_for_day(s_cal_year, s_cal_month,
                                             (uint8_t)day, &term_idx))
        {
            TFT_FillRect((uint16_t)(x + cell_w - 6), (uint16_t)(y + row_h - 5),
                         3, 3, is_today ? TFT_WHITE : CLR_RED);
        }
    }

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 18),
                 "UP/DN 换月  OK 本月  CAN 返回", CLR_TEXT_DIM, CLR_BG, 12);

    s_cal_last_day = t.day;
    s_cal_last_sec = t.second;
}

static void View_CalendarUpdate(void)
{
    sys_time_t t;
    char       timebuf[12];
    uint16_t   top_y = ui_tall() ? 40 : 38;

    SYS_TIME_Get(&t);

    if(t.day != s_cal_last_day)
    {
        View_Calendar();
        return;
    }
    if(t.second != s_cal_last_sec)
    {
        s_cal_last_sec = t.second;
        snprintf(timebuf, sizeof(timebuf), "%02u:%02u:%02u",
                 (unsigned int)t.hour, (unsigned int)t.minute,
                 (unsigned int)t.second);
        TFT_ShowBig(12, (uint16_t)(top_y + 2), timebuf, CLR_TEXT, CLR_CARD);
    }
}

/* ================================================================== */
/* 基站定位信息                                                        */
/* ================================================================== */
static uint8_t lbs_utf8_char_len(uint8_t b)
{
    if(b < 0x80)          return 1;
    if((b & 0xE0) == 0xC0) return 2;
    if((b & 0xF0) == 0xE0) return 3;
    if((b & 0xF8) == 0xF0) return 4;
    return 1;
}

static void lbs_draw_address(const char *text, uint16_t x, uint16_t y,
                             uint16_t max_w, uint8_t max_lines)
{
    uint16_t i = 0;
    uint16_t len = (uint16_t)strlen(text);
    uint8_t  line = 0;

    while((i < len) && (line < max_lines))
    {
        char     buf[40];
        uint16_t n = 0;
        uint16_t pix = 0;

        while(i < len)
        {
            uint8_t cl = lbs_utf8_char_len((uint8_t)text[i]);
            uint16_t cw = (cl == 1) ? 8 : 16;

            if((uint16_t)(pix + cw) > max_w)
            {
                break;
            }
            if((uint16_t)(i + cl) > len)
            {
                cl = 1;
                cw = 8;
            }
            if(n + cl >= sizeof(buf))
            {
                break;
            }
            memcpy(&buf[n], &text[i], cl);
            n = (uint16_t)(n + cl);
            i = (uint16_t)(i + cl);
            pix = (uint16_t)(pix + cw);
        }
        buf[n] = '\0';
        GBK_DrawUtf8(x, (uint16_t)(y + line * 22), buf, CLR_TEXT, CLR_CARD, 16);
        line++;
    }
}

static void View_LbsLoc(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t card_h = ui_tall() ? 230 : 200;

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("基站定位信息", 0);

    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 12), "状态", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 48), "坐标", CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 84), "地址", CLR_TEXT_DIM, CLR_CARD, 16);

    GBK_DrawUtf8(72, (uint16_t)(card_y + 12), "正在定位...",
                 CLR_YELLOW, CLR_CARD, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20),
                 "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    s_lbs_pending = 1;
}

static void View_LbsLocUpdate(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    char     buf[80];

    TFT_FillRect(70, (uint16_t)(card_y + 8), (uint16_t)(w - 86), 24, CLR_CARD);
    TFT_FillRect(16, (uint16_t)(card_y + 44), (uint16_t)(w - 32), 26, CLR_CARD);
    TFT_FillRect(16, (uint16_t)(card_y + 108), (uint16_t)(w - 32), 92, CLR_CARD);

    if(s_lbs_state == 1)
    {
        GBK_DrawUtf8(70, (uint16_t)(card_y + 12), "定位成功",
                     CLR_GREEN, CLR_CARD, 16);

        snprintf(buf, sizeof(buf), "%s,%s  R=%u",
                 s_lbs.longitude, s_lbs.latitude, (unsigned int)s_lbs.range);
        TFT_ShowString(16, (uint16_t)(card_y + 48), buf, CLR_VALUE, CLR_CARD);

        if(s_lbs.address[0])
        {
            lbs_draw_address(s_lbs.address, 16, (uint16_t)(card_y + 112),
                             (uint16_t)(w - 32), 4);
        }
        else
        {
            GBK_DrawUtf8(16, (uint16_t)(card_y + 112), "未获取到地址",
                         CLR_TEXT_DIM, CLR_CARD, 16);
        }
    }
    else
    {
        GBK_DrawUtf8(70, (uint16_t)(card_y + 12), "定位失败",
                     CLR_RED, CLR_CARD, 16);
        GBK_DrawUtf8(16, (uint16_t)(card_y + 112), "请检查网络/OpenCellID",
                     CLR_TEXT_DIM, CLR_CARD, 16);
    }
}

/* ================================================================== */
/* 网络校时                                                            */
/* ================================================================== */
static void View_TimeSync(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    uint16_t card_h = ui_tall() ? 180 : 150;

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("网络校时", 0);

    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 12), "4G 基站时间",
                 CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 48), "状态",
                 CLR_TEXT_DIM, CLR_CARD, 16);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 94), "设备时间",
                 CLR_TEXT_DIM, CLR_CARD, 16);

    GBK_DrawUtf8(80, (uint16_t)(card_y + 48), "正在获取...",
                 CLR_YELLOW, CLR_CARD, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20),
                 "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    s_time_pending = 1;
}

static void View_TimeSyncUpdate(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_y = ui_tall() ? 56 : 44;
    char     buf[32];

    TFT_FillRect(72, (uint16_t)(card_y + 44), (uint16_t)(w - 88), 24, CLR_CARD);
    TFT_FillRect(16, (uint16_t)(card_y + 90), (uint16_t)(w - 32), 24, CLR_CARD);

    if(s_time_ok)
    {
        GBK_DrawUtf8(80, (uint16_t)(card_y + 48), "成功",
                     CLR_GREEN, CLR_CARD, 16);
        SYS_TIME_Format(buf, sizeof(buf));
        GBK_DrawUtf8(16, (uint16_t)(card_y + 94), buf,
                     CLR_VALUE, CLR_CARD, 16);
    }
    else
    {
        GBK_DrawUtf8(80, (uint16_t)(card_y + 48), "失败",
                     CLR_RED, CLR_CARD, 16);
        GBK_DrawUtf8(16, (uint16_t)(card_y + 94), "未获取到基站时间",
                     CLR_TEXT_DIM, CLR_CARD, 16);
    }
}

/* ================================================================== */
/* 电池页                                                              */
/* ================================================================== */
static void View_Battery(void)
{
    uint16_t w = TFT_Width();
    uint8_t  tall = ui_tall();
    uint16_t card_y = tall ? 56 : 44;
    uint16_t card_h = tall ? 80 : 66;
    uint16_t bar_y  = tall ? 150 : 120;

    ui_invalidate();
    s_icon_pct = 0xFF;
    TFT_Fill(CLR_BG);
    ui_header("电池", 0);

    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);
    GBK_DrawUtf8(16, (uint16_t)(card_y + 6), "电池电压", CLR_TEXT_DIM, CLR_CARD, 16);
    ui_battery_icon((uint16_t)(w - 44), (uint16_t)(card_y + 6),
                    Board_Battery_Percent(), CLR_GREEN, CLR_CARD);

    /* 电量条底 */
    ui_round_fill(8, bar_y, (uint16_t)(w - 16), 16, CLR_CARD);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20), "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    s_last_bar = 0xFFFF;
    View_BatteryUpdate();
}

static void View_BatteryUpdate(void)
{
    uint16_t w   = TFT_Width();
    uint16_t mv  = Board_Battery_mV();
    uint8_t  pct = Board_Battery_Percent();
    char     buf[40];
    uint16_t barw = (uint16_t)(w - 20);
    uint16_t newfill, oldfill;
    uint16_t barclr;
    uint8_t  tall = ui_tall();
    uint16_t card_y = tall ? 56 : 44;
    uint16_t bar_y  = tall ? 150 : 120;
    uint16_t volt_y = tall ? 84 : 70;
    uint16_t unit_y = tall ? 92 : 78;
    uint16_t pct_y  = tall ? 180 : 142;
    uint16_t mv_y   = tall ? 214 : 170;
    uint16_t div_y  = tall ? 246 : 192;
    uint16_t vref_y = tall ? 278 : 212;
    uint16_t cal_y  = tall ? 310 : 232;

    /* 大号电压（字符串缓存，不变就不重画） */
    sprintf(buf, "%u.%02u", (unsigned int)(mv / 1000), (unsigned int)((mv % 1000) / 10));
    ui_text(0, 16, volt_y, buf, CLR_TEXT, CLR_CARD);
    ui_text(1, 120, unit_y, "V", CLR_TEXT_DIM, CLR_CARD);

    /* 图标 */
    barclr = (pct > 60) ? CLR_GREEN : ((pct > 25) ? CLR_YELLOW : CLR_RED);
    ui_battery_icon((uint16_t)(w - 44), (uint16_t)(card_y + 6), pct, barclr, CLR_CARD);

    /* 电量条：只画变化的那一段 */
    newfill = (uint16_t)((barw * pct) / 100);
    if(s_last_bar == 0xFFFF)
    {
        oldfill = 0;
    }
    else
    {
        oldfill = s_last_bar;
    }

    if(newfill > oldfill)
    {
        ui_round_fill((uint16_t)(10 + oldfill), (uint16_t)(bar_y + 2),
                      (uint16_t)(newfill - oldfill), 12, barclr);
    }
    else if(newfill < oldfill)
    {
        TFT_FillRect((uint16_t)(10 + newfill), (uint16_t)(bar_y + 2),
                     (uint16_t)(oldfill - newfill), 12, CLR_CARD);
    }
    s_last_bar = newfill;

    sprintf(buf, "%3u%%", (unsigned int)pct);
    ui_text(2, 8, pct_y, buf, CLR_YELLOW, CLR_BG);

    sprintf(buf, "%u mV  (pin %u mV)", (unsigned int)mv, (unsigned int)Board_Battery_Pin_mV());
    ui_text(3, 8, mv_y, buf, CLR_VALUE, CLR_BG);

    GBK_DrawUtf8(8, div_y,  "分压", CLR_TEXT_DIM, CLR_BG, 16);
    GBK_DrawUtf8(8, vref_y, "基准", CLR_TEXT_DIM, CLR_BG, 16);
    GBK_DrawUtf8(8, cal_y,  "校准", CLR_TEXT_DIM, CLR_BG, 16);

    sprintf(buf, "x%u/100", (unsigned int)BAT_DIVIDER_MUL);
    ui_text(4, 56, div_y, buf, CLR_TEXT_DIM, CLR_BG);

    sprintf(buf, "%u mV", (unsigned int)BAT_VREF_MV);
    ui_text(5, 56, vref_y, buf, CLR_TEXT_DIM, CLR_BG);

    sprintf(buf, "x%u/1000", (unsigned int)BAT_CAL_PERMILLE);
    ui_text(6, 56, cal_y, buf, CLR_TEXT_DIM, CLR_BG);
}

/* ================================================================== */
/* 关于页                                                              */
/* ================================================================== */
static void View_About(void)
{
    uint16_t w = TFT_Width();
    uint8_t  tall = ui_tall();
    uint16_t card_y = tall ? 56 : 44;
    uint16_t card_h = tall ? 96 : 78;
    uint16_t line1_y = tall ? 66 : 52;
    uint16_t line2_y = tall ? 90 : 74;
    uint16_t line3_y = tall ? 114 : 92;
    uint16_t build_y = tall ? 180 : 136;
    uint16_t date_y  = tall ? 202 : 154;
    uint16_t time_y  = tall ? 224 : 172;
    uint16_t keys_y  = tall ? 270 : 202;
    uint16_t key1_y  = tall ? 294 : 220;
    uint16_t key2_y  = tall ? 318 : 238;

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("关于", 0);

    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);
    TFT_ShowString(16, line1_y, "CH32V208WBU6", CLR_TEXT, CLR_CARD);
    TFT_ShowString(120, line1_y, MENU_FW_VERSION, CLR_VALUE, CLR_CARD);
    TFT_ShowString(16, line2_y, "RISC-V V4C 120MHz", CLR_TEXT_DIM, CLR_CARD);
    TFT_ShowString(16, line3_y, TFT_CurrentPanelName(), CLR_TEXT_DIM, CLR_CARD);

    GBK_DrawUtf8(8, build_y, "编译", CLR_TEXT_DIM, CLR_BG, 16);
    TFT_ShowString(8, date_y, __DATE__, CLR_VALUE, CLR_BG);
    TFT_ShowString(8, time_y, __TIME__, CLR_VALUE, CLR_BG);

    GBK_DrawUtf8(8, keys_y, "按键", CLR_TEXT_DIM, CLR_BG, 16);
    GBK_DrawUtf8(8, key1_y, "PC1 上 / PC0 下", CLR_TEXT, CLR_BG, 16);
    GBK_DrawUtf8(8, key2_y, "PD4 确定 / PA3 返回", CLR_TEXT, CLR_BG, 16);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20), "CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);
}


/* ================================================================== */
/* BLE 扫描页                                                          */
/* ================================================================== */


static uint8_t s_ble_msg_sel = 0;
static uint8_t s_ble_cache_ok = 0;
static uint8_t s_ble_cache_count = 0;
static uint8_t s_ble_cache_sel = 0;
static char    s_ble_cache_lines[BLE_LINK_LINES][BLE_LINK_LINE_LEN];

static void View_BleLink(void)
{
    uint16_t w = TFT_Width();
    uint8_t  tall = ui_tall();
    uint16_t card_y = tall ? 56 : 40;
    uint16_t card_h = tall ? 80 : 58;
    uint16_t box_y = (uint16_t)(card_y + card_h + 10);
    uint16_t box_h = (uint16_t)(TFT_Height() - 24 - box_y);

    s_ble_msg_sel = 0;
    s_ble_cache_ok = 0;
    s_ble_cache_count = 0;
    s_ble_cache_sel = 0;
    memset(s_ble_cache_lines, 0, sizeof(s_ble_cache_lines));
    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("BLE LINK", 0);

    /* 连接状态卡 */
    ui_round_fill(8, card_y, (uint16_t)(w - 16), card_h, CLR_CARD);

    /* 一条消息一个卡片 */
    ui_round_fill(4, box_y, (uint16_t)(w - 8), box_h, CLR_CARD);
    TFT_Rect(4, box_y, (uint16_t)(w - 8), box_h, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(box_y + 6), "接收",
                 CLR_TEXT_DIM, CLR_CARD, 16);
    TFT_HLine(8, (uint16_t)(box_y + 24), (uint16_t)(w - 16), CLR_SEP);

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    GBK_DrawUtf8(8, (uint16_t)(TFT_Height() - 20),
                 "UP/DN 翻看  OK PING  CAN 返回", CLR_TEXT_DIM, CLR_BG, 16);

    View_BleLinkUpdate();
}

static void View_BleLinkUpdate(void)
{
    uint8_t  i;
    char     buf[40];
    char     timebuf[12];
    char     pagebuf[12];
    uint16_t w = TFT_Width();
    uint8_t  conn = BleLink_ConnState();
    uint8_t  tall = ui_tall();
    uint8_t  count = BleLink_MsgCount();
    uint16_t card_y = tall ? 56 : 40;
    uint16_t box_y = (uint16_t)(card_y + (tall ? 80 : 58) + 10);
    uint16_t box_h = (uint16_t)(TFT_Height() - 24 - box_y);
    uint16_t body_y = (uint16_t)(box_y + 28);
    uint16_t body_h = (uint16_t)(box_y + box_h - body_y - 2);
    uint16_t line_gap = tall ? 38 : 22;

    if((count > 0) && (s_ble_msg_sel >= count))
    {
        s_ble_msg_sel = (uint8_t)(count - 1);
    }

    /* 连接状态 */
    ui_text(0, 16, (uint16_t)(card_y + 8), conn ? "CONNECTED" : "ADVERTISING",
            conn ? CLR_GREEN : CLR_YELLOW, CLR_CARD);

    sprintf(buf, "RX %lu B   TX %lu B",
            (unsigned long)BleLink_RxBytes(), (unsigned long)BleLink_TxBytes());
    ui_text(1, 16, (uint16_t)(card_y + 32), buf, CLR_TEXT, CLR_CARD);

    if(count == 0)
    {
        ui_text(8, 48, (uint16_t)(box_y + 6), "", CLR_VALUE, CLR_CARD);
        ui_text(9, (uint16_t)(w - 48), (uint16_t)(box_y + 6), "", CLR_TEXT_DIM, CLR_CARD);

        if(!s_ble_cache_ok || (s_ble_cache_count != 0))
        {
            TFT_FillRect(6, body_y, (uint16_t)(w - 12), body_h, CLR_CARD);
            GBK_DrawUtf8(8, body_y, "等待消息...", CLR_TEXT_DIM, CLR_CARD, 16);
            s_ble_cache_ok = 1;
            s_ble_cache_count = 0;
            s_ble_cache_sel = 0;
            memset(s_ble_cache_lines, 0, sizeof(s_ble_cache_lines));
        }
        return;
    }

    BleLink_MsgTimeText(s_ble_msg_sel, timebuf, sizeof(timebuf));
    ui_text(8, 48, (uint16_t)(box_y + 6), timebuf, CLR_VALUE, CLR_CARD);

    sprintf(pagebuf, "%u/%u", (unsigned int)(s_ble_msg_sel + 1), (unsigned int)count);
    ui_text(9, (uint16_t)(w - 8 - (uint16_t)strlen(pagebuf) * 8),
            (uint16_t)(box_y + 6), pagebuf, CLR_TEXT_DIM, CLR_CARD);

    /* 内容变化时才重绘卡片正文，避免每 800ms 闪烁 */
    {
        uint8_t changed = (!s_ble_cache_ok ||
                           (s_ble_cache_count != count) ||
                           (s_ble_cache_sel != s_ble_msg_sel)) ? 1 : 0;

        if(!changed)
        {
            for(i = 0; i < BLE_LINK_LINES; i++)
            {
                const char *p = (i < BleLink_MsgLineCount(s_ble_msg_sel))
                                ? BleLink_MsgLine(s_ble_msg_sel, i) : "";
                if(strcmp(p, s_ble_cache_lines[i]) != 0)
                {
                    changed = 1;
                    break;
                }
            }
        }

        if(changed)
        {
            TFT_FillRect(6, body_y, (uint16_t)(w - 12), body_h, CLR_CARD);
            for(i = 0; i < BLE_LINK_LINES; i++)
            {
                const char *p = (i < BleLink_MsgLineCount(s_ble_msg_sel))
                                ? BleLink_MsgLine(s_ble_msg_sel, i) : "";
                uint16_t y = (uint16_t)(body_y + i * line_gap);

                if(*p)
                {
                    GBK_DrawUtf8(8, y, p, CLR_TEXT, CLR_CARD, 16);
                }
                snprintf(s_ble_cache_lines[i], BLE_LINK_LINE_LEN, "%s", p);
            }
            s_ble_cache_ok = 1;
            s_ble_cache_count = count;
            s_ble_cache_sel = s_ble_msg_sel;
        }
    }
}

/* ================================================================== */
/* D30 打印页                                                          */
/* ================================================================== */
static uint16_t d30_preview_w(void)
{
    return (uint16_t)(TFT_Width() - 24);
}

static uint16_t d30_preview_h(void)
{
    return (uint16_t)((d30_preview_w() * 96u) / 400u);
}

static uint16_t d30_preview_y(void)
{
    return ui_tall() ? 54 : 45;
}

static uint16_t d30_detail_y(void)
{
    return (uint16_t)(d30_preview_y() + d30_preview_h() + 12);
}

static uint16_t d30_line_gap(void)
{
    return ui_tall() ? 38 : 17;
}

static void View_D30Preview(void)
{
    uint16_t w = d30_preview_w();
    uint16_t h = d30_preview_h();
    uint16_t x = (uint16_t)((TFT_Width() - w) / 2);
    uint16_t y = d30_preview_y();
    uint16_t sx;
    uint16_t sy;

    TFT_FillRect((uint16_t)(x - 2), (uint16_t)(y - 2),
                 (uint16_t)(w + 4), (uint16_t)(h + 4), CLR_SEP);
    TFT_FillRect(x, y, w, h, TFT_WHITE);

    /* 400x96 逻辑画布 -> 216x52 预览；按黑像素行程合并绘制 */
    for(sy = 0; sy < h; sy++)
    {
        uint16_t ly = (uint16_t)(((uint32_t)sy * 96u) / h);

        sx = 0;
        while(sx < w)
        {
            uint16_t start;

            while((sx < w) &&
                  (D30_PreviewBit((uint16_t)(((uint32_t)sx * 400u) / w), ly) == 0))
            {
                sx++;
            }
            if(sx >= w)
            {
                break;
            }
            start = sx;
            while((sx < w) &&
                  (D30_PreviewBit((uint16_t)(((uint32_t)sx * 400u) / w), ly) != 0))
            {
                sx++;
            }
            TFT_FillRect((uint16_t)(x + start), (uint16_t)(y + sy),
                         (uint16_t)(sx - start), 1, TFT_BLACK);
        }
    }
}

static void View_D30(void)
{
    uint16_t w = TFT_Width();
    uint16_t card_h = (uint16_t)(d30_detail_y() + 6u * d30_line_gap() + 6u - 40u);

    ui_invalidate();
    TFT_Fill(CLR_BG);
    ui_header("D30 PRINT", D30_StatusText());

    ui_round_fill(8, 40, (uint16_t)(w - 16), card_h, CLR_CARD);
    View_D30Preview();

    TFT_HLine(0, (uint16_t)(TFT_Height() - 24), w, CLR_SEP);
    TFT_ShowString(8, (uint16_t)(TFT_Height() - 20), "OK: print   CAN: back",
                   CLR_TEXT_DIM, CLR_BG);

    View_D30Update();
}

static void View_D30Update(void)
{
    uint8_t i;
    uint16_t y = d30_detail_y();

    for(i = 0; i < 6; i++)
    {
        ui_text(i, 16, y, D30_DetailLine(i),
                (i == 0) ? CLR_VALUE : CLR_TEXT, CLR_CARD);
        y = (uint16_t)(y + d30_line_gap());
    }
}

/* ================================================================== */
/* 对外接口                                                            */
/* ================================================================== */
void Menu_Init(void)
{
    s_view = VIEW_MENU;
    s_idx  = 0;
    s_top  = 0;
    s_nav_depth = 0;

    TFT_SetColorOrder(s_bgr);
    Menu_Draw();

    s_last_slow = g_ms_tick;
    s_last_fast = g_ms_tick;
}

void Menu_Key(uint8_t evt)
{
    uint8_t old_idx;
    uint8_t old_top;

    if(evt == 0)
    {
        return;
    }

    /* ---- 子页面 ---- */
    if(s_view != VIEW_MENU)
    {
        if(evt & KEY_CANCEL_EVT)
        {
            Menu_Back();
            return;
        }

        /* TOF 测距页：OK 切换测量起点 */
        if(s_view == VIEW_TOF)
        {
            if(evt & KEY_OK_EVT)
            {
                s_tof_body_origin = s_tof_body_origin ? 0 : 1;
                s_tof_set_loaded = 1;

                if(W25Q_IsPresent())
                {
                    (void)W25Q_EraseSector(TOF_SET_ADDR);
                    (void)W25Q_Write(TOF_SET_ADDR, &s_tof_body_origin, 1);
                }

                Buzzer_Beep(20);
                View_Tof();
            }
            return;
        }

        /* 万年历：上下换月，OK 回到本月 */
        if(s_view == VIEW_CALENDAR)
        {
            if(evt & KEY_UP_EVT)
            {
                if(s_cal_month == 1)
                {
                    if(s_cal_year > 1900)
                    {
                        s_cal_year--;
                        s_cal_month = 12;
                    }
                }
                else
                {
                    s_cal_month--;
                }
                Buzzer_Beep(15);
                View_Calendar();
            }
            else if(evt & KEY_DOWN_EVT)
            {
                if(s_cal_month == 12)
                {
                    if(s_cal_year < 2099)
                    {
                        s_cal_year++;
                        s_cal_month = 1;
                    }
                }
                else
                {
                    s_cal_month++;
                }
                Buzzer_Beep(15);
                View_Calendar();
            }
            else if(evt & KEY_OK_EVT)
            {
                sys_time_t t;

                SYS_TIME_Get(&t);
                s_cal_year = t.year;
                s_cal_month = t.month;
                Buzzer_Beep(20);
                View_Calendar();
            }
            return;
        }

        /* ---- 分组子菜单：上下选择，OK 执行 ---- */
        if((s_view == VIEW_DISPLAY) ||
           (s_view == VIEW_D30MENU) || (s_view == VIEW_INFO) ||
           (s_view == VIEW_LTEMENU))
        {
            const menu_item_t *items = 0;
            uint8_t  count = 0;
            uint8_t  old = s_sub_sel;
            uint8_t  sub_view = s_view;

            switch(s_view)
            {
                case VIEW_DISPLAY: items = s_display_items; count = (uint8_t)(sizeof(s_display_items) / sizeof(s_display_items[0])); break;
                case VIEW_D30MENU: items = s_d30_items;     count = (uint8_t)(sizeof(s_d30_items) / sizeof(s_d30_items[0]));     break;
                case VIEW_INFO:    items = s_info_items;    count = (uint8_t)(sizeof(s_info_items) / sizeof(s_info_items[0]));    break;
                case VIEW_LTEMENU: items = s_lte_items;     count = (uint8_t)(sizeof(s_lte_items) / sizeof(s_lte_items[0]));     break;
                default: break;
            }
            if((items == 0) || (count == 0))
            {
                return;
            }

            if(evt & KEY_UP_EVT)
            {
                s_sub_sel = (uint8_t)((old == 0) ? (count - 1) : (old - 1));
                Buzzer_Beep(15);
            }
            if(evt & KEY_DOWN_EVT)
            {
                s_sub_sel = (uint8_t)((old + 1) % count);
                Buzzer_Beep(15);
            }
            if(s_sub_sel != old)
            {
                draw_item(&items[old], 0, (uint16_t)(LIST_Y + old * ROW_H));
                draw_item(&items[s_sub_sel], 1, (uint16_t)(LIST_Y + s_sub_sel * ROW_H));
                ui_page_count((uint8_t)(s_sub_sel + 1), count);
                return;
            }

            if(evt & KEY_OK_EVT)
            {
                Buzzer_Beep(25);
                s_parent_sel = s_sub_sel;
                s_parent_count = count;
                if(items[s_sub_sel].action)
                {
                    items[s_sub_sel].action();
                }
                if(s_view != sub_view)
                {
                    return;
                }
                draw_item(&items[s_sub_sel], 1, (uint16_t)(LIST_Y + s_sub_sel * ROW_H));
            }
            return;
        }

        if(s_view == VIEW_KEYTEST)
        {
            if(evt & KEY_OK_EVT)
            {
                Buzzer_Beep(120);
                printf("[MENU] buzzer test\r\n");
            }
            View_KeyTestUpdate();
        }
        else if(s_view == VIEW_BATTERY)
        {
            View_BatteryUpdate();
        }
        else if((s_view == VIEW_NET) && (evt & KEY_OK_EVT))
        {
            Net_RestartDhcp();
            View_NetUpdate();
        }
        else if(s_view == VIEW_BLESCAN)
        {
            uint8_t count = BleLink_MsgCount();

            if(evt & KEY_UP_EVT)
            {
                if((count > 0) && ((uint8_t)(s_ble_msg_sel + 1) < count))
                {
                    s_ble_msg_sel++;
                    Buzzer_Beep(15);
                }
            }
            if(evt & KEY_DOWN_EVT)
            {
                if(s_ble_msg_sel > 0)
                {
                    s_ble_msg_sel--;
                    Buzzer_Beep(15);
                }
            }
            if(evt & KEY_OK_EVT)
            {
                BleLink_SendPing();
            }
            View_BleLinkUpdate();
        }
        else if(s_view == VIEW_D30)
        {
            if(evt & KEY_OK_EVT)
            {
                D30_PrintInfo(MENU_FW_VERSION);
            }
            View_D30Update();
        }
        else if(s_view == VIEW_W25Q)
        {
            if(evt & KEY_OK_EVT)
            {
                s_w25q_result = W25Q_SelfTest() ? 1 : 2;
                printf("[W25Q] selftest %s\r\n", (s_w25q_result == 1) ? "PASS" : "FAIL");
                View_W25QUpdate();
            }
        }
        return;
    }

    /* ---- 主菜单 ---- */
    old_idx = s_idx;
    old_top = s_top;

    if(evt & KEY_UP_EVT)
    {
        s_idx = (uint8_t)((s_idx == 0) ? (MENU_ITEM_NUM - 1) : (s_idx - 1));
        Buzzer_Beep(15);
    }

    if(evt & KEY_DOWN_EVT)
    {
        s_idx = (uint8_t)((s_idx + 1) % MENU_ITEM_NUM);
        Buzzer_Beep(15);
    }

    if(s_idx < s_top)
    {
        s_top = s_idx;
    }
    else if(s_idx >= (uint8_t)(s_top + s_rows_visible))
    {
        s_top = (uint8_t)(s_idx - s_rows_visible + 1);
    }

    if(evt & KEY_OK_EVT)
    {
        Buzzer_Beep(25);
        s_parent_count = 0;
        if(s_items[s_idx].action)
        {
            s_items[s_idx].action();
        }
        if(s_view != VIEW_MENU)
        {
            return;
        }
        /* 值可能变了（背光/反显/色彩），整行重画 */
        draw_row(s_idx, (uint16_t)(LIST_Y + (s_idx - s_top) * ROW_H));
        return;
    }

    /* 只重画受影响的两行（滚动时整表重画） */
    if(s_top != old_top)
    {
        Menu_DrawList();
    }
    else
    {
        draw_row(old_idx, (uint16_t)(LIST_Y + (old_idx - s_top) * ROW_H));
        draw_row(s_idx, (uint16_t)(LIST_Y + (s_idx - s_top) * ROW_H));
    }

    /* 底部页码跟着变 */
    if(s_idx != old_idx)
    {
        Menu_DrawFooter();
    }
}

void Menu_Tick(void)
{
    uint32_t now = g_ms_tick;
    static uint32_t s_clock_tick = 0;

    if((now - s_clock_tick) >= 1000u)
    {
        s_clock_tick = now;
        ui_draw_clock();
    }

    switch(s_view)
    {
        case VIEW_MENU:
            if((now - s_last_slow) >= 1000)
            {
                s_last_slow = now;
                Menu_DrawFooter();          /* 内部有缓存，没变化什么都不画 */
            }
            break;

        case VIEW_NET:
            if((now - s_last_slow) >= 500)
            {
                s_last_slow = now;
                View_NetUpdate();
            }
            break;

        case VIEW_BLESCAN:
            if((now - s_last_slow) >= 800)
            {
                s_last_slow = now;
                View_BleLinkUpdate();
            }
            break;

        case VIEW_D30:
            if((now - s_last_slow) >= 500)
            {
                s_last_slow = now;
                View_D30Update();
            }
            break;

        case VIEW_KEYTEST:
            if((now - s_last_fast) >= 50)
            {
                s_last_fast = now;
                View_KeyTestUpdate();       /* 按键状态不变就直接 return */
            }
            break;

        case VIEW_TOF:
            if((now - s_last_fast) >= 200)
            {
                s_last_fast = now;
                View_TofUpdate();
            }
            break;

        case VIEW_LTEINFO:
            if(s_lte_pending)
            {
                s_lte_pending = 0;
                s_lte_ok = LTE_AT_ReadInfo(&s_lte_info);
                View_LteInfoUpdate();
            }
            break;

        case VIEW_LTESIGNAL:
            if(s_lte_pending)
            {
                s_lte_pending = 0;
                s_lte_csq = LTE_AT_GetCsq();
                s_lte_creg = LTE_AT_GetCereg();
                s_lte_ok = ((s_lte_csq != 99) || (s_lte_creg != 0)) ? 1 : 0;
                View_LteSignalUpdate();
            }
            break;

        case VIEW_LTEPING:
            if(s_lte_pending)
            {
                s_lte_pending = 0;
                s_lte_ok = LTE_AT_Ping("106.52.59.186", 8000);
                View_LtePingUpdate();
            }
            break;

        case VIEW_LTETCP:
            if(s_lte_pending)
            {
                static const char req[] =
                    "GET /ml307n-test.txt HTTP/1.0\r\n"
                    "Host: weiming.ltd\r\n"
                    "Connection: close\r\n\r\n";

                s_lte_pending = 0;
                s_lte_open_ok = 0;
                s_lte_send_ok = 0;
                (void)LTE_AT_Command("AT+CGATT=1", 5000);
                if(LTE_AT_TcpOpen(0, "106.52.59.186", 80))
                {
                    s_lte_open_ok = 1;
                    s_lte_send_ok = LTE_AT_TcpSend(0, (const uint8_t *)req,
                                                   (uint16_t)(sizeof(req) - 1));
                    (void)LTE_AT_TcpClose(0);
                }
                View_LteTcpUpdate();
            }
            break;

        case VIEW_CALENDAR:
            if((now - s_last_slow) >= 500)
            {
                s_last_slow = now;
                View_CalendarUpdate();
            }
            break;

        case VIEW_LBSLOC:
            if(s_lbs_pending)
            {
                s_lbs_pending = 0;
                if(LTE_AT_CellLocate(&s_lbs))
                {
                    s_lbs_state = 1;
                }
                else
                {
                    s_lbs_state = 2;
                }
                View_LbsLocUpdate();
            }
            break;

        case VIEW_TIMESYNC:
            if(s_time_pending)
            {
                s_time_pending = 0;
                s_time_ok = LTE_AT_SyncTime();
                View_TimeSyncUpdate();
            }
            break;

        case VIEW_BATTERY:
            if((now - s_last_slow) >= 500)
            {
                s_last_slow = now;
                View_BatteryUpdate();
            }
            break;

        default:
            break;
    }
}
