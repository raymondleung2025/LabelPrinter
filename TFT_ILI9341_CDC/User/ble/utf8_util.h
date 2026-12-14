/********************************** (C) COPYRIGHT *******************************
* File Name          : utf8_util.h
* Description        : 全链路统一 UTF-8 后的两个小工具
*                        - 把长度截到"完整 UTF-8 字符"边界（防止一条通知劈开汉字）
*                        - 判断一段字节是不是合法 UTF-8
*******************************************************************************/
#ifndef __UTF8_UTIL_H
#define __UTF8_UTIL_H

#include "ch32v20x.h"

uint16_t Utf8_TrimTail(const uint8_t *buf, uint16_t len);
uint8_t  Utf8_IsValid(const uint8_t *buf, uint16_t len);

#endif /* __UTF8_UTIL_H */
