#ifndef __TOF200F_H
#define __TOF200F_H

#include "ch32v20x.h"

/* TOF200F 激光测距：UART1 PA9=TX PA10=RX，115200 8N1，Modbus-RTU */

void    TOF200F_Init(void);
void    TOF200F_Poll(void);
uint8_t TOF200F_GetDistance(uint16_t *mm);   /* 1=数据有效 */
uint8_t TOF200F_IsValid(void);

#endif /* __TOF200F_H */
