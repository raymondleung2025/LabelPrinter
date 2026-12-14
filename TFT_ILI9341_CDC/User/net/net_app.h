/********************************** (C) COPYRIGHT *******************************
* File Name          : net_app.h
* Description        : 以太网 + DHCP 应用层封装（给菜单显示 IP 用）
*
* 说明：
*   - MAC 由芯片唯一 ID 生成
*   - 上电自动发起 DHCP，拿到地址后缓存到下面几个数组里
*   - 主循环里调用 Net_Poll()（内部跑 WCHNET_MainTask）
*******************************************************************************/
#ifndef __NET_APP_H
#define __NET_APP_H

#include "ch32v20x.h"

#define NET_ERR_NONE        0x00
#define NET_ERR_INIT        0x01

uint8_t  Net_Init(void);                /* 0 = 成功 */
void     Net_Poll(void);                /* 主循环调用 */

uint8_t  Net_LinkUp(void);              /* 1 = 网线已连接 */
uint8_t  Net_DhcpOk(void);              /* 1 = 拿到 IP */
void     Net_RestartDhcp(void);

uint8_t *Net_IP(void);                  /* 4 字节，未获取时全 0 */
uint8_t *Net_Mask(void);
uint8_t *Net_Gw(void);
uint8_t *Net_Mac(void);

void     Net_FormatIP(char *buf, uint8_t *ip);      /* "192.168.1.10" */
void     Net_FormatMac(char *buf, uint8_t *mac);    /* "E0-4E-7A-1C-F9-40" */

#endif /* __NET_APP_H */
