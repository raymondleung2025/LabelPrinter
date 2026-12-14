#include "utf8_gbk.h"
#include "gbk_map.h"

static uint16_t gbk_lookup(uint16_t unicode)
{
    uint16_t lo = 0;
    uint16_t hi = g_gbk_map_count;

    while(lo < hi)
    {
        uint16_t mid = (uint16_t)((lo + hi) / 2);
        uint16_t u   = (uint16_t)(g_gbk_map[mid] >> 16);

        if(u == unicode)
        {
            return (uint16_t)(g_gbk_map[mid] & 0xFFFFu);
        }
        if(u < unicode)
        {
            lo = (uint16_t)(mid + 1);
        }
        else
        {
            hi = mid;
        }
    }
    return 0;
}

uint16_t UTF8_To_GBK(const char *utf8, uint8_t *out, uint16_t max_len)
{
    const uint8_t *s = (const uint8_t *)utf8;
    uint16_t n = 0;

    if((utf8 == 0) || (out == 0) || (max_len == 0))
    {
        return 0;
    }

    while(*s)
    {
        uint32_t cp;
        uint8_t  b = *s;

        if(b < 0x80)
        {
            if(n < (uint16_t)(max_len - 1))
            {
                out[n++] = b;
            }
            s++;
            continue;
        }

        if(((b & 0xE0) == 0xC0) && s[1])
        {
            cp = ((uint32_t)(b & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
            s += 2;
        }
        else if(((b & 0xF0) == 0xE0) && s[1] && s[2])
        {
            cp = ((uint32_t)(b & 0x0F) << 12) |
                 ((uint32_t)(s[1] & 0x3F) << 6) |
                 (uint32_t)(s[2] & 0x3F);
            s += 3;
        }
        else if(((b & 0xF8) == 0xF0) && s[1] && s[2] && s[3])
        {
            cp = ((uint32_t)(b & 0x07) << 18) |
                 ((uint32_t)(s[1] & 0x3F) << 12) |
                 ((uint32_t)(s[2] & 0x3F) << 6) |
                 (uint32_t)(s[3] & 0x3F);
            s += 4;
        }
        else
        {
            s++;
            continue;
        }

        if(cp <= 0xFFFFu)
        {
            uint16_t gbk = gbk_lookup((uint16_t)cp);

            if(gbk && (n + 1 < max_len))
            {
                out[n++] = (uint8_t)(gbk >> 8);
                out[n++] = (uint8_t)(gbk & 0xFF);
                continue;
            }
        }

        if(n < (uint16_t)(max_len - 1))
        {
            out[n++] = '?';
        }
    }

    out[n] = 0;
    return n;
}
