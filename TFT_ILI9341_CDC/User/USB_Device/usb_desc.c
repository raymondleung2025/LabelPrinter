/********************************** (C) COPYRIGHT *******************************
 * File Name          : usb_desc.c
 * Author             : WCH / 移植整理
 * Version            : V1.0.0
 * Date               : 2026/11/27
 * Description        : USB 设备 / 配置 / 字符串描述符（CDC-ACM 虚拟串口）
 *
 * 端点分配：EP1 IN 中断(64B)、EP2 OUT 批量(64B)、EP3 IN 批量(64B)
 * 配置描述符总长 0x43 = 67 字节
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#include "usb_desc.h"

/* ---------------- 设备描述符 ---------------- */
const uint8_t MyDevDescr[] =
{
    0x12,                                              /* bLength          */
    0x01,                                              /* bDescriptorType  */
    0x10, 0x01,                                        /* bcdUSB 1.10（与 WCH 例程一致） */
    0x02,                                              /* bDeviceClass : CDC */
    0x00,                                              /* bDeviceSubClass  */
    0x00,                                              /* bDeviceProtocol  */
    DEF_USBD_UEP0_SIZE,                                /* bMaxPacketSize0  */
    (uint8_t)DEF_USB_VID, (uint8_t)(DEF_USB_VID >> 8), /* idVendor         */
    (uint8_t)DEF_USB_PID, (uint8_t)(DEF_USB_PID >> 8), /* idProduct        */
    DEF_FILE_VERSION, 0x00,                            /* bcdDevice        */
    0x01,                                              /* iManufacturer    */
    0x02,                                              /* iProduct         */
    0x03,                                              /* iSerialNumber    */
    0x01,                                              /* bNumConfigurations */
};

/* ---------------- 配置描述符（含 2 个接口） ---------------- */
const uint8_t MyCfgDescr[] =
{
    /* 配置描述符 */
    0x09, 0x02, 0x43, 0x00, 0x02, 0x01, 0x00, 0x80, 0x32,

    /* 接口 0：CDC 通信接口 */
    0x09, 0x04, 0x00, 0x00, 0x01, 0x02, 0x02, 0x01, 0x00,

    /* CDC 功能描述符：Header / Call Management / ACM / Union */
    0x05, 0x24, 0x00, 0x10, 0x01,
    0x05, 0x24, 0x01, 0x00, 0x01,
    0x04, 0x24, 0x02, 0x02,
    0x05, 0x24, 0x06, 0x00, 0x01,

    /* 中断通知端点 EP1 IN */
    0x07, 0x05, 0x81, 0x03, (uint8_t)DEF_USBD_ENDP1_SIZE, (uint8_t)(DEF_USBD_ENDP1_SIZE >> 8), 0x01,

    /* 接口 1：CDC 数据接口 */
    0x09, 0x04, 0x01, 0x00, 0x02, 0x0A, 0x00, 0x00, 0x00,

    /* 批量端点 EP2 OUT（PC -> MCU） */
    0x07, 0x05, 0x02, 0x02, (uint8_t)DEF_USBD_ENDP2_SIZE, (uint8_t)(DEF_USBD_ENDP2_SIZE >> 8), 0x00,

    /* 批量端点 EP3 IN（MCU -> PC） */
    0x07, 0x05, 0x83, 0x02, (uint8_t)DEF_USBD_ENDP3_SIZE, (uint8_t)(DEF_USBD_ENDP3_SIZE >> 8), 0x00,
};

/* ---------------- 语言 ID（英文 0x0409） ---------------- */
const uint8_t MyLangDescr[] =
{
    0x04, 0x03, 0x09, 0x04
};

/* ---------------- 厂商字符串 "wch.cn" ---------------- */
const uint8_t MyManuInfo[] =
{
    0x0E, 0x03, 'w', 0, 'c', 0, 'h', 0, '.', 0, 'c', 0, 'n', 0
};

/* ---------------- 产品字符串 "CH32V208 CDC" (12 字符 -> 2+24=0x1A) ---------------- */
const uint8_t MyProdInfo[] =
{
    0x1A, 0x03,
    'C', 0, 'H', 0, '3', 0, '2', 0, 'V', 0, '2', 0, '0', 0, '8', 0,
    ' ', 0, 'C', 0, 'D', 0, 'C', 0
};

/* ---------------- 序列号字符串 "CH32V208CDC" (11 字符 -> 2+22=0x18) ---------------- */
const uint8_t MySerNumInfo[] =
{
    0x18, 0x03,
    'C', 0, 'H', 0, '3', 0, '2', 0, 'V', 0, '2', 0, '0', 0, '8', 0,
    'C', 0, 'D', 0, 'C', 0
};

/* ---------------- 编译期自检：字符串长度必须与 bLength 一致 ----------------
 * 改字符串时如果忘了改首字节，这里会直接编译报错，避免主机枚举读到越界数据 */
_Static_assert(sizeof(MyDevDescr)   == 0x12, "MyDevDescr length mismatch");
_Static_assert(sizeof(MyCfgDescr)   == 0x43, "MyCfgDescr length mismatch");
_Static_assert(sizeof(MyLangDescr)  == 0x04, "MyLangDescr length mismatch");
_Static_assert(sizeof(MyManuInfo)   == 0x0E, "MyManuInfo length mismatch");
_Static_assert(sizeof(MyProdInfo)   == 0x1A, "MyProdInfo length mismatch");
_Static_assert(sizeof(MySerNumInfo) == 0x18, "MySerNumInfo length mismatch");
