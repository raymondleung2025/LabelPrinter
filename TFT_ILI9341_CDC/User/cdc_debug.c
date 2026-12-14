/********************************** (C) COPYRIGHT *******************************
* File Name          : cdc_debug.c
* Author             : 移植整理
* Version            : V1.0.0
* Date               : 2026/11/27
* Description        : 把 USB CDC 当成调试串口使用
*
*   ┌───────────────┐    EP3 IN (64B)    ┌────────────────┐
*   │   MCU         │ -----------------> │  PC 串口助手   │   printf() / CDC_Write()
*   │  CH32V208     │ <----------------- │  (COMx)        │   CDC_Read() / CDC_GetChar()
*   └───────────────┘    EP2 OUT (64B)   └────────────────┘
*
* 发送策略：
*   - 每次最多发 64 字节，串行等待端点空闲（EP 忙标志由 USB 中断清除）；
*   - 未枚举（USBFS_DevEnumStatus == 0）时直接丢弃，绝不阻塞主循环；
*   - 单个包最多等 CDC_TX_TIMEOUT_MS 毫秒（主机没打开串口时会等不到 ACK，
*     靠超时放弃，避免死等）。
*
* 接收策略：
*   - USB 中断里把 EP2 OUT 收到的数据压进 256 字节环形缓冲；
*   - 主循环用 CDC_Read()/CDC_GetChar() 非阻塞取出。
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#include "cdc_debug.h"
#include "debug.h"
#include "ch32v20x_usbfs_device.h"

#include <stdarg.h>
#include <stdio.h>

/*******************************************************************************/
/* 配置                                                                        */
/*******************************************************************************/
#define CDC_RX_RING_SIZE        256     /* 接收环形缓冲大小（必须是 2 的幂更方便，这里用取模） */
#define CDC_TX_TIMEOUT_MS       20      /* 单个分包最长等待时间，防止主循环被卡死 */
#define CDC_PRINTF_BUF_SIZE     128     /* CDC_Printf 的临时缓冲 */

/*******************************************************************************/
/* 内部变量                                                                    */
/*******************************************************************************/
static volatile uint8_t  s_rx_ring[CDC_RX_RING_SIZE];
static volatile uint16_t s_rx_head = 0;     /* 只由 USB 中断写 */
static volatile uint16_t s_rx_tail = 0;     /* 只由主循环写 */

/*********************************************************************
 * @fn      USBFS_DataOut_Callback
 *
 * @brief   USB 中断回调：收到主机下发的 CDC 数据（覆盖驱动里的 weak 函数）
 *
 * @param   pbuf - 端点缓冲
 *          len  - 本次收到的字节数
 *
 * @return  none
 */
void USBFS_DataOut_Callback(uint8_t *pbuf, uint16_t len)
{
    for(uint16_t i = 0; i < len; i++)
    {
        uint16_t next = (uint16_t)((s_rx_head + 1) % CDC_RX_RING_SIZE);

        if(next == s_rx_tail)
        {
            break;      /* 缓冲满了，丢弃后面的数据 */
        }
        s_rx_ring[s_rx_head] = pbuf[i];
        s_rx_head = next;
    }
}

/*********************************************************************
 * @fn      CDC_Debug_Init
 *
 * @brief   USBFS 时钟 + 设备初始化
 *
 * @return  none
 */
void CDC_Debug_Init(void)
{
    USBFS_RCC_Init();           /* USB 时钟 48MHz + USBFS AHB 时钟 */
    USBFS_Device_Init(ENABLE);  /* 上拉 D+，等待主机枚举 */
}

/*********************************************************************
 * @fn      CDC_IsReady
 *
 * @brief   是否已完成枚举（收到 SetConfiguration）
 *
 * @return  1 就绪，0 未就绪
 */
uint8_t CDC_IsReady(void)
{
    return (USBFS_DevEnumStatus != 0) ? 1 : 0;
}

/*********************************************************************
 * @fn      CDC_HostOpened
 *
 * @brief   主机是否把串口“打开”了（DTR=1）
 *
 * @return  1 已打开，0 未打开
 */
uint8_t CDC_HostOpened(void)
{
    return (USBFS_CtrlLineState & 0x01) ? 1 : 0;
}

/*********************************************************************
 * @fn      cdc_wait_tx_idle
 *
 * @brief   等待 EP3 空闲（上一次 IN 传输完成）
 *
 * @return  1 空闲，0 超时
 */
static uint8_t cdc_wait_tx_idle(void)
{
    for(uint16_t i = 0; i < CDC_TX_TIMEOUT_MS; i++)
    {
        if(USBFS_Endp_Busy[CDC_DATA_IN_EP] == 0)
        {
            return 1;
        }
        Delay_Us(1000);
    }

    return (USBFS_Endp_Busy[CDC_DATA_IN_EP] == 0) ? 1 : 0;
}

/*********************************************************************
 * @fn      CDC_Write
 *
 * @brief   通过 USB CDC 发送数据（自动分包，阻塞但带超时）
 *
 * @param   buf - 数据
 *          len - 长度
 *
 * @return  实际发送的字节数（未枚举或超时可能小于 len）
 */
/* 镜像钩子（不依赖 USB 是否枚举，BLE 也能收到日志） */
static void (*s_mirror)(const uint8_t *buf, uint16_t len) = 0;

void CDC_SetMirror(void (*fn)(const uint8_t *buf, uint16_t len))
{
    s_mirror = fn;
}

uint16_t CDC_Write(const uint8_t *buf, uint16_t len)
{
    uint16_t sent = 0;

    if((buf != NULL) && (len != 0) && (s_mirror != 0))
    {
        s_mirror(buf, len);                 /* 镜像给 BLE（同为 UTF-8），USB 没插也发 */
    }

    if((buf == NULL) || (len == 0) || (USBFS_DevEnumStatus == 0))
    {
        return 0;
    }

    while(sent < len)
    {
        uint16_t chunk = (uint16_t)(len - sent);

        if(chunk > CDC_MAX_PACKET_SIZE)
        {
            chunk = CDC_MAX_PACKET_SIZE;
        }

        if(!cdc_wait_tx_idle())
        {
            break;      /* 主机暂时不收，放弃剩余数据 */
        }

        if(USBFS_Endp_DataUp(CDC_DATA_IN_EP, (uint8_t *)(buf + sent), chunk, DEF_UEP_CPY_LOAD) != 0)
        {
            break;      /* 端点忙 */
        }

        sent += chunk;
    }

    return sent;
}

/*********************************************************************
 * @fn      CDC_Printf
 *
 * @brief   格式化输出（等价于 printf 到 USB CDC）
 *
 * @param   fmt - 格式串
 *
 * @return  格式化后的字符数
 */
int CDC_Printf(const char *fmt, ...)
{
    char     buf[CDC_PRINTF_BUF_SIZE];
    int      n;
    va_list  ap;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if(n > 0)
    {
        uint16_t len = (uint16_t)((n >= (int)sizeof(buf)) ? (int)sizeof(buf) - 1 : n);
        (void)CDC_Write((const uint8_t *)buf, len);
    }

    return n;
}

/*********************************************************************
 * @fn      CDC_Read
 *
 * @brief   非阻塞读取
 *
 * @param   buf - 接收缓冲
 *          len - 缓冲长度
 *
 * @return  实际读到的字节数
 */
uint16_t CDC_Read(uint8_t *buf, uint16_t len)
{
    uint16_t n = 0;

    if((buf == NULL) || (len == 0))
    {
        return 0;
    }

    while((n < len) && (s_rx_tail != s_rx_head))
    {
        buf[n++] = s_rx_ring[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1) % CDC_RX_RING_SIZE);
    }

    return n;
}

/*********************************************************************
 * @fn      CDC_GetChar
 *
 * @brief   非阻塞读取一个字节
 *
 * @return  0~255，无数据返回 -1
 */
int CDC_GetChar(void)
{
    uint8_t c;

    if(CDC_Read(&c, 1) == 1)
    {
        return (int)c;
    }

    return -1;
}

/*********************************************************************
 * @fn      CDC_RxCount
 *
 * @brief   接收缓冲内未读字节数
 *
 * @return  字节数
 */
uint16_t CDC_RxCount(void)
{
    uint16_t head = s_rx_head;
    uint16_t tail = s_rx_tail;

    return (uint16_t)((head + CDC_RX_RING_SIZE - tail) % CDC_RX_RING_SIZE);
}

/*********************************************************************
 * @fn      CDC_RxFlush
 *
 * @brief   清空接收缓冲
 *
 * @return  none
 */
void CDC_RxFlush(void)
{
    s_rx_tail = s_rx_head;
}
