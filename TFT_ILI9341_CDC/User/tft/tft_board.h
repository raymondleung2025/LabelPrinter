/********************************** (C) COPYRIGHT *******************************
* File Name          : tft_board.h
* Description        : TFT 与 CH32V208WBU6 的公共接线定义
*
* 面板型号、分辨率、CS/BL 引脚在 tft_panel_config.h 里选择：
*   TFT_CTRL = TFT_CTRL_ILI9341  -> 2.4 寸 240x320
*   TFT_CTRL = TFT_CTRL_ST7796   -> 3.5 寸 320x480
*
* 公共接线（两种屏相同）：
*   TFT_DATA (MOSI) -> PB15   (= SPI2_MOSI，芯片固定)
*   TFT_CLK  (SCK)  -> PB13   (= SPI2_SCK，芯片固定)
*   TFT_RESET       -> PB12
*   TFT_DC          -> PB10
*
* ILI9341：PB11 = 背光；CS 直接接地，不控制。
* ST7796 ：PB11 = 屏幕 CS；BLK 不接管，背光常亮/由板级决定。
*******************************************************************************/
#ifndef __TFT_BOARD_H
#define __TFT_BOARD_H

#include "ch32v20x.h"
#include "tft_panel_config.h"

/* ---------------- SPI / GPIO ---------------- */
#define TFT_SPI                 SPI2
#define TFT_RCC_APB1            RCC_APB1Periph_SPI2
#define TFT_RCC_APB2            RCC_APB2Periph_GPIOB
#define TFT_PORT                GPIOB

/* 背光 PWM 调光：仅 ILI9341 使用
 *   注意：本工程把 1ms 系统节拍放在 TIM3 上，TIM2 专供背光 PWM。
 *   ST7796 的 BLK 不接管，TFT_BL_PWM 在 tft_panel_config.h 中为 0。 */
#define TFT_BL_PWM_PERIOD       500     /* 1MHz / 500 = 2kHz，人眼不闪又没噪音 */
#define TFT_BL_PWM_PRESCALER    120     /* APB1 定时器时钟 120MHz -> 1MHz */

/* SPI 时钟 = PCLK1 / 分频。96MHz 主频时 PCLK1 = 48MHz：
 *   Prescaler_4 -> 12MHz（默认，最稳）
 *   Prescaler_2 -> 24MHz（想更快可以试这个）
 */
#define TFT_SPI_PRESCALER       SPI_BaudRatePrescaler_4

#endif /* __TFT_BOARD_H */
