#ifndef __FONT64_H
#define __FONT64_H

#include "ch32v20x.h"

#define FONT_BIG64_MAX_W    46
#define FONT_BIG64_H        64
#define FONT_BIG64_BYTES    1472    /* 46*64/2 */

typedef struct
{
    char     ch;
    uint8_t  width;
    uint8_t  data[FONT_BIG64_BYTES];
} font_big64_t;

extern const font_big64_t font_big64[];
extern const uint16_t     font_big64_num;

#endif /* __FONT64_H */
