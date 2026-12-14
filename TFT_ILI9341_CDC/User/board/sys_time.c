#include "sys_time.h"

#include <stdio.h>
#include <string.h>

extern volatile uint32_t g_ms_tick;

static int32_t  s_epoch = 0;            /* seconds since 1970-01-01 */
static uint32_t s_ms_base = 0;

static uint8_t st_month_from_build(void)
{
    static const char mons[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    uint8_t i;

    for(i = 0; i < 12; i++)
    {
        if(memcmp(__DATE__, &mons[i * 3], 3) == 0)
        {
            return (uint8_t)(i + 1);
        }
    }
    return 1;
}

static int32_t days_from_civil(uint16_t y, uint8_t m, uint8_t d)
{
    int32_t  yy = (int32_t)y - (m <= 2 ? 1 : 0);
    int32_t  era = yy / 400;
    uint32_t yoe = (uint32_t)(yy - era * 400);
    uint32_t mp  = (m > 2) ? ((uint32_t)m - 3u) : ((uint32_t)m + 9u);
    uint32_t doy = (153u * mp + 2u) / 5u + (uint32_t)d - 1u;
    uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;

    return (int32_t)(era * 146097 + (int32_t)doe - 719468);
}

static void civil_from_days(int32_t z, uint16_t *py, uint8_t *pm, uint8_t *pd)
{
    int32_t  era;
    uint32_t doe, yoe, doy, mp, d, m;
    int32_t  y;

    z += 719468;
    era = z / 146097;
    doe = (uint32_t)(z - era * 146097);
    yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    y   = (int32_t)yoe + era * 400;
    doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    mp  = (5u * doy + 2u) / 153u;
    d   = doy - (153u * mp + 2u) / 5u + 1u;
    m   = (mp < 10u) ? (mp + 3u) : (mp - 9u);
    y  += (m <= 2u) ? 1 : 0;

    *py = (uint16_t)y;
    *pm = (uint8_t)m;
    *pd = (uint8_t)d;
}

static int32_t make_epoch(uint16_t y, uint8_t mo, uint8_t d,
                          uint8_t h, uint8_t mi, uint8_t se)
{
    int32_t days = days_from_civil(y, mo, d);

    return days * 86400L + (int32_t)h * 3600L + (int32_t)mi * 60L + (int32_t)se;
}

void SYS_TIME_Init(void)
{
    uint16_t year = (uint16_t)((__DATE__[7] - '0') * 1000 +
                               (__DATE__[8] - '0') * 100 +
                               (__DATE__[9] - '0') * 10 +
                               (__DATE__[10] - '0'));
    uint8_t  month = st_month_from_build();
    uint8_t  day = (uint8_t)(((__DATE__[4] == ' ') ? 0 : (__DATE__[4] - '0')) * 10 +
                             (__DATE__[5] - '0'));
    uint8_t  hh = (uint8_t)((__TIME__[0] - '0') * 10 + (__TIME__[1] - '0'));
    uint8_t  mm = (uint8_t)((__TIME__[3] - '0') * 10 + (__TIME__[4] - '0'));
    uint8_t  ss = (uint8_t)((__TIME__[6] - '0') * 10 + (__TIME__[7] - '0'));

    SYS_TIME_Set(year, month, day, hh, mm, ss);
}

uint8_t SYS_TIME_Set(uint16_t year, uint8_t month, uint8_t day,
                     uint8_t hour, uint8_t minute, uint8_t second)
{
    if((year < 2000u) || (year > 2099u) ||
       (month < 1u) || (month > 12u) ||
       (day < 1u) || (day > 31u) ||
       (hour > 23u) || (minute > 59u) || (second > 59u))
    {
        return 0;
    }

    s_epoch = make_epoch(year, month, day, hour, minute, second);
    s_ms_base = g_ms_tick;
    return 1;
}

void SYS_TIME_Get(sys_time_t *t)
{
    int32_t  delta;
    int32_t  now;
    int32_t  days;
    uint32_t sod;
    uint16_t year;
    uint8_t  month;
    uint8_t  day;

    if(t == 0)
    {
        return;
    }

    delta = (int32_t)(g_ms_tick - s_ms_base);
    now   = s_epoch + delta / 1000;

    days = now / 86400L;
    sod  = (uint32_t)(now - days * 86400L);

    civil_from_days(days, &year, &month, &day);

    t->year   = year;
    t->month  = month;
    t->day    = day;
    t->hour   = (uint8_t)(sod / 3600u);
    t->minute = (uint8_t)((sod % 3600u) / 60u);
    t->second = (uint8_t)(sod % 60u);
}

void SYS_TIME_Format(char *buf, uint8_t len)
{
    sys_time_t t;

    SYS_TIME_Get(&t);
    snprintf(buf, len, "%04u-%02u-%02u %02u:%02u:%02u",
             (unsigned int)t.year, (unsigned int)t.month, (unsigned int)t.day,
             (unsigned int)t.hour, (unsigned int)t.minute, (unsigned int)t.second);
}
