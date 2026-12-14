/********************************** (C) COPYRIGHT *******************************
* File Name          : cdc_debug.h
* Author             : 移植整理
* Version            : V1.0.0
* Date               : 2026/11/27
* Description        : 把 USB CDC 当成调试串口使用
*                      - printf() 自动从 USB CDC（EP3 IN）输出
*                      - CDC_Read()/CDC_GetChar() 接收 PC 下发的数据
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#ifndef __CDC_DEBUG_H
#define __CDC_DEBUG_H

#ifdef __cplusplus
extern "C" {
#endif

#include "ch32v20x.h"

/**
 * @brief  初始化 USBFS 设备（CDC-ACM），主机枚举后即可当串口使用
 */
void CDC_Debug_Init(void);

/**
 * @brief  是否已完成枚举（可以收发数据）
 */
uint8_t CDC_IsReady(void);

/**
 * @brief  主机是否“打开”了串口（DTR 置位），仅作参考，发送不依赖它
 */
uint8_t CDC_HostOpened(void);

/**
 * @brief  向 USB CDC 发送数据（阻塞发送，带超时；未枚举时直接丢弃）
 * @param  buf 数据指针
 * @param  len 长度
 * @return 实际发送出去的字节数
 */
uint16_t CDC_Write(const uint8_t *buf, uint16_t len);

/* 镜像钩子：CDC 输出的内容同时转给别的通道（本工程用来转发到 BLE） */
void     CDC_SetMirror(void (*fn)(const uint8_t *buf, uint16_t len));


/**
 * @brief  格式化输出（内部 128 字节缓冲，单行别超过 120 字符）
 * @return 格式化后的字符数
 */
int CDC_Printf(const char *fmt, ...);

/**
 * @brief  非阻塞读取
 * @param  buf 接收缓冲
 * @param  len 缓冲长度
 * @return 实际读到的字节数
 */
uint16_t CDC_Read(uint8_t *buf, uint16_t len);

/**
 * @brief  非阻塞读取一个字节
 * @return 0~255，无数据返回 -1
 */
int CDC_GetChar(void);

/**
 * @brief  接收缓冲里还有多少字节没读
 */
uint16_t CDC_RxCount(void);

/**
 * @brief  清空接收缓冲
 */
void CDC_RxFlush(void);

#ifdef __cplusplus
}
#endif

#endif /* __CDC_DEBUG_H */
