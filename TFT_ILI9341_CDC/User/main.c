/********************************** (C) COPYRIGHT *******************************
* File Name          : main.c
* Author             : 移植整理
* Version            : V1.2.0
* Date               : 2026/11/27
* Description        : CH32V208WBU6 + 2.4" ILI9341(竖屏 240x320) + 四键菜单
*                      + 蜂鸣器 + 电池检测，USB CDC 打印日志
*
* 接线：
*   TFT  ILI9341 240x320 / ST7796 320x480（运行期菜单切换）
*   KEY  PC1=UP  PC0=DOWN  PD4=OK  PA3=CANCEL
*   BUZZER PA2（有源蜂鸣器，高电平响）
*   W25Q128  SPI1 PA4=CS PA5=CLK PA6=DO PA7=DI
*   BAT    PC4 / ADC1_IN14（R5 20k + R9 20k 分压，中点 100nF 滤波）
*
* 串口命令（CDC）：
*   k : 蜂鸣器响一声      h : 打印帮助
*   （菜单里的方向/背光/反显/色彩等设置请用面板按键操作）
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#include "debug.h"
#include "cdc_debug.h"
#include "ili9341.h"
#include "board_io.h"
#include "w25q128.h"
#include "sys_time.h"
#include "lte_at.h"
#include "tof200f.h"
#include "label_report.h"
#include "menu.h"
#include "net_app.h"
#include "CONFIG.h"      /* BLE 协议栈配置 */
#include "HAL.h"         /* BLE HAL（WCHBLE_Init / HAL_Init） */
#include "ble_link.h"
#include "peripheral.h"

#include <stdio.h>
#include <string.h>

#define FW_VERSION          "V2.9.15"

extern volatile uint32_t g_ms_tick;

/* BLE 协议栈堆（大小见 BLE/HAL/config.h 的 BLE_MEMHEAP_SIZE） */
__attribute__((aligned(4))) uint32_t MEM_BUF[BLE_MEMHEAP_SIZE / 4];

/* 串口输入的行缓冲（SSCOM 里敲的一行透传到屏幕/手机） */
static char    s_line[48];
static uint8_t s_line_len = 0;

/*********************************************************************
 * @fn      TIM3_Init_1ms
 *
 * @brief   TIM3 产生 1ms 中断（TIM2 已让给背光 PWM，见 ili9341.c）
 *
 * @return  none
 */
static void TIM3_Init_1ms(void)
{
    TIM_TimeBaseInitTypeDef t = {0};

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);

    t.TIM_Prescaler     = (uint16_t)(SystemCoreClock / 1000000 - 1);
    t.TIM_Period        = 1000 - 1;
    t.TIM_ClockDivision = 0;
    t.TIM_CounterMode   = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM3, &t);

    TIM_ClearITPendingBit(TIM3, TIM_IT_Update);
    TIM_ITConfig(TIM3, TIM_IT_Update, ENABLE);
    NVIC_SetPriority(TIM3_IRQn, 0x80);
    NVIC_EnableIRQ(TIM3_IRQn);
    TIM_Cmd(TIM3, ENABLE);
}

/*********************************************************************
 * @fn      print_help
 *
 * @brief   串口帮助
 *
 * @return  none
 */
static void print_help(void)
{
    printf("\r\n--- keys on panel ---\r\n");
    printf("  PC1 : UP\r\n");
    printf("  PC0 : DOWN\r\n");
    printf("  PD4 : OK\r\n");
    printf("  PA3 : CANCEL\r\n");
    printf("--- CDC commands ---\r\n");
    printf("  k : buzzer\r\n");
    printf("  f : W25Q ID + fonts\r\n");
    printf("  v : firmware + panel\r\n");
    printf("  t : time (t / tYYYYMMDDHHMMSS)\r\n");
    printf("  m : 4G module info (UART4)\r\n");
    printf("  a : raw AT test\r\n");
    printf("  b : scan UART4 baud rate\r\n");
    printf("  p : ping 106.52.59.186\r\n");
    printf("  c : TCP HTTP test to weiming.ltd\r\n");
    printf("  @AT+CMD\\r : send raw AT command\\r\n");
    printf("  @LBS\\r     : run LBS locate debug\\r\n");
    printf("  @ADDR lng,lat\\r : query address debug\\r\n");
    printf("  h : this help\r\n\r\n");
}

static void print_lte_ping(void)
{
    printf("[LTE ] ping 106.52.59.186 ...\r\n");
    if(LTE_AT_Ping("106.52.59.186", 8000))
    {
        printf("[LTE ] ping OK\r\n");
    }
    else
    {
        printf("[LTE ] ping FAIL\r\n");
    }
}

static void print_lte_tcp(void)
{
    static const char req[] =
        "GET /ml307n-test.txt HTTP/1.0\r\n"
        "Host: weiming.ltd\r\n"
        "Connection: close\r\n\r\n";

    printf("[LTE ] TCP 106.52.59.186:80 ...\r\n");
    (void)LTE_AT_Command("AT+CGATT=1", 5000);

    if(!LTE_AT_TcpOpen(0, "106.52.59.186", 80))
    {
        printf("[LTE ] TCP open FAIL\r\n");
        return;
    }
    printf("[LTE ] TCP open OK\r\n");

    if(!LTE_AT_TcpSend(0, (const uint8_t *)req, (uint16_t)(sizeof(req) - 1)))
    {
        printf("[LTE ] TCP send FAIL\r\n");
        LTE_AT_TcpClose(0);
        return;
    }
    printf("[LTE ] TCP send OK\r\n");
    LTE_AT_TcpClose(0);
}

static void print_lte_at(void)
{
    uint8_t ok = LTE_AT_Command("AT", 1000);

    printf("[LTE ] AT %s  baud=%lu\r\n", ok ? "OK" : "FAIL",
           (unsigned long)LTE_AT_Baud());
    printf("[LTE ] resp: %s\r\n", LTE_AT_Response());
}

static void print_lte_scan(void)
{
    uint32_t baud = LTE_AT_ScanBaud();

    if(baud)
    {
        printf("[LTE ] AT OK at %lu bps\r\n", (unsigned long)baud);
    }
    else
    {
        printf("[LTE ] no response at any baud\r\n");
    }
}

static void print_lte_info(void)
{
    lte_info_t info;

    printf("[LTE ] probing UART4 ...\r\n");
    if(!LTE_AT_ReadInfo(&info))
    {
        printf("[LTE ] NO RESPONSE\r\n");
        return;
    }

    printf("[LTE ] model=%s  fw=%s\r\n", info.model, info.fw);
    printf("[LTE ] imei=%s  imsi=%s\r\n", info.imei, info.imsi);
    printf("[LTE ] sim=%s  csq=%u  creg=%u  attach=%u\r\n",
           info.sim_ready ? "READY" : "NO",
           (unsigned int)info.csq, (unsigned int)info.creg,
           (unsigned int)info.attached);
    printf("[LTE ] ip=%s\r\n", info.ip[0] ? info.ip : "--");
}

static uint16_t cdc_num(const char *s, uint8_t n)
{
    uint16_t v = 0;
    uint8_t  i;

    for(i = 0; i < n; i++)
    {
        if((s[i] < '0') || (s[i] > '9'))
        {
            return 0xFFFFu;
        }
        v = (uint16_t)(v * 10u + (uint16_t)(s[i] - '0'));
    }
    return v;
}

static uint8_t cdc_set_time(const char *line)
{
    uint16_t y, mo, d, h, mi, se;
    char     buf[24];

    if(strlen(line) == 1)
    {
        SYS_TIME_Format(buf, sizeof(buf));
        printf("[TIME] %s\r\n", buf);
        return 1;
    }

    if(strlen(line) != 15)
    {
        return 0;
    }

    y  = cdc_num(line + 1, 4);
    mo = cdc_num(line + 5, 2);
    d  = cdc_num(line + 7, 2);
    h  = cdc_num(line + 9, 2);
    mi = cdc_num(line + 11, 2);
    se = cdc_num(line + 13, 2);

    if(!SYS_TIME_Set(y, (uint8_t)mo, (uint8_t)d,
                     (uint8_t)h, (uint8_t)mi, (uint8_t)se))
    {
        return 0;
    }

    SYS_TIME_Format(buf, sizeof(buf));
    printf("[TIME] set %s\r\n", buf);
    return 1;
}

static void print_flash_info(void)
{
    uint32_t id = W25Q_ReadJedecID();
    uint8_t  mask = W25Q_DetectFonts();
    uint8_t  ascii_mask = W25Q_DetectAsciiFonts();
    char     buf[16];

    W25Q_FontMaskString(mask, buf, sizeof(buf));
    printf("[W25Q] JEDEC ID=%06lX %s\r\n",
           (unsigned long)id,
           W25Q_IsPresent() ? "OK" : "NOT FOUND");
    printf("[W25Q] fonts=%s\r\n", buf);

    W25Q_FontMaskString(ascii_mask, buf, sizeof(buf));
    printf("[W25Q] ascii=%s\r\n", buf);
}

static void print_version(void)
{
    printf("[SYS ] firmware %s  panel=%s\r\n",
           FW_VERSION, TFT_CurrentPanelName());
}

/*********************************************************************
 * @fn      cdc_bridge_line
 *
 * @brief   SSCOM 里输入的一整行：回显到 CDC、显示到 LCD、并透传到手机
 *
 * @param   line - 一行文本（已去掉 \r\n）
 *
 * @return  none
 */
static void cdc_debug_lte_cmd(const char *line)
{
    char       cmd[160];
    lte_lbs_t  lbs;
    lte_cell_t cell;
    lte_loc_t  loc;

    if(strncmp(line, "@CELL", 5) == 0)
    {
        memset(&cell, 0, sizeof(cell));
        memset(&loc, 0, sizeof(loc));
        if(!LTE_AT_ReadCell(&cell))
        {
            printf("[DBG ] CELL FAIL: %s\r\n", LTE_AT_Response());
            return;
        }
        printf("[DBG ] CELL mcc=%u mnc=%u tac=%u cid=%lu\r\n",
               (unsigned int)cell.mcc, (unsigned int)cell.mnc,
               (unsigned int)cell.tac, (unsigned long)cell.cid);
        if(LTE_AT_CellLocate(&loc))
        {
            printf("[DBG ] LOC %s,%s R=%u\r\n",
                   loc.longitude, loc.latitude, (unsigned int)loc.range);
            printf("[DBG ] ADDR %s\r\n", loc.address);
        }
        else
        {
            printf("[DBG ] LOC FAIL\r\n");
        }
        return;
    }

    if(strncmp(line, "@LBS", 4) == 0)
    {
        memset(&lbs, 0, sizeof(lbs));
        printf("[DBG ] LBS start...\r\n");
        if(LTE_AT_LbsLocate(&lbs))
        {
            printf("[DBG ] LBS OK stat=%u lng=%s lat=%s radius=%s\r\n",
                   (unsigned int)lbs.stat, lbs.longitude, lbs.latitude, lbs.radius);
        }
        else
        {
            printf("[DBG ] LBS FAIL stat=%u\r\n", (unsigned int)lbs.stat);
        }
        printf("[DBG ] raw: %s\r\n", LTE_AT_Response());
        return;
    }

    if(strncmp(line, "@ADDR ", 6) == 0)
    {
        char addr[160];
        char lng[24];
        char lat[24];
        const char *comma = strchr(line + 6, ',');

        memset(addr, 0, sizeof(addr));
        if(comma == 0)
        {
            printf("[DBG ] use @ADDR lng,lat\r\n");
            return;
        }
        snprintf(lng, sizeof(lng), "%.*s", (int)(comma - (line + 6)), line + 6);
        snprintf(lat, sizeof(lat), "%s", comma + 1);

        printf("[DBG ] query addr %s,%s\r\n", lng, lat);
        if(!LTE_AT_QueryAddress(lng, lat, addr, sizeof(addr)))
        {
            printf("[DBG ] addr FAIL\r\n");
        }
        printf("[DBG ] addr: %s\r\n", addr);
        return;
    }

    snprintf(cmd, sizeof(cmd), "%s", line + 1);
    printf("[DBG ] AT %s\r\n", cmd);
    if(LTE_AT_Command(cmd, 5000))
    {
        printf("[DBG ] resp: %s\r\n", LTE_AT_Response());
    }
    else
    {
        printf("[DBG ] FAIL resp: %s\r\n", LTE_AT_Response());
    }
}

static void cdc_bridge_line(const char *line)
{
    if(*line == 0)
    {
        return;
    }

    if(line[0] == '@')
    {
        cdc_debug_lte_cmd(line);
        return;
    }

    if((line[0] == 't') || (line[0] == 'T'))
    {
        if(!cdc_set_time(line))
        {
            printf("[TIME] use tYYYYMMDDHHMMSS\r\n");
        }
        return;
    }

    /* 全链路 UTF-8：输入原样使用，输出也原样发（不再做任何编码转换） */
    printf("[CDC ] %s\r\n", line);     /* 回显到串口，同时被镜像到手机"设备日志" */
    BleLink_OnLocalLine(line);          /* 屏幕显示 + 作为数据 notify 给手机 */
}

/*********************************************************************
 * @fn      main
 *
 * @brief   主程序
 *
 * @return  none
 */
int main(void)
{
    int      ci;
    uint8_t  ch;
    uint32_t t0;
    uint32_t bat_ms = 0;

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_1);
    SystemCoreClockUpdate();
    Delay_Init();
    TOF200F_Init();                     /* UART1 PA9/PA10 接 TOF200F */
    LTE_AT_Init();                      /* UART4 接 4G 模组 AT 口 */
    SYS_TIME_Init();                    /* D30 打印用动态日期时间 */
    setvbuf(stdout, NULL, _IONBF, 0);

    /* 1) USB CDC */
    CDC_Debug_Init();
    {
        uint32_t i;
        for(i = 0; (i < 300) && (CDC_IsReady() == 0); i++)
        {
            Delay_Ms(10);
        }
    }

    printf("\r\n");
    printf("=============================================\r\n");
    printf(" CH32V208WBU6  TFT MENU + KEY + BUZZER + BAT\r\n");
    printf(" firmware %s   build %s %s\r\n", FW_VERSION, __DATE__, __TIME__);
    printf("=============================================\r\n");
    printf(" SYSCLK : %u Hz\r\n", (unsigned int)SystemCoreClock);
    printf(" SPI2   : %u Hz\r\n", (unsigned int)(SystemCoreClock / 2 / 4));
    printf(" USB    : %s\r\n\r\n", CDC_IsReady() ? "enumerated" : "NOT enumerated!");

    TIM3_Init_1ms();

    /* 2) 板级外设 */
    Board_Init();
    printf("[BOARD] keys PC1=UP PC0=DOWN PD4=OK PA3=CANCEL\r\n");
    printf("[BOARD] battery: pin %u mV -> %u mV (%u%%)  div x%u/100  vref %u mV  cal x%u/1000\r\n",
           (unsigned int)Board_Battery_Pin_mV(),
           (unsigned int)Board_Battery_mV(),
           (unsigned int)Board_Battery_Percent(),
           (unsigned int)BAT_DIVIDER_MUL,
           (unsigned int)BAT_VREF_MV,
           (unsigned int)BAT_CAL_PERMILLE);

    /* W25Q128: SPI1 PA4=CS PA5=CLK PA6=DO PA7=DI */
    {
        uint32_t flash_id;
        uint8_t  font_mask;
        uint8_t  ascii_mask;
        char     font_buf[16];

        W25Q_Init();
        flash_id = W25Q_ReadJedecID();
        printf("[W25Q] JEDEC ID=%06lX %s\r\n",
               (unsigned long)flash_id,
               W25Q_IsPresent() ? "OK" : "NOT FOUND");

        font_mask = W25Q_DetectFonts();
        W25Q_FontMaskString(font_mask, font_buf, sizeof(font_buf));
        printf("[W25Q] fonts=%s\r\n", font_buf);

        ascii_mask = W25Q_DetectAsciiFonts();
        W25Q_FontMaskString(ascii_mask, font_buf, sizeof(font_buf));
        printf("[W25Q] ascii=%s\r\n", font_buf);
    }

    /* 3) 以太网 + DHCP（初始化里会做 PHY 复位，约 100ms） */
    if(Net_Init() != NET_ERR_NONE)
    {
        printf("[NET ] init failed, IP page will show 0.0.0.0\r\n");
    }

    LABEL_Init(FW_VERSION);             /* 设备心跳/打印归档上报 */

    /* 4) 屏幕 + 菜单 */
    t0 = g_ms_tick;
    printf("[TFT ] init ...\r\n");
    TFT_Init();
    printf("[TFT ] init ok, took %u ms, panel %ux%u\r\n",
           (unsigned int)(g_ms_tick - t0),
           (unsigned int)TFT_Width(), (unsigned int)TFT_Height());

    Menu_Init();

    /* 5) BLE：射频 + 协议栈 + Observer 角色（只扫描，结果直接看屏上的 BLE Scan 页） */
    WCHBLE_Init();
    HAL_Init();
    GAPRole_PeripheralInit();
    Peripheral_Init();
    BleLink_Init();
    printf("[BLE ] peripheral started: adv as \"CH32V208-BLE\"\r\n");
    printf("        svc FFE0 / write FFE1 / notify FFE4, see MENU -> BLE Link\r\n");
    printf("[MENU] ready\r\n");
    print_help();

    Buzzer_Beep(60);

    bat_ms = g_ms_tick;

    /* 4) 主循环 */
    while(1)
    {
        /* 按键扫描 + 蜂鸣器自动停止 */
        Board_Poll();
        Buzzer_Poll();

        /* BLE 协议栈事件循环：必须每圈调用，否则扫描事件不会来 */
        TMOS_SystemProcess();
        BleLink_Poll();         /* 发送待回显的 ACK */

        /* 网口协议栈（WCHNET 主任务 + 全局事件） */
        Net_Poll();

        /* TOF200F 测距轮询 */
        TOF200F_Poll();

        /* 4G 心跳 / 打印归档上报 */
        LABEL_Poll();

        /* 四键事件 -> 菜单 */
        Menu_Key(Board_GetEvents());

        /* 动态页面刷新（内部限速） */
        Menu_Tick();

        /* 串口输入：单字符命令 + 整行透传（行末 \r 或 \n 结束） */
        while((ci = CDC_GetChar()) >= 0)
        {
            ch = (uint8_t)ci;

            if((ch == '\r') || (ch == '\n'))
            {
                if(s_line_len)
                {
                    s_line[s_line_len] = '\0';
                    cdc_bridge_line(s_line);
                    s_line_len = 0;
                }
                continue;
            }

            /* 还没开始一行时，单字符命令仍然有效 */
            if((s_line_len == 0) && ((ch == 'k') || (ch == 'K')))
            {
                Buzzer_Beep(150);
                printf("[BUZ ] beep\r\n");
                continue;
            }
            if((s_line_len == 0) && ((ch == 'h') || (ch == 'H') || (ch == '?')))
            {
                print_help();
                continue;
            }
            if((s_line_len == 0) && ((ch == 'f') || (ch == 'F')))
            {
                print_flash_info();
                continue;
            }
            if((s_line_len == 0) && ((ch == 'v') || (ch == 'V')))
            {
                print_version();
                continue;
            }
            if((s_line_len == 0) && ((ch == 'm') || (ch == 'M')))
            {
                print_lte_info();
                continue;
            }
            if((s_line_len == 0) && ((ch == 'a') || (ch == 'A')))
            {
                print_lte_at();
                continue;
            }
            if((s_line_len == 0) && ((ch == 'b') || (ch == 'B')))
            {
                print_lte_scan();
                continue;
            }
            if((s_line_len == 0) && ((ch == 'p') || (ch == 'P')))
            {
                print_lte_ping();
                continue;
            }
            if((s_line_len == 0) && ((ch == 'c') || (ch == 'C')))
            {
                print_lte_tcp();
                continue;
            }


            if(s_line_len < (sizeof(s_line) - 1))
            {
                s_line[s_line_len++] = (char)ch;
            }
        }

        /* 每 5 秒打印一次状态 */
        if((g_ms_tick - bat_ms) >= 5000)
        {
            bat_ms = g_ms_tick;
            printf("[SYS ] %u mV (%u%%)  keys=0x%02X\r\n",
                   (unsigned int)Board_Battery_mV(),
                   (unsigned int)Board_Battery_Percent(),
                   (unsigned int)Board_Buttons());
        }
    }
}
