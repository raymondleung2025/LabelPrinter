/********************************** (C) COPYRIGHT *******************************
* File Name          : ch32v20x_usbfs_device.h
* Author             : WCH / 移植整理
* Version            : V1.0.0
* Date               : 2026/11/27
* Description        : CH32V208 USBFS 设备驱动（CDC-ACM 虚拟串口）
*                      基于 WCH 官方 EVT USBD 例程改写：
*                        1. 去掉与 USART2 的桥接，只保留 USB CDC 收发
*                        2. 增加 CDC 数据回调 USBFS_DataOut_Callback()
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#ifndef __CH32V20X_USBFS_DEVICE_H_
#define __CH32V20X_USBFS_DEVICE_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "debug.h"
#include "string.h"
#include "usb_desc.h"
#include "ch32v20x_usb.h"

/******************************************************************************/
/* 端点分配（CDC-ACM）                                                         */
/*   EP0     : 控制端点（枚举 / CDC 类请求）                                    */
/*   EP1 IN  : 中断通知端点，64 字节（串口状态通知，可发可不发）                 */
/*   EP2 OUT : 批量数据 OUT，64 字节（PC -> MCU，非阻塞环形缓冲）                */
/*   EP3 IN  : 批量数据 IN ，64 字节（MCU -> PC，printf 走这里）                 */
/******************************************************************************/
#define DEF_UEP_IN                    0x80
#define DEF_UEP_OUT                   0x00
#define DEF_UEP0                      0x00
#define DEF_UEP1                      0x01
#define DEF_UEP2                      0x02
#define DEF_UEP3                      0x03
#define DEF_UEP4                      0x04
#define DEF_UEP5                      0x05
#define DEF_UEP6                      0x06
#define DEF_UEP7                      0x07
#define DEF_UEP_NUM                   8

#define CDC_CTRL_IN_EP                DEF_UEP1
#define CDC_DATA_OUT_EP               DEF_UEP2
#define CDC_DATA_IN_EP                DEF_UEP3

#define CDC_MAX_PACKET_SIZE           DEF_USBD_FS_PACK_SIZE   /* 64 */

/******************************************************************************/
/* 端点寄存器地址                                                              */
/******************************************************************************/
#define USBFSD_UEP_MOD_BASE           0x5000000C
#define USBFSD_UEP_DMA_BASE           0x50000010
#define USBFSD_UEP_LEN_BASE           0x50000030
#define USBFSD_UEP_CTL_BASE           0x50000032
#define USBFSD_UEP_RX_EN              0x08
#define USBFSD_UEP_TX_EN              0x04
#define USBFSD_UEP_BUF_MOD            0x01
#define DEF_UEP_DMA_LOAD              0      /* DMA 直接指向用户缓冲（要求地址不变、4 字节对齐） */
#define DEF_UEP_CPY_LOAD              1      /* memcpy 到端点缓冲（安全，推荐） */

#define USBFSD_UEP_MOD(n)             (*((volatile uint8_t *)(USBFSD_UEP_MOD_BASE + (n))))
#define USBFSD_UEP_CTRL(n)            (*((volatile uint8_t *)(USBFSD_UEP_CTL_BASE + (n) * 0x04)))
#define USBFSD_UEP_DMA(n)             (*((volatile uint32_t *)(USBFSD_UEP_DMA_BASE + (n) * 0x04)))
#define USBFSD_UEP_BUF(n)             ((uint8_t *)(*((volatile uint32_t *)(USBFSD_UEP_DMA_BASE + (n) * 0x04))) + 0x20000000)
#define USBFSD_UEP_TLEN(n)            (*((volatile uint16_t *)(USBFSD_UEP_LEN_BASE + (n) * 0x04)))

#define pUSBFS_SetupReqPak            ((PUSB_SETUP_REQ)USBFS_EP0_Buf)

/*******************************************************************************/
/* 全局变量                                                                    */
/*******************************************************************************/
extern const uint8_t *pUSBFS_Descr;

/* Setup 请求 */
extern volatile uint8_t  USBFS_SetupReqCode;
extern volatile uint8_t  USBFS_SetupReqType;
extern volatile uint16_t USBFS_SetupReqValue;
extern volatile uint16_t USBFS_SetupReqIndex;
extern volatile uint16_t USBFS_SetupReqLen;

/* 设备状态 */
extern volatile uint8_t  USBFS_DevConfig;
extern volatile uint8_t  USBFS_DevAddr;
extern volatile uint8_t  USBFS_DevSleepStatus;
extern volatile uint8_t  USBFS_DevEnumStatus;   /* 1 = 已被主机 SetConfiguration，可以收发数据 */

/* CDC 串口参数（波特率/停止位/校验/数据位，7 字节，与主机 GET/SET_LINE_CODING 同步） */
extern volatile uint8_t  USBFS_LineCoding[7];

/* CDC 控制线状态（SET_CONTROL_LINE_STATE 的 wValue，bit0 = DTR，bit1 = RTS） */
extern volatile uint8_t  USBFS_CtrlLineState;

/* 端点缓冲 */
extern __attribute__ ((aligned(4))) uint8_t USBFS_EP0_Buf[];
extern __attribute__ ((aligned(4))) uint8_t USBFS_EP1_Buf[];
extern __attribute__ ((aligned(4))) uint8_t USBFS_EP2_Buf[];
extern __attribute__ ((aligned(4))) uint8_t USBFS_EP3_Buf[];
extern volatile uint8_t  USBFS_Endp_Busy[];

/******************************************************************************/
/* 函数声明                                                                    */
/******************************************************************************/
extern void USBFS_Device_Init(FunctionalState sta);
extern void USBFS_Device_Endp_Init(void);
extern void USBFS_RCC_Init(void);
extern uint8_t USBFS_Endp_DataUp(uint8_t endp, uint8_t *pbuf, uint16_t len, uint8_t mod);

/* 弱函数：收到 PC 下发的串口数据时被中断调用（由 cdc_debug.c 实现） */
extern void USBFS_DataOut_Callback(uint8_t *pbuf, uint16_t len);

#ifdef __cplusplus
}
#endif

#endif /* __CH32V20X_USBFS_DEVICE_H_ */
