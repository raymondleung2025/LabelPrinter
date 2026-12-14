/********************************** (C) COPYRIGHT *******************************
* File Name          : ili9341.h
* Description        : 2.4 寸 ILI9341 (240x320) 驱动，硬件 SPI2
*******************************************************************************/
#ifndef __ILI9341_H
#define __ILI9341_H

#include "tft_board.h"
#include "font16.h"
#include "font64.h"

/* ---------------- 颜色（RGB565） ---------------- */
#define TFT_BLACK               0x0000
#define TFT_WHITE               0xFFFF
#define TFT_RED                 0xF800
#define TFT_GREEN               0x07E0
#define TFT_BLUE                0x001F
#define TFT_YELLOW              0xFFE0
#define TFT_CYAN                0x07FF
#define TFT_MAGENTA             0xF81F
#define TFT_GRAY                0x8410
#define TFT_ORANGE              0xFD20
#define TFT_DARKGRAY            0x4208

#define TFT_RGB565(r, g, b)     ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

/* ---------------- 基本控制 ---------------- */
void     TFT_Init(void);                    /* 上电初始化（默认横屏 320x240） */
void     TFT_SetRotation(uint8_t rot);      /* 0/1/2/3，0=竖屏 240x320，1=横屏 320x240 */
void     TFT_SetColorOrder(uint8_t bgr);    /* 1 = BGR(默认)  0 = RGB；红蓝反了就切换 */
void     TFT_SetInvert(uint8_t on);
void     TFT_Backlight(uint8_t on);
void     TFT_BacklightLevel(uint8_t pct);   /* 0~100 亮度（PWM） */
uint8_t  TFT_BacklightGetLevel(void);
uint8_t  TFT_BacklightReadback(void);   /* 诊断：读回 BL 引脚输出电平 */
uint16_t TFT_Width(void);
uint16_t TFT_Height(void);

/* ---------------- 运行期屏幕选择 ---------------- */
/* TFT_GetPanelType() 返回下次开机使用的保存值；
 * TFT_CurrentPanelType() 返回本次开机实际运行的屏幕。 */
uint8_t     TFT_GetPanelType(void);
uint8_t     TFT_CurrentPanelType(void);
const char *TFT_PanelShortName(uint8_t type);
const char *TFT_CurrentPanelName(void);
uint8_t     TFT_SavePanelType(uint8_t type);   /* 1=保存成功 */

/* ---------------- 绘图 ---------------- */
void     TFT_Fill(uint16_t color);
void     TFT_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void     TFT_DrawPixel(uint16_t x, uint16_t y, uint16_t color);
void     TFT_HLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color);
void     TFT_VLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color);
void     TFT_Rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color);
void     TFT_Line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color);

/* ---------------- 文字（4bpp 抗锯齿字库，见 font16.c） ---------------- */
void     TFT_ShowAscii(uint16_t x, uint16_t y, uint8_t ch, uint16_t fc, uint16_t bc);   /* 8x16 */
void     TFT_ShowString(uint16_t x, uint16_t y, const char *s, uint16_t fc, uint16_t bc);/* 8x16，支持 \n */
void     TFT_ShowBig(uint16_t x, uint16_t y, const char *s, uint16_t fc, uint16_t bc);   /* 16x24，数字/符号 */
void     TFT_ShowBig64(uint16_t x, uint16_t y, const char *s, uint16_t fc, uint16_t bc); /* 64px 数字/点 */
uint16_t TFT_MeasureBig64(const char *s);

/* 直接绘制一块 4bpp 字模（高半字节=左侧像素，0=透明，15=实心） */
void     TFT_DrawBitmap4bpp(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                            const uint8_t *data, uint16_t fc, uint16_t bc);

#endif /* __ILI9341_H */
