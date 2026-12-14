#ifndef __GBK_FONT_H
#define __GBK_FONT_H

#include "ch32v20x.h"

/* W25Q128 中的三套 GBK 4bpp 字库 */
#define GBK_FONT_12_BASE    0x00100000UL   /* 12x12, 72 B/glyph  */
#define GBK_FONT_16_BASE    0x002A5000UL   /* 16x16, 128 B/glyph */
#define GBK_FONT_20_BASE    0x00592000UL   /* 20x20, 200 B/glyph */

void    GBK_SetTracking(uint8_t px);
uint8_t GBK_FontAvailable(uint8_t size);
uint8_t GBK_DrawText(uint16_t x, uint16_t y, const char *gbk,
                     uint16_t fg, uint16_t bg, uint8_t size);
uint8_t GBK_DrawUtf8(uint16_t x, uint16_t y, const char *utf8,
                     uint16_t fg, uint16_t bg, uint8_t size);

#endif /* __GBK_FONT_H */
