#ifndef __FONT32_H
#define __FONT32_H

#include "ch32v20x.h"

#define FONT_BIG32_W        24
#define FONT_BIG32_H        32
#define FONT_BIG32_BYTES    384     /* 24*32/2 */

typedef struct
{
    char    ch;
    uint8_t data[FONT_BIG32_BYTES];
} font_big32_t;

extern const font_big32_t font_big32[];
extern const uint16_t     font_big32_num;

#endif /* __FONT32_H */
