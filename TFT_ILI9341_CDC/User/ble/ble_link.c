/********************************** (C) COPYRIGHT *******************************
* File Name          : ble_link.c
* Description        : 手机 <-> 板子 数据互通实现
*                      - 收：手机写 0xFFE1，按行缓存并显示在 LCD
*                      - 发：0xFFE4 notify 回 "ACK:<字节数>"，验证双向
*******************************************************************************/
#include "ble_link.h"
#include "peripheral.h"
#include "debug.h"
#include "cdc_debug.h"
#include "utf8_util.h"
#include "sys_time.h"

extern volatile uint32_t g_ms_tick;   /* 1ms 节拍（TIM3 中断累加） */

#include <stdio.h>
#include <string.h>

#define RX_LINE_MAX     256         /* 一条消息最多缓存多少字节（50 个中文约 150 字节） */
#define TX_CHUNK        20          /* 单次 notify 上限（MTU 23 - 3） */

typedef struct
{
    char    lines[BLE_LINK_LINES][BLE_LINK_LINE_LEN];
    uint8_t line_count;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
} ble_msg_t;

/* 最近几条完整消息（idx 0 = 最新） */
static ble_msg_t s_msgs[BLE_LINK_MSGS];
static uint8_t   s_msg_count = 0;

static char     s_cur[RX_LINE_MAX];
static uint16_t s_cur_len = 0;

static volatile uint32_t s_rx_bytes = 0;
static volatile uint32_t s_tx_bytes = 0;

/* ---- USB CDC 日志镜像：环形缓冲 + 分块 notify ---- */
#define LOG_RING        768
#define LOG_CHUNK       19          /* 19 = 18 字节文本 + 1 字节类型标记 */
#define LOG_TAG         0x01        /* 0x01 开头表示"这是板子的日志" */

static uint8_t  s_log_ring[LOG_RING];
static uint16_t s_log_head = 0;
static uint16_t s_log_tail = 0;
static uint32_t s_log_ms   = 0;
static uint32_t s_log_drop = 0;

/* 待发送的 ACK（在 GATT 写回调里只登记，主循环里再 notify，避免丢包） */
static volatile uint8_t  s_pend_ack = 0;
static char              s_ack_buf[TX_CHUNK + 1];

static uint8_t utf8_char_len(uint8_t b)
{
    if(b < 0x80)          return 1;
    if((b & 0xE0) == 0xC0) return 2;
    if((b & 0xF0) == 0xE0) return 3;
    if((b & 0xF8) == 0xF0) return 4;
    return 1;
}

/* 把一整句 UTF-8 文本存成一条消息，按字符边界拆成最多 6 行 */
static void store_message(const char *text)
{
    uint8_t  i;
    uint8_t  nlines = 0;
    uint16_t pos = 0;
    uint16_t len = (uint16_t)strlen(text);
    sys_time_t t;

    if(s_msg_count < BLE_LINK_MSGS)
    {
        s_msg_count++;
    }
    for(i = (uint8_t)(s_msg_count - 1); i > 0; i--)
    {
        s_msgs[i] = s_msgs[i - 1];
    }

    memset(&s_msgs[0], 0, sizeof(s_msgs[0]));

    while((pos < len) && (nlines < BLE_LINK_LINES))
    {
        uint8_t l = 0;

        while(pos < len)
        {
            uint8_t cl = utf8_char_len((uint8_t)text[pos]);

            if((uint16_t)(pos + cl) > len)
            {
                cl = 1;
            }
            if((uint16_t)(l + cl) > (BLE_LINK_LINE_LEN - 1))
            {
                break;
            }

            memcpy(&s_msgs[0].lines[nlines][l], &text[pos], cl);
            l = (uint8_t)(l + cl);
            pos = (uint16_t)(pos + cl);
        }
        s_msgs[0].lines[nlines][l] = '\0';
        nlines++;
    }

    s_msgs[0].line_count = nlines;

    SYS_TIME_Get(&t);
    s_msgs[0].hour = t.hour;
    s_msgs[0].minute = t.minute;
    s_msgs[0].second = t.second;
}

/* ------------------------------------------------------------------ */
void BleLink_Init(void)
{
    CDC_SetMirror(BleLink_OnCdcLog);        /* printf -> USB CDC 的同时转给 BLE */
    memset(s_msgs, 0, sizeof(s_msgs));
    memset(s_cur, 0, sizeof(s_cur));
    s_msg_count = 0;
    s_cur_len = 0;
    s_rx_bytes = 0;
    s_tx_bytes = 0;
}

void BleLink_Send(const char *text)
{
    uint8_t  buf[TX_CHUNK];
    uint16_t len;

    if(!Peripheral_IsConnected() || (text == NULL))
    {
        return;
    }

    len = (uint16_t)strlen(text);
    if(len > TX_CHUNK)
    {
        len = TX_CHUNK;
    }

    memcpy(buf, text, len);
    Peripheral_Send(buf, len);
    s_tx_bytes += len;
}

void BleLink_SendPing(void)
{
    BleLink_Send("PING");
    printf("[BLE ] TX PING\r\n");
}

/* 手机写入的数据（可能是任意分片，按 \n 或 \r 断行） */
void BleLink_OnRx(const uint8_t *data, uint16_t len)
{
    uint16_t i;
    char     ack[TX_CHUNK + 1];

    s_rx_bytes += len;

    for(i = 0; i < len; i++)
    {
        uint8_t c = data[i];

        if((c == '\n') || (c == '\r'))
        {
            if(s_cur_len)
            {
                s_cur[s_cur_len] = '\0';
                store_message(s_cur);

                printf("[BLE ] RX \"%s\"\r\n", s_cur);

                /* ACK 只回字节数，避免 20 字节通知把长内容截断 */
                snprintf(ack, sizeof(ack), "ACK:%u", (unsigned int)s_cur_len);
                memcpy(s_ack_buf, ack, sizeof(s_ack_buf));
                s_ack_buf[TX_CHUNK] = '\0';
                s_pend_ack = 1;

                s_cur_len = 0;
                s_cur[0]  = '\0';
            }
            continue;
        }

        if(s_cur_len < (RX_LINE_MAX - 1))
        {
            s_cur[s_cur_len++] = (char)c;
        }
    }
}

/*********************************************************************
 * @fn      BleLink_OnCdcLog
 *
 * @brief   CDC(printf) 输出镜像入口：只入环形缓冲，主循环里再发
 *
 * @return  none
 */
void BleLink_OnCdcLog(const uint8_t *data, uint16_t len)
{
    uint16_t i;

    if((data == 0) || (len == 0))
    {
        return;
    }

    for(i = 0; i < len; i++)
    {
        uint16_t next = (uint16_t)((s_log_head + 1) % LOG_RING);

        if(next == s_log_tail)
        {
            s_log_drop++;                   /* 满了丢新数据，但记录丢了多少 */
            continue;
        }
        s_log_ring[s_log_head] = data[i];
        s_log_head = next;
    }
}

/* 把日志缓冲里的一块发出去（带 0x01 标记，App 据此区分日志和数据） */
static void log_flush(void)
{
    uint8_t  buf[LOG_CHUNK];
    uint8_t  n = 0;
    uint16_t t;

    if(s_log_head == s_log_tail)
    {
        return;
    }

    /* 先窥视 LOG_CHUNK-1 个字节，再按 UTF-8 字符边界决定消费多少，
     * 这样不会把一个汉字劈到两条通知里（手机端就不会出现乱码） */
    t = s_log_tail;
    while((n < (LOG_CHUNK - 1)) && (t != s_log_head))
    {
        buf[1 + n] = s_log_ring[t];
        t = (uint16_t)((t + 1) % LOG_RING);
        n++;
    }

    n = (uint8_t)Utf8_TrimTail(&buf[1], n);
    if(n == 0)
    {
        n = 1;                              /* 极端情况至少前进 1 字节，避免卡住 */
    }

    buf[0] = LOG_TAG;
    s_log_tail = (uint16_t)((s_log_tail + n) % LOG_RING);

    Peripheral_Send(buf, (uint16_t)(1 + n));
    s_tx_bytes += (uint16_t)(1 + n);
}

void BleLink_Poll(void)
{
    if(s_pend_ack)
    {
        s_pend_ack = 0;
        BleLink_Send(s_ack_buf);
        return;
    }

    /* 日志转发：20ms 一块，避免把 BLE 发送信用打满 */
    if(Peripheral_IsConnected() && ((g_ms_tick - s_log_ms) >= 20))
    {
        s_log_ms = g_ms_tick;
        log_flush();
    }
}

/*********************************************************************
 * @fn      BleLink_OnLocalLine
 *
 * @brief   串口(SSCOM)输入的一行：显示到 LCD，并作为数据发给手机
 *          （printf 回显由调用方做，那份回显也会被镜像到手机日志面板）
 *
 * @param   text - 一行文本
 *
 * @return  none
 */
void BleLink_OnLocalLine(const char *text)
{
    if((text == 0) || (*text == 0))
    {
        return;
    }

    store_message(text);
    BleLink_Send(text);
}

uint8_t BleLink_ConnState(void)
{
    return Peripheral_IsConnected() ? 1 : 0;
}

uint32_t BleLink_RxBytes(void)
{
    return s_rx_bytes;
}

uint32_t BleLink_TxBytes(void)
{
    return s_tx_bytes;
}

uint8_t BleLink_MsgCount(void)
{
    return s_msg_count;
}

uint8_t BleLink_MsgLineCount(uint8_t msg)
{
    if(msg >= s_msg_count)
    {
        return 0;
    }
    return s_msgs[msg].line_count;
}

const char *BleLink_MsgLine(uint8_t msg, uint8_t line)
{
    if((msg >= s_msg_count) || (line >= BLE_LINK_LINES))
    {
        return "";
    }
    return s_msgs[msg].lines[line];
}

void BleLink_MsgTimeText(uint8_t msg, char *buf, uint8_t len)
{
    if((buf == 0) || (len == 0))
    {
        return;
    }
    if(msg >= s_msg_count)
    {
        buf[0] = '\0';
        return;
    }
    snprintf(buf, len, "%02u:%02u:%02u",
             (unsigned int)s_msgs[msg].hour,
             (unsigned int)s_msgs[msg].minute,
             (unsigned int)s_msgs[msg].second);
}
