#ifndef __SYS_TIME_H
#define __SYS_TIME_H

#include "ch32v20x.h"

typedef struct
{
    uint16_t year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;
} sys_time_t;

void     SYS_TIME_Init(void);
void     SYS_TIME_Get(sys_time_t *t);
uint8_t  SYS_TIME_Set(uint16_t year, uint8_t month, uint8_t day,
                      uint8_t hour, uint8_t minute, uint8_t second);
void     SYS_TIME_Format(char *buf, uint8_t len);   /* YYYY-MM-DD HH:MM:SS */

#endif /* __SYS_TIME_H */
