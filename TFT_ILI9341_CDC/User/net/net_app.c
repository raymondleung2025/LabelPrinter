/********************************** (C) COPYRIGHT *******************************
* File Name          : net_app.c
* Description        : 以太网 + DHCP 应用层（WCHNET）
*******************************************************************************/
#include "net_app.h"
#include "eth_driver.h"
#include "debug.h"

#include <stdio.h>
#include <string.h>

/* WCHNET 需要的全局参数（eth_driver.c 里会用到） */
uint8_t IPAddr[4]   = {0, 0, 0, 0};
uint8_t GWIPAddr[4] = {0, 0, 0, 0};
uint8_t IPMask[4]   = {0, 0, 0, 0};
uint8_t MACAddr[6]  = {0, 0, 0, 0, 0, 0};

static volatile uint8_t s_dhcp_ok = 0;
static volatile uint8_t s_link_up = 0;
static uint8_t          s_inited  = 0;

/*********************************************************************
 * @fn      DHCP_CallBack
 *
 * @brief   DHCP 回调（在主循环上下文里被调用）
 *          arg 指向 20 字节：IP / GW / MASK / DNS1 / DNS2
 *
 * @return  1 = 已处理
 */
static uint8_t DHCP_CallBack(uint8_t status, void *arg)
{
    uint8_t *p = (uint8_t *)arg;

    if((status == 0) && (p != NULL))
    {
        memcpy(IPAddr, &p[0], 4);
        memcpy(GWIPAddr, &p[4], 4);
        memcpy(IPMask, &p[8], 4);
        s_dhcp_ok = 1;

        printf("[NET ] DHCP ok: %u.%u.%u.%u/%u.%u.%u.%u gw %u.%u.%u.%u\r\n",
               IPAddr[0], IPAddr[1], IPAddr[2], IPAddr[3],
               IPMask[0], IPMask[1], IPMask[2], IPMask[3],
               GWIPAddr[0], GWIPAddr[1], GWIPAddr[2], GWIPAddr[3]);
        return 1;
    }

    s_dhcp_ok = 0;
    printf("[NET ] DHCP fail, status=0x%02X\r\n", status);
    return 0;
}

/*********************************************************************
 * @fn      Handle_GlobalInt
 *
 * @brief   协议栈全局事件：网线插拔 / IP 冲突 / 不可达
 *
 * @return  none
 */
static void Handle_GlobalInt(void)
{
    uint8_t intstat = WCHNET_GetGlobalInt();

    if(intstat & GINT_STAT_PHY_CHANGE)
    {
        s_link_up = (WCHNET_GetPHYStatus() & PHY_LINK_SUCCESS) ? 1 : 0;
        printf("[NET ] link %s\r\n", s_link_up ? "UP" : "DOWN");
        if(!s_link_up)
        {
            s_dhcp_ok = 0;
        }
    }

    if(intstat & GINT_STAT_IP_CONFLI)
    {
        printf("[NET ] IP conflict\r\n");
    }

    if(intstat & GINT_STAT_UNREACH)
    {
        printf("[NET ] unreachable\r\n");
    }
}

uint8_t Net_Init(void)
{
    uint8_t err;

    WCHNET_GetMacAddr(MACAddr);
    printf("[NET ] MAC %02X-%02X-%02X-%02X-%02X-%02X\r\n",
           MACAddr[0], MACAddr[1], MACAddr[2], MACAddr[3], MACAddr[4], MACAddr[5]);

    WCHNET_DHCPSetHostname("CH32V208-TFT");

    err = ETH_LibInit(IPAddr, GWIPAddr, IPMask, MACAddr);
    if(err != WCHNET_ERR_SUCCESS)
    {
        printf("[NET ] ETH_LibInit failed: 0x%02X\r\n", err);
        return NET_ERR_INIT;
    }

    s_inited  = 1;
    s_link_up = (WCHNET_GetPHYStatus() & PHY_LINK_SUCCESS) ? 1 : 0;

    err = WCHNET_DHCPStart(DHCP_CallBack);
    printf("[NET ] DHCP %s\r\n", (err == WCHNET_ERR_SUCCESS) ? "started" : "start failed");

    return NET_ERR_NONE;
}

void Net_Poll(void)
{
    if(!s_inited)
    {
        return;
    }

    WCHNET_MainTask();

    if(WCHNET_QueryGlobalInt())
    {
        Handle_GlobalInt();
    }
}

void Net_RestartDhcp(void)
{
    if(!s_inited)
    {
        return;
    }
    s_dhcp_ok = 0;
    (void)WCHNET_DHCPStart(DHCP_CallBack);
    printf("[NET ] DHCP restart\r\n");
}

uint8_t Net_LinkUp(void)
{
    return s_link_up;
}

uint8_t Net_DhcpOk(void)
{
    return s_dhcp_ok;
}

uint8_t *Net_IP(void)
{
    return IPAddr;
}

uint8_t *Net_Mask(void)
{
    return IPMask;
}

uint8_t *Net_Gw(void)
{
    return GWIPAddr;
}

uint8_t *Net_Mac(void)
{
    return MACAddr;
}

void Net_FormatIP(char *buf, uint8_t *ip)
{
    sprintf(buf, "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

void Net_FormatMac(char *buf, uint8_t *mac)
{
    sprintf(buf, "%02X-%02X-%02X-%02X-%02X-%02X",
            mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}
