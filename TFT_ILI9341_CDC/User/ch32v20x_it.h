/********************************** (C) COPYRIGHT *******************************
* File Name          : ch32v20x_it.h
* Author             : 移植整理
* Version            : V1.2.0
* Date               : 2026/11/27
* Description        : 中断处理函数声明
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#ifndef __CH32V20x_IT_H
#define __CH32V20x_IT_H

#include "debug.h"

void NMI_Handler(void);
void HardFault_Handler(void);
void TIM2_IRQHandler(void);
void ETH_IRQHandler(void);

#endif /* __CH32V20x_IT_H */
