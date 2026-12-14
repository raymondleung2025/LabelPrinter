#ifndef __GBK_MAP_H
#define __GBK_MAP_H

#include "ch32v20x.h"

/* 每条 = (Unicode << 16) | GBK 双字节 */
extern const uint32_t g_gbk_map[];
extern const uint16_t g_gbk_map_count;

#endif /* __GBK_MAP_H */
