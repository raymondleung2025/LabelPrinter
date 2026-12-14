/********************************** (C) COPYRIGHT *******************************
* File Name          : ble_scan.c
* Description        : BLE 被动扫描实现（基于 WCH Observer 例程改写）
*                      - 维护一张设备表（地址/RSSI/名字/最后出现时间）
*                      - 同名设备只更新 RSSI，不重复占位
*                      - 超时老化，避免表被一次性设备占满
*******************************************************************************/
#include "ble_scan.h"
#include "CONFIG.h"
#include "HAL.h"

#include <stdio.h>
#include <string.h>

extern volatile uint32_t g_ms_tick;         /* 1ms 计时（TIM2 中断累加） */

/* ---------------- 扫描参数 ---------------- */
#define SCAN_MAX_RES            0x0C        /* 每轮扫描最多上报 12 个 */
#define SCAN_DURATION           0x4000      /* 625us 单位 -> 约 10.24s 一轮 */
#define SCAN_MODE               DEVDISC_MODE_ALL
#define SCAN_ACTIVE             TRUE        /* 主动扫描：能拿到 SCAN_RSP 里的名字 */
#define SCAN_WHITELIST          FALSE

#define START_DEVICE_EVT        0x0001

static uint8_t  s_task = INVALID_TASK_ID;
static uint8_t  s_scan_res = SCAN_MAX_RES;

static ble_scan_dev_t s_dev[BLE_SCAN_MAX];
static uint8_t        s_dev_n = 0;

static volatile uint32_t s_reports = 0;
static uint16_t          s_unique  = 0;

static void ObserverEventCB(gapRoleEvent_t *pEvent);

static const gapRoleObserverCB_t s_cb = { ObserverEventCB };

/* ---------------- 内部工具 ---------------- */
static int find_by_addr(const uint8_t *addr)
{
    uint8_t i;

    for(i = 0; i < s_dev_n; i++)
    {
        if(memcmp(s_dev[i].addr, addr, 6) == 0)
        {
            return (int)i;
        }
    }
    return -1;
}

/* 从广播数据里解析名字（AD type 0x08 简称 / 0x09 全称） */
static int adv_name(const uint8_t *data, uint8_t len, char *out, int outsz)
{
    uint8_t i = 0;

    while((i + 1) < len)
    {
        uint8_t flen = data[i];
        uint8_t type;

        if(flen == 0)
        {
            break;
        }
        if((uint16_t)(i + 1 + flen) > len)
        {
            break;
        }
        type = data[i + 1];

        if((type == 0x08) || (type == 0x09))
        {
            int n = (int)flen - 1;
            int k;

            if(n > (outsz - 1))
            {
                n = outsz - 1;
            }
            for(k = 0; k < n; k++)
            {
                uint8_t c = data[i + 2 + k];
                out[k] = ((c >= 0x20) && (c < 0x7F)) ? (char)c : '.';
            }
            out[n] = '\0';
            return 1;
        }
        i = (uint8_t)(i + flen + 1);
    }
    return 0;
}

/* 老化：超过 BLE_SCAN_TIMEOUT_S 没再出现的设备移除（保持原顺序压缩） */
static void age_out(void)
{
    uint32_t now = g_ms_tick;
    uint8_t  i, w = 0;

    for(i = 0; i < s_dev_n; i++)
    {
        if((now - s_dev[i].last_ms) <= (uint32_t)(BLE_SCAN_TIMEOUT_S * 1000))
        {
            if(w != i)
            {
                s_dev[w] = s_dev[i];
            }
            w++;
        }
    }
    s_dev_n = w;
}

/* ---------------- GAP 事件 ---------------- */
static void ObserverEventCB(gapRoleEvent_t *pEvent)
{
    switch(pEvent->gap.opcode)
    {
        case GAP_DEVICE_INIT_DONE_EVENT:
            GAPRole_ObserverStartDiscovery(SCAN_MODE, SCAN_ACTIVE, SCAN_WHITELIST);
            break;

        case GAP_DEVICE_INFO_EVENT:
        {
            gapDeviceInfoEvent_t *d = &pEvent->deviceInfo;
            int      idx;
            char     name[BLE_SCAN_NAME_LEN];

            s_reports++;

            idx = find_by_addr(d->addr);

            if(idx < 0)
            {
                if(s_dev_n >= BLE_SCAN_MAX)
                {
                    /* 表满：丢掉最早的一个，给新设备腾位 */
                    age_out();
                    if(s_dev_n >= BLE_SCAN_MAX)
                    {
                        memmove(&s_dev[0], &s_dev[1], sizeof(ble_scan_dev_t) * (BLE_SCAN_MAX - 1));
                        s_dev_n = BLE_SCAN_MAX - 1;
                    }
                }
                idx = s_dev_n++;
                memset(&s_dev[idx], 0, sizeof(ble_scan_dev_t));
                memcpy(s_dev[idx].addr, d->addr, 6);
                s_unique++;
            }

            s_dev[idx].rssi    = d->rssi;
            s_dev[idx].last_ms = g_ms_tick;

            if(!s_dev[idx].has_name &&
               adv_name(d->pEvtData, d->dataLen, name, sizeof(name)))
            {
                memcpy(s_dev[idx].name, name, BLE_SCAN_NAME_LEN);
                s_dev[idx].has_name = 1;

                printf("[SCAN] %02X:%02X:%02X:%02X:%02X:%02X rssi=%d name=%s\n",
                       d->addr[5], d->addr[4], d->addr[3], d->addr[2], d->addr[1], d->addr[0],
                       (int)d->rssi, name);
            }
        }
        break;

        case GAP_DEVICE_DISCOVERY_EVENT:
            /* 一轮扫完，立刻开下一轮（连续扫描） */
            GAPRole_ObserverStartDiscovery(SCAN_MODE, SCAN_ACTIVE, SCAN_WHITELIST);
            break;

        default:
            break;
    }
}

/* ---------------- 任务 ---------------- */
static uint16_t Observer_ProcessEvent(uint8_t task_id, uint16_t events)
{
    (void)task_id;

    if(events & START_DEVICE_EVT)
    {
        GAPRole_ObserverStartDevice((gapRoleObserverCB_t *)&s_cb);
        return (events ^ START_DEVICE_EVT);
    }
    return 0;
}

/* ---------------- 对外接口 ---------------- */
void BleScan_Init(void)
{
    s_task = TMOS_ProcessEventRegister(Observer_ProcessEvent);

    GAPRole_SetParameter(GAPROLE_MAX_SCAN_RES, sizeof(uint8_t), &s_scan_res);
    GAP_SetParamValue(TGAP_DISC_SCAN, SCAN_DURATION);

    tmos_set_event(s_task, START_DEVICE_EVT);
}

void BleScan_Poll(void)
{
    static uint32_t t_age = 0;
    uint32_t now = g_ms_tick;

    if((now - t_age) >= 2000)
    {
        t_age = now;
        age_out();
    }
}

uint8_t BleScan_Count(void)
{
    return s_dev_n;
}

const ble_scan_dev_t *BleScan_At(uint8_t idx)
{
    if(idx >= s_dev_n)
    {
        return 0;
    }
    return &s_dev[idx];
}

void BleScan_Restart(void)
{
    s_dev_n = 0;
    memset(s_dev, 0, sizeof(s_dev));
    GAPRole_ObserverStartDiscovery(SCAN_MODE, SCAN_ACTIVE, SCAN_WHITELIST);
    printf("[SCAN] restart\n");
}

uint32_t BleScan_Reports(void)
{
    return s_reports;
}

uint16_t BleScan_Unique(void)
{
    return s_unique;
}
