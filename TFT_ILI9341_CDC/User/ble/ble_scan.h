/********************************** (C) COPYRIGHT *******************************
* File Name          : ble_scan.h
* Description        : BLE 被动扫描（Observer），给 TFT 菜单显示用
*
* 用法：
*   BleScan_Init()   初始化（在 WCHBLE_Init/HAL_Init/GAPRole_ObserverInit 之后）
*   BleScan_Poll()   主循环里每圈调用（内部只做超时老化，很轻）
*   BleScan_Count()  当前表里的设备数
*   BleScan_At(i)    取第 i 个设备
*   BleScan_Restart() 清空并重新开始扫描
*
* 注意：TMOS_SystemProcess() 必须持续被调用，否则扫描事件不会来。
*******************************************************************************/
#ifndef __BLE_SCAN_H
#define __BLE_SCAN_H

#include "ch32v20x.h"

#define BLE_SCAN_MAX        12      /* 最多保存多少个设备 */
#define BLE_SCAN_NAME_LEN   17      /* 名字缓冲（16 字符 + 结束符） */
#define BLE_SCAN_TIMEOUT_S  30      /* 超过这么多秒没再收到就老化掉 */

typedef struct
{
    uint8_t  addr[6];
    int8_t   rssi;
    uint8_t  has_name;
    char     name[BLE_SCAN_NAME_LEN];
    uint32_t last_ms;               /* 最后一次收到的时间（g_ms_tick） */
} ble_scan_dev_t;

void                BleScan_Init(void);
void                BleScan_Poll(void);
uint8_t             BleScan_Count(void);
const ble_scan_dev_t *BleScan_At(uint8_t idx);
void                BleScan_Restart(void);

uint32_t            BleScan_Reports(void);     /* 收到的广播包总数 */
uint16_t            BleScan_Unique(void);      /* 历史上去重过的设备数 */

#endif /* __BLE_SCAN_H */
