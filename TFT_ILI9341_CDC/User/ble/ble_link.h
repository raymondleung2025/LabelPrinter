/********************************** (C) COPYRIGHT *******************************
* File Name          : ble_link.h
* Description        : 手机 <-> 板子 数据互通（BLE 从机 + 简单串口式收发）
*
* 服务/特征（WCH Simple Profile，16bit UUID）：
*   服务  0xFFE0
*   0xFFE1  手机 -> 板子（Write / Write No Response，最长 20 字节）
*   0xFFE4  板子 -> 手机（Notify，最长 20 字节，手机需先写 CCCD=0x0001）
*
* 板子行为：
*   收到一行（以 \n 结尾）就回一条 "ACK:<内容>"，同时把内容显示在 LCD 的 BLE Link 页。
*******************************************************************************/
#ifndef __BLE_LINK_H
#define __BLE_LINK_H

#include "ch32v20x.h"

#define BLE_LINK_LINES      6       /* 单条消息最多显示 6 行 */
#define BLE_LINK_LINE_LEN   43      /* 每行 42 字节 + 结束符，可放 14 个 UTF-8 中文 */
#define BLE_LINK_MSGS       6       /* 保留最近 6 条完整消息 */

void        BleLink_Init(void);
void        BleLink_Poll(void);          /* 主循环调用：把待发的 ACK 发出去 */

/* 由 GATT 写回调调用（BLE/APP/peripheral.c） */
void        BleLink_OnRx(const uint8_t *data, uint16_t len);

/* 发送（≤ 20 字节，未连接时自动丢弃） */
void        BleLink_Send(const char *text);
void        BleLink_OnCdcLog(const uint8_t *data, uint16_t len);  /* printf 镜像 */
void        BleLink_OnLocalLine(const char *text);                /* 串口输入的一行 */
void        BleLink_SendPing(void);         /* 发一条 "PING" 给手机 */

uint8_t     BleLink_ConnState(void);        /* 1 = 已连接 */
uint32_t    BleLink_RxBytes(void);
uint32_t    BleLink_TxBytes(void);

uint8_t     BleLink_MsgCount(void);         /* 已缓存的消息条数 */
uint8_t     BleLink_MsgLineCount(uint8_t msg); /* msg=0 表示最新一条 */
const char *BleLink_MsgLine(uint8_t msg, uint8_t line);
void        BleLink_MsgTimeText(uint8_t msg, char *buf, uint8_t len);

#endif /* __BLE_LINK_H */
