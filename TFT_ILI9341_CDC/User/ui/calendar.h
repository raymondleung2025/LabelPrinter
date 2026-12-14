#ifndef __CALENDAR_H
#define __CALENDAR_H

#include "ch32v20x.h"

typedef struct
{
    uint16_t year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  leap;
} lunar_date_t;

uint8_t     Calendar_DaysInMonth(uint16_t year, uint8_t month);
uint8_t     Calendar_Weekday(uint16_t year, uint8_t month, uint8_t day);
const char *Calendar_WeekdayName(uint8_t weekday);

uint8_t     Lunar_FromSolar(uint16_t year, uint8_t month, uint8_t day,
                            lunar_date_t *out);
const char *Lunar_YearName(uint16_t lunar_year);
const char *Lunar_MonthName(uint8_t month, uint8_t leap);
const char *Lunar_DayName(uint8_t day);

uint8_t     SolarTerm_Day(uint16_t year, uint8_t month, uint8_t term_index);
const char *SolarTerm_Name(uint8_t term_index);

#endif /* __CALENDAR_H */
