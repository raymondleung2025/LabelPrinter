/********************************** (C) COPYRIGHT *******************************
* File Name          : ch32v20x_usbfs_device.c
* Author             : WCH / 移植整理
* Version            : V1.0.0
* Date               : 2026/11/27
* Description        : CH32V208 USBFS 设备驱动（CDC-ACM 虚拟串口）
*
* 相对官方 EVT 例程的改动：
*   1. 删除与 USART2 的桥接代码（不再需要 TIM2/DMA1/UART2），
*      EP2 OUT 收到的数据直接通过 USBFS_DataOut_Callback() 交给应用层；
*   2. EP2 OUT 使用固定端点缓冲 USBFS_EP2_Buf，不再做 DMA 乒乓切换；
*   3. Line Coding 保存在 USBFS_LineCoding[]，供 CDC_GET_LINE_CODING 返回；
*   4. EP3 IN 发送完成后清 USBFS_Endp_Busy[3]，由 cdc_debug.c 轮询判断可发。
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#include "ch32v20x_usbfs_device.h"

/*******************************************************************************/
/* 全局变量                                                                    */
/*******************************************************************************/
const uint8_t *pUSBFS_Descr;

/* Setup 请求 */
volatile uint8_t  USBFS_SetupReqCode;
volatile uint8_t  USBFS_SetupReqType;
volatile uint16_t USBFS_SetupReqValue;
volatile uint16_t USBFS_SetupReqIndex;
volatile uint16_t USBFS_SetupReqLen;

/* 设备状态 */
volatile uint8_t  USBFS_DevConfig;
volatile uint8_t  USBFS_DevAddr;
volatile uint8_t  USBFS_DevSleepStatus;
volatile uint8_t  USBFS_DevEnumStatus;

/* CDC 串口参数：115200 8-N-1 */
volatile uint8_t  USBFS_LineCoding[7] = { 0x00, 0xC2, 0x01, 0x00, 0x00, 0x00, 0x08 };

/* CDC 控制线状态：bit0 = DTR，bit1 = RTS */
volatile uint8_t  USBFS_CtrlLineState = 0;

/* 端点缓冲（必须 4 字节对齐，且位于 0x2000xxxx 的 SRAM 里） */
__attribute__ ((aligned(4))) uint8_t USBFS_EP0_Buf[DEF_USBD_UEP0_SIZE];
__attribute__ ((aligned(4))) uint8_t USBFS_EP1_Buf[DEF_USBD_ENDP1_SIZE];
__attribute__ ((aligned(4))) uint8_t USBFS_EP2_Buf[DEF_USBD_ENDP2_SIZE];
__attribute__ ((aligned(4))) uint8_t USBFS_EP3_Buf[DEF_USBD_ENDP3_SIZE];

/* IN 端点忙标志 */
volatile uint8_t  USBFS_Endp_Busy[DEF_UEP_NUM];

/* 应用层弱回调：收到主机数据（由 cdc_debug.c 覆盖） */
__attribute__((weak)) void USBFS_DataOut_Callback(uint8_t *pbuf, uint16_t len)
{
    (void)pbuf;
    (void)len;
}

/* 中断服务函数声明 */
void USBFS_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));

/*********************************************************************
 * @fn      USBFS_RCC_Init
 *
 * @brief   USBFS 时钟配置：USB 必须 48MHz（96M/2、144M/3 或 48M/1）
 *
 * @return  none
 */
void USBFS_RCC_Init(void)
{
    RCC_ClocksTypeDef RCC_ClocksStatus = {0};

    RCC_GetClocksFreq(&RCC_ClocksStatus);

    if(RCC_ClocksStatus.SYSCLK_Frequency == 144000000)
    {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div3);
    }
    else if(RCC_ClocksStatus.SYSCLK_Frequency == 96000000)
    {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div2);
    }
    else if(RCC_ClocksStatus.SYSCLK_Frequency == 48000000)
    {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div1);
    }
#if defined(CH32V20x_D8W) || defined(CH32V20x_D8)
    else if(RCC_ClocksStatus.SYSCLK_Frequency == 120000000)
    {
        /* ETH+TFT 方案：PLL=240MHz，HCLK=120MHz，USB 取 PLL/5 = 48MHz */
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div5);
    }
    else if((RCC_ClocksStatus.SYSCLK_Frequency == 240000000) && (RCC_USB5PRE_JUDGE() == SET))
    {
        RCC_USBCLKConfig(RCC_USBCLKSource_PLLCLK_Div5);
    }
#endif

    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_USBFS, ENABLE);
}

/*********************************************************************
 * @fn      USBFS_Device_Endp_Init
 *
 * @brief   端点初始化：EP1 IN 中断、EP2 OUT 批量、EP3 IN 批量
 *
 * @return  none
 */
void USBFS_Device_Endp_Init(void)
{
    USBFSD->UEP4_1_MOD = USBFS_UEP1_TX_EN;                        /* EP1 仅 IN */
    USBFSD->UEP2_3_MOD = USBFS_UEP2_RX_EN | USBFS_UEP3_TX_EN;     /* EP2 仅 OUT，EP3 仅 IN */

    USBFSD->UEP0_DMA = (uint32_t)USBFS_EP0_Buf;
    USBFSD->UEP1_DMA = (uint32_t)USBFS_EP1_Buf;
    USBFSD->UEP2_DMA = (uint32_t)USBFS_EP2_Buf;
    USBFSD->UEP3_DMA = (uint32_t)USBFS_EP3_Buf;

    USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_RES_ACK;
    USBFSD->UEP2_RX_CTRL = USBFS_UEP_R_RES_ACK;

    USBFSD->UEP1_TX_LEN = 0;
    USBFSD->UEP3_TX_LEN = 0;

    USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_RES_NAK;
    USBFSD->UEP1_TX_CTRL = USBFS_UEP_T_RES_NAK;
    USBFSD->UEP3_TX_CTRL = USBFS_UEP_T_RES_NAK;

    for(uint8_t i = 0; i < DEF_UEP_NUM; i++)
    {
        USBFS_Endp_Busy[i] = 0;
    }
}

/*********************************************************************
 * @fn      USBFS_Device_Init
 *
 * @brief   USBFS 设备初始化 / 关闭
 *
 * @param   sta - ENABLE 打开，DISABLE 关闭
 *
 * @return  none
 */
void USBFS_Device_Init(FunctionalState sta)
{
    if(sta)
    {
        USBFSH->BASE_CTRL = USBFS_UC_RESET_SIE | USBFS_UC_CLR_ALL;
        Delay_Us(10);
        USBFSH->BASE_CTRL = 0x00;
        USBFSD->INT_EN = USBFS_UIE_SUSPEND | USBFS_UIE_BUS_RST | USBFS_UIE_TRANSFER;
        USBFSD->BASE_CTRL = USBFS_UC_DEV_PU_EN | USBFS_UC_INT_BUSY | USBFS_UC_DMA_EN;
        USBFS_Device_Endp_Init();
        USBFSD->UDEV_CTRL = USBFS_UD_PD_DIS | USBFS_UD_PORT_EN;
        NVIC_EnableIRQ(USBFS_IRQn);
    }
    else
    {
        USBFSH->BASE_CTRL = USBFS_UC_RESET_SIE | USBFS_UC_CLR_ALL;
        Delay_Us(10);
        USBFSD->BASE_CTRL = 0x00;
        NVIC_DisableIRQ(USBFS_IRQn);
    }
}

/*********************************************************************
 * @fn      USBFS_Endp_DataUp
 *
 * @brief   通过指定 IN 端点发送数据（非阻塞）
 *
 * @param   endp - 端点号 DEF_UEP1..DEF_UEP7
 *          pbuf - 数据缓冲
 *          len  - 长度（不超过端点包长）
 *          mod  - DEF_UEP_DMA_LOAD / DEF_UEP_CPY_LOAD
 *
 * @return  0 成功，1 端点忙或参数错误
 */
uint8_t USBFS_Endp_DataUp(uint8_t endp, uint8_t *pbuf, uint16_t len, uint8_t mod)
{
    uint8_t endp_mode;
    uint8_t buf_load_offset;

    if((endp >= DEF_UEP1) && (endp <= DEF_UEP7))
    {
        if(USBFS_Endp_Busy[endp] == 0)
        {
            if((endp == DEF_UEP1) || (endp == DEF_UEP4))
            {
                endp_mode = USBFSD_UEP_MOD(0);
                if(endp == DEF_UEP1)
                {
                    endp_mode = (uint8_t)(endp_mode >> 4);
                }
            }
            else if((endp == DEF_UEP2) || (endp == DEF_UEP3))
            {
                endp_mode = USBFSD_UEP_MOD(1);
                if(endp == DEF_UEP3)
                {
                    endp_mode = (uint8_t)(endp_mode >> 4);
                }
            }
            else if((endp == DEF_UEP5) || (endp == DEF_UEP6))
            {
                endp_mode = USBFSD_UEP_MOD(2);
                if(endp == DEF_UEP6)
                {
                    endp_mode = (uint8_t)(endp_mode >> 4);
                }
            }
            else
            {
                endp_mode = USBFSD_UEP_MOD(3);
            }

            if(endp_mode & USBFSD_UEP_TX_EN)
            {
                if(endp_mode & USBFSD_UEP_RX_EN)
                {
                    buf_load_offset = 64;
                }
                else
                {
                    buf_load_offset = 0;
                }

                if(buf_load_offset == 0)
                {
                    if(mod == DEF_UEP_DMA_LOAD)
                    {
                        USBFSD_UEP_DMA(endp) = (uint16_t)(uint32_t)pbuf;
                    }
                    else
                    {
                        memcpy(USBFSD_UEP_BUF(endp), pbuf, len);
                    }
                }
                else
                {
                    memcpy(USBFSD_UEP_BUF(endp) + buf_load_offset, pbuf, len);
                }

                USBFS_Endp_Busy[endp] = 0x01;
                USBFSD_UEP_TLEN(endp) = len;
                USBFSD_UEP_CTRL(endp) = (USBFSD_UEP_CTRL(endp) & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_ACK;
            }
        }
        else
        {
            return 1;
        }
    }
    else
    {
        return 1;
    }

    return 0;
}

/*********************************************************************
 * @fn      USBFS_IRQHandler
 *
 * @brief   USBFS 中断：枚举、类请求、CDC 数据收发
 *
 * @return  none
 */
void USBFS_IRQHandler(void)
{
    uint8_t  intflag, intst, errflag;
    uint16_t len;

    intflag = USBFSD->INT_FG;
    intst   = USBFSD->INT_ST;

    if(intflag & USBFS_UIF_TRANSFER)
    {
        switch(intst & USBFS_UIS_TOKEN_MASK)
        {
            /* ---------------- IN 传输完成 ---------------- */
            case USBFS_UIS_TOKEN_IN:
                switch(intst & (USBFS_UIS_TOKEN_MASK | USBFS_UIS_ENDP_MASK))
                {
                    /* EP0：描述符 / 控制数据上行 */
                    case USBFS_UIS_TOKEN_IN | DEF_UEP0:
                        if(USBFS_SetupReqLen == 0)
                        {
                            USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_ACK;
                        }
                        if((USBFS_SetupReqType & USB_REQ_TYP_MASK) == USB_REQ_TYP_STANDARD)
                        {
                            switch(USBFS_SetupReqCode)
                            {
                                case USB_GET_DESCRIPTOR:
                                    len = (USBFS_SetupReqLen >= DEF_USBD_UEP0_SIZE) ? DEF_USBD_UEP0_SIZE : USBFS_SetupReqLen;
                                    memcpy(USBFS_EP0_Buf, pUSBFS_Descr, len);
                                    USBFS_SetupReqLen -= len;
                                    pUSBFS_Descr += len;
                                    USBFSD->UEP0_TX_LEN  = len;
                                    USBFSD->UEP0_TX_CTRL ^= USBFS_UEP_T_TOG;
                                    break;

                                case USB_SET_ADDRESS:
                                    USBFSD->DEV_ADDR = (USBFSD->DEV_ADDR & USBFS_UDA_GP_BIT) | USBFS_DevAddr;
                                    break;

                                default:
                                    break;
                            }
                        }
                        break;

                    /* EP1：CDC 通知端点发完（本工程不主动发通知） */
                    case USBFS_UIS_TOKEN_IN | CDC_CTRL_IN_EP:
                        USBFSD->UEP1_TX_CTRL ^= USBFS_UEP_T_TOG;
                        USBFSD->UEP1_TX_CTRL = (USBFSD->UEP1_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_NAK;
                        USBFS_Endp_Busy[CDC_CTRL_IN_EP] = 0;
                        break;

                    /* EP3：CDC 数据 IN 发完，释放忙标志 */
                    case USBFS_UIS_TOKEN_IN | CDC_DATA_IN_EP:
                        USBFSD->UEP3_TX_CTRL ^= USBFS_UEP_T_TOG;
                        USBFSD->UEP3_TX_CTRL = (USBFSD->UEP3_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_NAK;
                        USBFS_Endp_Busy[CDC_DATA_IN_EP] = 0;
                        break;

                    default:
                        break;
                }
                break;

            /* ---------------- OUT 传输完成 ---------------- */
            case USBFS_UIS_TOKEN_OUT:
                switch(intst & (USBFS_UIS_TOKEN_MASK | USBFS_UIS_ENDP_MASK))
                {
                    /* EP0：类请求的数据阶段（SET_LINE_CODING 的 7 字节） */
                    case USBFS_UIS_TOKEN_OUT | DEF_UEP0:
                        len = USBFSD->RX_LEN;
                        if(intst & USBFS_UIS_TOG_OK)
                        {
                            if((USBFS_SetupReqType & USB_REQ_TYP_MASK) != USB_REQ_TYP_STANDARD)
                            {
                                if(USBFS_SetupReqCode == CDC_SET_LINE_CODING)
                                {
                                    if(len >= 7)
                                    {
                                        USBFS_LineCoding[0] = USBFS_EP0_Buf[0];   /* 波特率 */
                                        USBFS_LineCoding[1] = USBFS_EP0_Buf[1];
                                        USBFS_LineCoding[2] = USBFS_EP0_Buf[2];
                                        USBFS_LineCoding[3] = USBFS_EP0_Buf[3];
                                        USBFS_LineCoding[4] = USBFS_EP0_Buf[4];   /* 停止位 */
                                        USBFS_LineCoding[5] = USBFS_EP0_Buf[5];   /* 校验   */
                                        USBFS_LineCoding[6] = USBFS_EP0_Buf[6];   /* 数据位 */
                                    }
                                }
                                USBFS_SetupReqLen = 0;
                            }
                            if(USBFS_SetupReqLen == 0)
                            {
                                USBFSD->UEP0_TX_LEN  = 0;
                                USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_ACK;
                            }
                        }
                        break;

                    /* EP2：CDC 数据 OUT，交给应用层 */
                    case USBFS_UIS_TOKEN_OUT | CDC_DATA_OUT_EP:
                        USBFSD->UEP2_RX_CTRL ^= USBFS_UEP_R_TOG;
                        len = USBFSD->RX_LEN;
                        if(intst & USBFS_UIS_TOG_OK)
                        {
                            USBFS_DataOut_Callback(USBFS_EP2_Buf, len);
                        }
                        break;

                    default:
                        break;
                }
                break;

            /* ---------------- SETUP 包 ---------------- */
            case USBFS_UIS_TOKEN_SETUP:
                USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_NAK;
                USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_NAK;

                USBFS_SetupReqType  = pUSBFS_SetupReqPak->bRequestType;
                USBFS_SetupReqCode  = pUSBFS_SetupReqPak->bRequest;
                USBFS_SetupReqLen   = pUSBFS_SetupReqPak->wLength;
                USBFS_SetupReqValue = pUSBFS_SetupReqPak->wValue;
                USBFS_SetupReqIndex = pUSBFS_SetupReqPak->wIndex;

                len     = 0;
                errflag = 0;

                if((USBFS_SetupReqType & USB_REQ_TYP_MASK) != USB_REQ_TYP_STANDARD)
                {
                    /* -------- CDC 类请求 -------- */
                    if(USBFS_SetupReqType & USB_REQ_TYP_CLASS)
                    {
                        switch(USBFS_SetupReqCode)
                        {
                            case CDC_GET_LINE_CODING:
                                pUSBFS_Descr = (uint8_t *)&USBFS_LineCoding[0];
                                len = 7;
                                break;

                            case CDC_SET_LINE_CODING:      /* 数据阶段处理 */
                                break;

                            case CDC_SET_LINE_CTLSTE:      /* DTR / RTS */
                                USBFS_CtrlLineState = (uint8_t)(USBFS_SetupReqValue & 0xFF);
                                break;

                            case CDC_SEND_BREAK:
                                break;

                            default:
                                errflag = 0xFF;
                                break;
                        }
                    }
                    else if(USBFS_SetupReqType & USB_REQ_TYP_VENDOR)
                    {
                        /* 厂商自定义请求：按需添加 */
                    }
                    else
                    {
                        errflag = 0xFF;
                    }

                    if(errflag == 0)
                    {
                        if(USBFS_SetupReqType & DEF_UEP_IN)
                        {
                            len = (USBFS_SetupReqLen >= DEF_USBD_UEP0_SIZE) ? DEF_USBD_UEP0_SIZE : USBFS_SetupReqLen;
                            memcpy(USBFS_EP0_Buf, pUSBFS_Descr, len);
                            pUSBFS_Descr += len;
                        }
                    }
                }
                else
                {
                    /* -------- 标准请求 -------- */
                    switch(USBFS_SetupReqCode)
                    {
                        case USB_GET_DESCRIPTOR:
                            switch((uint8_t)(USBFS_SetupReqValue >> 8))
                            {
                                case USB_DESCR_TYP_DEVICE:
                                    pUSBFS_Descr = MyDevDescr;
                                    len = DEF_USBD_DEVICE_DESC_LEN;
                                    break;

                                case USB_DESCR_TYP_CONFIG:
                                    pUSBFS_Descr = MyCfgDescr;
                                    len = DEF_USBD_CONFIG_DESC_LEN;
                                    break;

                                case USB_DESCR_TYP_STRING:
                                    switch((uint8_t)(USBFS_SetupReqValue & 0xFF))
                                    {
                                        case DEF_STRING_DESC_LANG:
                                            pUSBFS_Descr = MyLangDescr;
                                            len = DEF_USBD_LANG_DESC_LEN;
                                            break;

                                        case DEF_STRING_DESC_MANU:
                                            pUSBFS_Descr = MyManuInfo;
                                            len = DEF_USBD_MANU_DESC_LEN;
                                            break;

                                        case DEF_STRING_DESC_PROD:
                                            pUSBFS_Descr = MyProdInfo;
                                            len = DEF_USBD_PROD_DESC_LEN;
                                            break;

                                        case DEF_STRING_DESC_SERN:
                                            pUSBFS_Descr = MySerNumInfo;
                                            len = DEF_USBD_SN_DESC_LEN;
                                            break;

                                        default:
                                            errflag = 0xFF;
                                            break;
                                    }
                                    break;

                                default:
                                    errflag = 0xFF;
                                    break;
                            }

                            if(errflag == 0)
                            {
                                if(USBFS_SetupReqLen > len)
                                {
                                    USBFS_SetupReqLen = len;
                                }
                                len = (USBFS_SetupReqLen >= DEF_USBD_UEP0_SIZE) ? DEF_USBD_UEP0_SIZE : USBFS_SetupReqLen;
                                memcpy(USBFS_EP0_Buf, pUSBFS_Descr, len);
                                pUSBFS_Descr += len;
                            }
                            break;

                        case USB_SET_ADDRESS:
                            USBFS_DevAddr = (uint8_t)(USBFS_SetupReqValue & 0xFF);
                            break;

                        case USB_GET_CONFIGURATION:
                            USBFS_EP0_Buf[0] = USBFS_DevConfig;
                            if(USBFS_SetupReqLen > 1)
                            {
                                USBFS_SetupReqLen = 1;
                            }
                            break;

                        case USB_SET_CONFIGURATION:
                            USBFS_DevConfig = (uint8_t)(USBFS_SetupReqValue & 0xFF);
                            USBFS_DevEnumStatus = 0x01;
                            break;

                        case USB_CLEAR_FEATURE:
                            if((USBFS_SetupReqType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE)
                            {
                                if((uint8_t)(USBFS_SetupReqValue & 0xFF) == USB_REQ_FEAT_REMOTE_WAKEUP)
                                {
                                    USBFS_DevSleepStatus &= ~0x01;
                                }
                                else
                                {
                                    errflag = 0xFF;
                                }
                            }
                            else if((USBFS_SetupReqType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP)
                            {
                                if((uint8_t)(USBFS_SetupReqValue & 0xFF) == USB_REQ_FEAT_ENDP_HALT)
                                {
                                    switch((uint8_t)(USBFS_SetupReqIndex & 0xFF))
                                    {
                                        case (DEF_UEP_IN | CDC_CTRL_IN_EP):
                                            USBFSD->UEP1_TX_CTRL = USBFS_UEP_T_RES_ACK;
                                            break;

                                        case (DEF_UEP_OUT | CDC_DATA_OUT_EP):
                                            USBFSD->UEP2_RX_CTRL = USBFS_UEP_R_RES_ACK;
                                            break;

                                        case (DEF_UEP_IN | CDC_DATA_IN_EP):
                                            USBFSD->UEP3_TX_CTRL = USBFS_UEP_T_RES_NAK;
                                            break;

                                        default:
                                            errflag = 0xFF;
                                            break;
                                    }
                                }
                                else
                                {
                                    errflag = 0xFF;
                                }
                            }
                            else
                            {
                                errflag = 0xFF;
                            }
                            break;

                        case USB_SET_FEATURE:
                            if((USBFS_SetupReqType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE)
                            {
                                if((uint8_t)(USBFS_SetupReqValue & 0xFF) == USB_REQ_FEAT_REMOTE_WAKEUP)
                                {
                                    if(MyCfgDescr[7] & 0x20)
                                    {
                                        USBFS_DevSleepStatus |= 0x01;
                                    }
                                    else
                                    {
                                        errflag = 0xFF;
                                    }
                                }
                                else
                                {
                                    errflag = 0xFF;
                                }
                            }
                            else if((USBFS_SetupReqType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP)
                            {
                                if((uint8_t)(USBFS_SetupReqValue & 0xFF) == USB_REQ_FEAT_ENDP_HALT)
                                {
                                    switch((uint8_t)(USBFS_SetupReqIndex & 0xFF))
                                    {
                                        case (DEF_UEP_IN | CDC_CTRL_IN_EP):
                                            USBFSD->UEP1_TX_CTRL = (USBFSD->UEP1_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_STALL;
                                            break;

                                        case (DEF_UEP_OUT | CDC_DATA_OUT_EP):
                                            USBFSD->UEP2_RX_CTRL = (USBFSD->UEP2_RX_CTRL & ~USBFS_UEP_R_RES_MASK) | USBFS_UEP_R_RES_STALL;
                                            break;

                                        case (DEF_UEP_IN | CDC_DATA_IN_EP):
                                            USBFSD->UEP3_TX_CTRL = (USBFSD->UEP3_TX_CTRL & ~USBFS_UEP_T_RES_MASK) | USBFS_UEP_T_RES_STALL;
                                            break;

                                        default:
                                            errflag = 0xFF;
                                            break;
                                    }
                                }
                                else
                                {
                                    errflag = 0xFF;
                                }
                            }
                            else
                            {
                                errflag = 0xFF;
                            }
                            break;

                        case USB_GET_INTERFACE:
                            USBFS_EP0_Buf[0] = 0x00;
                            if(USBFS_SetupReqLen > 1)
                            {
                                USBFS_SetupReqLen = 1;
                            }
                            break;

                        case USB_SET_INTERFACE:
                            break;

                        case USB_GET_STATUS:
                            USBFS_EP0_Buf[0] = 0x00;
                            USBFS_EP0_Buf[1] = 0x00;
                            if((USBFS_SetupReqType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_DEVICE)
                            {
                                if(USBFS_DevSleepStatus & 0x01)
                                {
                                    USBFS_EP0_Buf[0] = 0x02;
                                }
                            }
                            else if((USBFS_SetupReqType & USB_REQ_RECIP_MASK) == USB_REQ_RECIP_ENDP)
                            {
                                switch((uint8_t)(USBFS_SetupReqIndex & 0xFF))
                                {
                                    case (DEF_UEP_IN | CDC_CTRL_IN_EP):
                                        if((USBFSD->UEP1_TX_CTRL & USBFS_UEP_T_RES_MASK) == USBFS_UEP_T_RES_STALL)
                                        {
                                            USBFS_EP0_Buf[0] = 0x01;
                                        }
                                        break;

                                    case (DEF_UEP_OUT | CDC_DATA_OUT_EP):
                                        if((USBFSD->UEP2_RX_CTRL & USBFS_UEP_R_RES_MASK) == USBFS_UEP_R_RES_STALL)
                                        {
                                            USBFS_EP0_Buf[0] = 0x01;
                                        }
                                        break;

                                    case (DEF_UEP_IN | CDC_DATA_IN_EP):
                                        if((USBFSD->UEP3_TX_CTRL & USBFS_UEP_T_RES_MASK) == USBFS_UEP_T_RES_STALL)
                                        {
                                            USBFS_EP0_Buf[0] = 0x01;
                                        }
                                        break;

                                    default:
                                        errflag = 0xFF;
                                        break;
                                }
                            }
                            else
                            {
                                errflag = 0xFF;
                            }

                            if(USBFS_SetupReqLen > 2)
                            {
                                USBFS_SetupReqLen = 2;
                            }
                            break;

                        default:
                            errflag = 0xFF;
                            break;
                    }
                }

                /* 不支持的请求回 STALL，否则启动数据/状态阶段 */
                if(errflag == 0xFF)
                {
                    USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_STALL;
                    USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_STALL;
                }
                else
                {
                    if(USBFS_SetupReqType & DEF_UEP_IN)
                    {
                        len = (USBFS_SetupReqLen > DEF_USBD_UEP0_SIZE) ? DEF_USBD_UEP0_SIZE : USBFS_SetupReqLen;
                        USBFS_SetupReqLen -= len;
                        USBFSD->UEP0_TX_LEN  = len;
                        USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_ACK;
                    }
                    else
                    {
                        if(USBFS_SetupReqLen == 0)
                        {
                            USBFSD->UEP0_TX_LEN  = 0;
                            USBFSD->UEP0_TX_CTRL = USBFS_UEP_T_TOG | USBFS_UEP_T_RES_ACK;
                        }
                        else
                        {
                            USBFSD->UEP0_RX_CTRL = USBFS_UEP_R_TOG | USBFS_UEP_R_RES_ACK;
                        }
                    }
                }
                break;

            default:
                break;
        }

        USBFSD->INT_FG = USBFS_UIF_TRANSFER;
    }
    else if(intflag & USBFS_UIF_BUS_RST)
    {
        /* 总线复位：重新枚举 */
        USBFS_DevConfig = 0;
        USBFS_DevAddr = 0;
        USBFS_DevSleepStatus = 0;
        USBFS_DevEnumStatus = 0;

        USBFSD->DEV_ADDR = 0;
        USBFS_Device_Endp_Init();

        USBFSD->INT_FG = USBFS_UIF_BUS_RST;
    }
    else if(intflag & USBFS_UIF_SUSPEND)
    {
        USBFSD->INT_FG = USBFS_UIF_SUSPEND;
        Delay_Us(10);

        if(USBFSD->MIS_ST & USBFS_UMS_SUSPEND)
        {
            USBFS_DevSleepStatus |= 0x02;
        }
        else
        {
            USBFS_DevSleepStatus &= ~0x02;
        }
    }
    else
    {
        USBFSD->INT_FG = intflag;
    }
}
