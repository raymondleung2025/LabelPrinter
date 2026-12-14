#ifndef __UTF8_GBK_H
#define __UTF8_GBK_H

#include "ch32v20x.h"

/* 把 UTF-8 转成 GBK；返回输出字节数（不含结尾 0）。 */
uint16_t UTF8_To_GBK(const char *utf8, uint8_t *out, uint16_t max_len);

#endif /* __UTF8_GBK_H */
