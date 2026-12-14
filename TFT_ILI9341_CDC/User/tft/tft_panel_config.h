#ifndef __TFT_PANEL_CONFIG_H
#define __TFT_PANEL_CONFIG_H

#include "ch32v20x.h"

/* ==================================================================
 * 屏幕选择：只改这一处
 *
 *   TFT_CTRL_ILI9341 : 2.4 寸 ILI9341，240x320
 *   TFT_CTRL_ST7796  : 3.5 寸 ST7796，320x480
 *
 * 也可以在编译选项里加：
 *   -DTFT_CTRL=TFT_CTRL_ST7796
 * ================================================================== */
#define TFT_CTRL_ILI9341        1
#define TFT_CTRL_ST7796         2

#ifndef TFT_CTRL
#define TFT_CTRL                TFT_CTRL_ILI9341
#endif

/* ---------------- 两种屏幕的公共引脚 ---------------- */
#define TFT_PIN_SCK             GPIO_Pin_13    /* PB13 = SPI2_SCK */
#define TFT_PIN_MOSI            GPIO_Pin_15    /* PB15 = SPI2_MOSI */
#define TFT_PIN_RST             GPIO_Pin_12    /* PB12 */
#define TFT_PIN_DC              GPIO_Pin_10    /* PB10 */
#define TFT_PIN_PANEL_IO        GPIO_Pin_11    /* ILI=BL / ST7796=CS */

#if (TFT_CTRL == TFT_CTRL_ILI9341)

/* ---------------- ILI9341 240x320 ---------------- */
#define TFT_PANEL_NAME          "ILI9341 2.4\" 240x320"
#define TFT_PANEL_W             240
#define TFT_PANEL_H             320

/* ILI9341 模组 CS 直接接地，不需要软件控制 */
#define TFT_PIN_CS              0
#define TFT_CS_CONTROL          0

/* PB11 = 背光，支持 TIM2_CH4 PWM 调光 */
#define TFT_PIN_BL              GPIO_Pin_11
#define TFT_HAVE_BL             1
#define TFT_BL_PWM              1
#define TFT_BL_ACTIVE_LOW       0

#define TFT_MADCTL_BGR          0x08
#define TFT_MADCTL_COLOR_ORDER  0x00
#define TFT_INVERT              0
#define TFT_DEFAULT_ROTATION    2

#elif (TFT_CTRL == TFT_CTRL_ST7796)

/* ---------------- ST7796 320x480 3.5 寸 ---------------- */
#define TFT_PANEL_NAME          "ST7796 3.5\" 320x480"
#define TFT_PANEL_W             320
#define TFT_PANEL_H             480

/* 3.5 寸板上原背光脚 PB11 改为屏幕 CS；BLK 不接管 */
#define TFT_PIN_CS              GPIO_Pin_11
#define TFT_CS_CONTROL          1
#define TFT_PIN_BL              0
#define TFT_HAVE_BL             0
#define TFT_BL_PWM              0
#define TFT_BL_ACTIVE_LOW       0

#define TFT_MADCTL_BGR          0x08
#define TFT_MADCTL_COLOR_ORDER  0x08
#define TFT_INVERT              0
#define TFT_DEFAULT_ROTATION    2

#else
#error "TFT_CTRL must be TFT_CTRL_ILI9341 or TFT_CTRL_ST7796"
#endif

/* ---------------- 旋转基值（不含 BGR 位） ----------------
 * 两种面板的 MADCTL 位定义兼容，默认使用同一组基值。
 * 如果某个方向上下/左右反了，可单独调整这四个宏。
 */
#define TFT_MADCTL_ROT0         0x40    /* MX */
#define TFT_MADCTL_ROT1         0x20    /* MV */
#define TFT_MADCTL_ROT2         0x80    /* MY */
#define TFT_MADCTL_ROT3         0xE0    /* MX | MY | MV */

#endif /* __TFT_PANEL_CONFIG_H */
