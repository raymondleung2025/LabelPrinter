/********************************** (C) COPYRIGHT *******************************
* File Name          : ch32v20x_it.c
* Author             : 移植整理
* Version            : V1.2.0
* Date               : 2026/11/27
* Description        : 中断服务函数
*                      （USBFS_IRQHandler 在 ch32v20x_usbfs_device.c 里）
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#include "ch32v20x_it.h"
#include "cdc_debug.h"
#include "eth_driver.h"
#include "HAL.h"      /* BB_IRQLibHandler 声明 */

void NMI_Handler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void HardFault_Handler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void TIM3_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void ETH_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));
void BB_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));

/* 1ms 计时（菜单/状态机用） */
volatile uint32_t g_ms_tick = 0;

/*********************************************************************
 * @fn      NMI_Handler
 *
 * @brief   不可屏蔽中断，死循环等调试器
 *
 * @return  none
 */
void NMI_Handler(void)
{
    while(1)
    {
    }
}

/*********************************************************************
 * @fn      HardFault_Handler
 *
 * @brief   硬件错误：先通过 CDC 报一句，再软复位
 *
 * @return  none
 */
void HardFault_Handler(void)
{
    static const char msg[] = "\r\n!! HardFault, system reset !!\r\n";

    (void)CDC_Write((const uint8_t *)msg, (uint16_t)(sizeof(msg) - 1));

    NVIC_SystemReset();

    while(1)
    {
    }
}

/*********************************************************************
 * @fn      TIM3_IRQHandler
 *
 * @brief   TIM3 1ms 中断（TIM2 已让给 LCD 背光 PWM）：累加毫秒计数；每 10ms 给 WCHNET 一个系统节拍
 *
 * @return  none
 */
void TIM3_IRQHandler(void)
{
    static uint8_t div = 0;

    g_ms_tick++;

    if(++div >= WCHNETTIMERPERIOD)
    {
        div = 0;
        WCHNET_TimeIsr(WCHNETTIMERPERIOD);
    }

    TIM_ClearITPendingBit(TIM3, TIM_IT_Update);
}

/*********************************************************************
 * @fn      ETH_IRQHandler
 *
 * @brief   以太网中断：交给 WCHNET 协议栈
 *
 * @return  none
 */
void ETH_IRQHandler(void)
{
    WCHNET_ETHIsr();
}

/*********************************************************************
 * @fn      BB_IRQHandler
 *
 * @brief   BLE 基带中断：必须转给协议栈，否则扫描/连接事件收不到
 *          （BLE 接收完成就是走这个中断）
 *
 * @return  none
 */
void BB_IRQHandler(void)
{
    BB_IRQLibHandler();
}
