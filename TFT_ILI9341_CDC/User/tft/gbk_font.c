#include "gbk_font.h"
#include "w25q128.h"
#include "ili9341.h"
#include "utf8_gbk.h"

#define GBK_FONT_SLOTS      23940UL

typedef struct
{
    uint32_t base;
    uint8_t  size;
    uint16_t bytes;
} gbk_font_info_t;

typedef struct
{
    uint32_t base;
    uint8_t  size;
    uint8_t  width;
    uint16_t bytes;
    uint8_t  mask;
} gbk_ascii_info_t;

static const gbk_font_info_t s_fonts[] =
{
    {GBK_FONT_12_BASE, 12, 72},
    {GBK_FONT_16_BASE, 16, 128},
    {GBK_FONT_20_BASE, 20, 200},
};

static const gbk_ascii_info_t s_ascii_fonts[] =
{
    {0x00C26000UL, 12, 7,  48,  0x01},
    {0x00C28000UL, 16, 9,  80,  0x02},
    {0x00C2A000UL, 20, 12, 120, 0x04},
};

static uint8_t s_tracking = 0;
static uint8_t s_ascii_mask = 0xFF;

void GBK_SetTracking(uint8_t px)
{
    s_tracking = px;
}

static const gbk_font_info_t *gbk_find_font(uint8_t size)
{
    uint8_t i;

    for(i = 0; i < sizeof(s_fonts) / sizeof(s_fonts[0]); i++)
    {
        if(s_fonts[i].size == size)
        {
            return &s_fonts[i];
        }
    }
    return 0;
}

static const gbk_ascii_info_t *gbk_find_ascii(uint8_t size)
{
    uint8_t i;

    for(i = 0; i < sizeof(s_ascii_fonts) / sizeof(s_ascii_fonts[0]); i++)
    {
        if(s_ascii_fonts[i].size == size)
        {
            return &s_ascii_fonts[i];
        }
    }
    return 0;
}

static uint32_t gbk_slot(uint8_t b1, uint8_t b2)
{
    uint32_t trail;

    if((b1 < 0x81) || (b1 > 0xFE) || (b2 < 0x40) || (b2 > 0xFE) || (b2 == 0x7F))
    {
        return 0xFFFFFFFFUL;
    }

    trail = (b2 > 0x7F) ? ((uint32_t)b2 - 0x41UL) : ((uint32_t)b2 - 0x40UL);
    return ((uint32_t)(b1 - 0x81) * 190UL) + trail;
}

uint8_t GBK_FontAvailable(uint8_t size)
{
    uint8_t mask = W25Q_DetectFonts();

    if(size == 12) return (mask & 0x01) ? 1 : 0;
    if(size == 16) return (mask & 0x02) ? 1 : 0;
    if(size == 20) return (mask & 0x04) ? 1 : 0;
    return 0;
}

uint8_t GBK_DrawText(uint16_t x, uint16_t y, const char *gbk,
                     uint16_t fg, uint16_t bg, uint8_t size)
{
    const gbk_font_info_t *fi = gbk_find_font(size);
    const gbk_ascii_info_t *af = gbk_find_ascii(size);
    uint8_t  buf[200];
    uint8_t  abuf[120];
    uint16_t cx = x;
    uint16_t cy = y;
    uint16_t line_h;

    if((fi == 0) || (gbk == 0))
    {
        return 0;
    }

    if(s_ascii_mask == 0xFF)
    {
        s_ascii_mask = W25Q_DetectAsciiFonts();
    }

    line_h = (uint16_t)(size + 4);

    while(*gbk)
    {
        uint8_t b = (uint8_t)*gbk;

        if(b == '\n')
        {
            cx = x;
            cy = (uint16_t)(cy + line_h);
            gbk++;
            continue;
        }

        if(b < 0x80)
        {
            uint16_t adv = (af != 0) ? af->width : 8;
            uint8_t  yoff = (uint8_t)((size / 4) - 2);  /* ASCII 基线补偿 */

            if((b < 0x20) || (b > 0x7E))
            {
                gbk++;
                continue;
            }
            if((uint16_t)(cx + adv) > TFT_Width())
            {
                cx = x;
                cy = (uint16_t)(cy + line_h);
            }

            if((af != 0) && (s_ascii_mask & af->mask) &&
               W25Q_Read(af->base + (uint32_t)(b - 0x20) * af->bytes,
                         abuf, af->bytes))
            {
                TFT_DrawBitmap4bpp(cx, (uint16_t)(cy + yoff),
                                   af->width, af->size, abuf, fg, bg);
                cx = (uint16_t)(cx + adv);
            }
            else
            {
                TFT_ShowAscii(cx, cy, b, fg, bg);
                cx = (uint16_t)(cx + 8);
            }
            gbk++;
            continue;
        }

        if(gbk[1] == 0)
        {
            break;
        }

        {
            uint16_t adv = (uint16_t)(size + s_tracking);

            if((uint16_t)(cx + adv) > TFT_Width())
            {
                cx = x;
                cy = (uint16_t)(cy + line_h);
            }

            {
                uint32_t slot = gbk_slot(b, (uint8_t)gbk[1]);

                if((slot < GBK_FONT_SLOTS) &&
                   W25Q_Read(fi->base + slot * fi->bytes, buf, fi->bytes))
                {
                    TFT_DrawBitmap4bpp(cx, cy, size, size, buf, fg, bg);
                }
                else
                {
                    TFT_FillRect(cx, cy, size, size, bg);
                }
            }

            cx = (uint16_t)(cx + adv);
            gbk += 2;
        }
    }

    return 1;
}

uint8_t GBK_DrawUtf8(uint16_t x, uint16_t y, const char *utf8,
                     uint16_t fg, uint16_t bg, uint8_t size)
{
    uint8_t gbk[256];

    UTF8_To_GBK(utf8, gbk, sizeof(gbk));
    return GBK_DrawText(x, y, (const char *)gbk, fg, bg, size);
}
