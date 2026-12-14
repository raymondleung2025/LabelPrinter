#include "calendar.h"

#include <stdio.h>
#include <string.h>

#include "calendar_lunar.inc"
#include "calendar_solar.inc"

static uint8_t is_leap(uint16_t y)
{
    return ((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0);
}

uint8_t Calendar_DaysInMonth(uint16_t year, uint8_t month)
{
    static const uint8_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

    if((month < 1) || (month > 12))
    {
        return 0;
    }
    if((month == 2) && is_leap(year))
    {
        return 29;
    }
    return days[month - 1];
}

/* 0=Sunday ... 6=Saturday */
uint8_t Calendar_Weekday(uint16_t year, uint8_t month, uint8_t day)
{
    static const uint8_t t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    uint16_t y = year;

    if(month < 3)
    {
        y--;
    }
    return (uint8_t)((y + y / 4 - y / 100 + y / 400 + t[month - 1] + day) % 7);
}

const char *Calendar_WeekdayName(uint8_t weekday)
{
    static const char *names[7] = {"日", "一", "二", "三", "四", "五", "六"};

    if(weekday > 6)
    {
        return "";
    }
    return names[weekday];
}

static uint16_t lunar_year_days(uint32_t info)
{
    uint16_t sum = 0;
    uint8_t  m;

    for(m = 1; m <= 12; m++)
    {
        sum = (uint16_t)(sum + 29 + ((info >> (16 - m)) & 1));
    }
    if((info & 0x0F) != 0)
    {
        sum = (uint16_t)(sum + 29 + ((info >> 16) & 1));
    }
    return sum;
}

static uint32_t solar_day_index(uint16_t year, uint8_t month, uint8_t day)
{
    uint32_t days = 0;
    uint16_t y;
    uint8_t  m;

    for(y = 1900; y < year; y++)
    {
        days += is_leap(y) ? 366u : 365u;
    }
    for(m = 1; m < month; m++)
    {
        days += Calendar_DaysInMonth(year, m);
    }
    days += (uint32_t)(day - 1);
    return days - 30u;      /* 1900-01-31 = 农历 1900 正月初一 */
}

uint8_t Lunar_FromSolar(uint16_t year, uint8_t month, uint8_t day,
                        lunar_date_t *out)
{
    uint32_t offset;
    uint32_t info;
    uint16_t ly;
    uint8_t  m;
    uint8_t  leap;

    if((out == 0) || (year < 1900) || (year > 2099) ||
       (month < 1) || (month > 12) || (day < 1) ||
       (day > Calendar_DaysInMonth(year, month)) ||
       ((year == 1900) && (month == 1) && (day < 31)))
    {
        return 0;
    }

    offset = solar_day_index(year, month, day);

    for(ly = 1900; ly < 2100; ly++)
    {
        info = s_lunar_info[ly - 1900];
        {
            uint16_t yd = lunar_year_days(info);
            if(offset < yd)
            {
                break;
            }
            offset -= yd;
        }
    }
    if(ly >= 2100)
    {
        return 0;
    }

    info = s_lunar_info[ly - 1900];
    leap = (uint8_t)(info & 0x0F);

    for(m = 1; m <= 12; m++)
    {
        uint8_t md;

        /* 先过正常月份，再过闰月（闰月在同一个农历月之后） */
        md = (uint8_t)(29 + ((info >> (16 - m)) & 1));
        if(offset < md)
        {
            out->year = ly;
            out->month = m;
            out->day = (uint8_t)(offset + 1);
            out->leap = 0;
            return 1;
        }
        offset -= md;

        if(leap == m)
        {
            md = (uint8_t)(29 + ((info >> 16) & 1));
            if(offset < md)
            {
                out->year = ly;
                out->month = m;
                out->day = (uint8_t)(offset + 1);
                out->leap = 1;
                return 1;
            }
            offset -= md;
        }
    }
    return 0;
}

const char *Lunar_YearName(uint16_t lunar_year)
{
    static const char *stems[10] = {"甲", "乙", "丙", "丁", "戊",
                                    "己", "庚", "辛", "壬", "癸"};
    static const char *branches[12] = {"子", "丑", "寅", "卯", "辰", "巳",
                                       "午", "未", "申", "酉", "戌", "亥"};
    static char buf[16];
    uint16_t n;

    if(lunar_year < 4)
    {
        return "";
    }
    n = (uint16_t)(lunar_year - 4);
    snprintf(buf, sizeof(buf), "%s%s年", stems[n % 10], branches[n % 12]);
    return buf;
}

const char *Lunar_MonthName(uint8_t month, uint8_t leap)
{
    static const char *names[12] = {"正", "二", "三", "四", "五", "六",
                                    "七", "八", "九", "十", "冬", "腊"};
    static char buf[16];

    if((month < 1) || (month > 12))
    {
        return "";
    }
    snprintf(buf, sizeof(buf), "%s%s月", leap ? "闰" : "", names[month - 1]);
    return buf;
}

const char *Lunar_DayName(uint8_t day)
{
    static const char *names[30] = {
        "初一", "初二", "初三", "初四", "初五", "初六", "初七", "初八", "初九", "初十",
        "十一", "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九", "二十",
        "廿一", "廿二", "廿三", "廿四", "廿五", "廿六", "廿七", "廿八", "廿九", "三十"
    };

    if((day < 1) || (day > 30))
    {
        return "";
    }
    return names[day - 1];
}

uint8_t SolarTerm_Day(uint16_t year, uint8_t month, uint8_t term_index)
{
    if((year < 1900) || (year > 2099) || (term_index > 23) ||
       (month < 1) || (month > 12))
    {
        return 0;
    }
    if(term_index / 2 != (uint8_t)(month - 1))
    {
        return 0;
    }
    return s_solar_term_days[year - 1900][term_index];
}

const char *SolarTerm_Name(uint8_t term_index)
{
    static const char *names[24] = {
        "小寒", "大寒", "立春", "雨水", "惊蛰", "春分",
        "清明", "谷雨", "立夏", "小满", "芒种", "夏至",
        "小暑", "大暑", "立秋", "处暑", "白露", "秋分",
        "寒露", "霜降", "立冬", "小雪", "大雪", "冬至"
    };

    if(term_index > 23)
    {
        return "";
    }
    return names[term_index];
}
