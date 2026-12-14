/********************************** (C) COPYRIGHT *******************************
 * File Name          : usb_desc.h
 * Author             : WCH / 移植整理
 * Version            : V1.0.0
 * Date               : 2026/11/27
 * Description        : USB 描述符相关定义（CDC-ACM 虚拟串口）
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#ifndef USER_USB_DESC_H_
#define USER_USB_DESC_H_

#include "debug.h"

/******************************************************************************/
/* 设备信息：如需改成自己的 VID/PID 在这里改                                    */
/* 0x1A86:0xFE0C 是 WCH 例程默认值，Windows 10/11 会自动识别为“USB 串行设备”    */
/******************************************************************************/
#define DEF_USB_VID                  0x1A86
#define DEF_USB_PID                  0xFE0C
#define DEF_FILE_VERSION             0x01

/* 端点包长 */
#define DEF_USBD_UEP0_SIZE           64     /* EP0 包长 */
#define DEF_USBD_FS_PACK_SIZE        64     /* FS 批量端点包长 */
#define DEF_USBD_LS_PACK_SIZE        64

#define DEF_USBD_ENDP1_SIZE          DEF_USBD_FS_PACK_SIZE
#define DEF_USBD_ENDP2_SIZE          DEF_USBD_FS_PACK_SIZE
#define DEF_USBD_ENDP3_SIZE          DEF_USBD_FS_PACK_SIZE
#define DEF_USBD_ENDP4_SIZE          DEF_USBD_FS_PACK_SIZE
#define DEF_USBD_ENDP5_SIZE          DEF_USBD_FS_PACK_SIZE
#define DEF_USBD_ENDP6_SIZE          DEF_USBD_FS_PACK_SIZE
#define DEF_USBD_ENDP7_SIZE          DEF_USBD_FS_PACK_SIZE

/* 字符串描述符索引 DEF_STRING_DESC_xxx 已在 ch32v20x_usb.h 中定义 */

/* 描述符长度（由描述符首字节自动算出） */
#define DEF_USBD_DEVICE_DESC_LEN     ((uint8_t)MyDevDescr[0])
#define DEF_USBD_CONFIG_DESC_LEN     ((uint16_t)MyCfgDescr[2] + (uint16_t)(MyCfgDescr[3] << 8))
#define DEF_USBD_REPORT_DESC_LEN     0
#define DEF_USBD_LANG_DESC_LEN       ((uint16_t)MyLangDescr[0])
#define DEF_USBD_MANU_DESC_LEN       ((uint16_t)MyManuInfo[0])
#define DEF_USBD_PROD_DESC_LEN       ((uint16_t)MyProdInfo[0])
#define DEF_USBD_SN_DESC_LEN         ((uint16_t)MySerNumInfo[0])

/******************************************************************************/
/* 外部变量                                                                    */
/******************************************************************************/
extern const uint8_t MyDevDescr[];
extern const uint8_t MyCfgDescr[];
extern const uint8_t MyLangDescr[];
extern const uint8_t MyManuInfo[];
extern const uint8_t MyProdInfo[];
extern const uint8_t MySerNumInfo[];

#endif /* USER_USB_DESC_H_ */
