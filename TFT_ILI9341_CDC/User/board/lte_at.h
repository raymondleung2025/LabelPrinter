#ifndef __LTE_AT_H
#define __LTE_AT_H

#include "ch32v20x.h"

/* 中移 OneMO 系列 4G Cat.1 模组 AT 口：
 *   UART4  PC10=TX  PC11=RX  115200 8N1
 * 实际型号以 AT+CGMM 返回为准（ML370N-DL / ML307N-DL 等）。
 */

typedef struct
{
    char    model[32];      /* AT+CGMM */
    char    fw[32];         /* AT+CGMR */
    char    imei[24];       /* AT+CGSN */
    char    imsi[24];       /* AT+CIMI */
    char    ip[24];         /* AT+CGPADDR */
    uint8_t sim_ready;      /* AT+CPIN? */
    uint8_t csq;            /* AT+CSQ 第一个参数，99=未知 */
    uint8_t creg;           /* AT+CEREG? 第二个参数，1/5=已注册 */
    uint8_t attached;       /* AT+CGATT? */
} lte_info_t;

void        LTE_AT_Init(void);
uint8_t     LTE_AT_Probe(void);
uint8_t     LTE_AT_Command(const char *cmd, uint32_t timeout_ms);
const char *LTE_AT_Response(void);
uint32_t    LTE_AT_Baud(void);
uint32_t    LTE_AT_ScanBaud(void);

uint8_t     LTE_AT_ReadInfo(lte_info_t *info);
typedef struct
{
    uint16_t mcc;
    uint16_t mnc;
    uint16_t tac;
    uint32_t cid;
} lte_cell_t;

typedef struct
{
    char     longitude[16];
    char     latitude[16];
    char     address[160];
    uint16_t range;
} lte_loc_t;

uint8_t     LTE_AT_ReadCell(lte_cell_t *out);
uint8_t     LTE_AT_CellLocate(lte_loc_t *out);

typedef struct
{
    uint8_t stat;
    char    longitude[16];
    char    latitude[16];
    char    radius[12];
} lte_lbs_t;

uint8_t     LTE_AT_LbsLocate(lte_lbs_t *out);
uint8_t     LTE_AT_QueryAddress(const char *lng, const char *lat,
                                char *buf, uint16_t len);

uint8_t     LTE_AT_GetCsq(void);
uint8_t     LTE_AT_LastCsq(void);
uint8_t     LTE_AT_GetCereg(void);
uint8_t     LTE_AT_SyncTime(void);
uint8_t     LTE_AT_SetAPN(const char *apn);

uint8_t     LTE_AT_Ping(const char *host, uint32_t timeout_ms);
uint8_t     LTE_AT_TcpOpen(uint8_t id, const char *host, uint16_t port);
uint8_t     LTE_AT_TcpSend(uint8_t id, const uint8_t *data, uint16_t len);
uint8_t     LTE_AT_TcpClose(uint8_t id);

#endif /* __LTE_AT_H */
