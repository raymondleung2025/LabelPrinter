#include "lte_at.h"
#include "sys_time.h"
#include "debug.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LTE_RX_RING_SIZE    512
#define LTE_RESP_MAX        512

static volatile uint8_t  s_rx_ring[LTE_RX_RING_SIZE];
static volatile uint16_t s_rx_head = 0;
static volatile uint16_t s_rx_tail = 0;
static char              s_resp[LTE_RESP_MAX];
static uint16_t          s_resp_len = 0;
static uint8_t           s_csq_cache = 99;
static uint8_t           s_ready = 0;
static uint32_t          s_baud = 115200;

/*********************************************************************
 * UART4 接收中断：PC10=TX, PC11=RX
 *********************************************************************/
void UART4_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));

void UART4_IRQHandler(void)
{
    if(USART_GetITStatus(UART4, USART_IT_RXNE) != RESET)
    {
        uint8_t  d = (uint8_t)USART_ReceiveData(UART4);
        uint16_t next = (uint16_t)((s_rx_head + 1) % LTE_RX_RING_SIZE);

        if(next != s_rx_tail)
        {
            s_rx_ring[s_rx_head] = d;
            s_rx_head = next;
        }
        USART_ClearITPendingBit(UART4, USART_IT_RXNE);
    }
}

void LTE_AT_Init(void)
{
    GPIO_InitTypeDef  gpio = {0};
    USART_InitTypeDef usart = {0};
    NVIC_InitTypeDef  nvic = {0};

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_UART4, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC | RCC_APB2Periph_AFIO, ENABLE);

    gpio.GPIO_Pin   = GPIO_Pin_10;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOC, &gpio);

    gpio.GPIO_Pin   = GPIO_Pin_11;
    gpio.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOC, &gpio);

    usart.USART_BaudRate            = 115200;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(UART4, &usart);

    USART_ITConfig(UART4, USART_IT_RXNE, ENABLE);
    USART_Cmd(UART4, ENABLE);

    nvic.NVIC_IRQChannel                   = UART4_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 2;
    nvic.NVIC_IRQChannelSubPriority        = 2;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    s_ready = 1;
}

static void lte_set_baud(uint32_t baud)
{
    USART_InitTypeDef usart = {0};

    usart.USART_BaudRate            = baud;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(UART4, &usart);
    USART_Cmd(UART4, ENABLE);
    s_baud = baud;
}

static int lte_pop(void)
{
    if(s_rx_tail == s_rx_head)
    {
        return -1;
    }
    {
        uint8_t d = s_rx_ring[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1) % LTE_RX_RING_SIZE);
        return (int)d;
    }
}

static void lte_flush(void)
{
    s_rx_tail = s_rx_head;
    s_resp_len = 0;
    s_resp[0] = '\0';
}

static void lte_append(char c)
{
    if(s_resp_len >= (LTE_RESP_MAX - 1))
    {
        s_resp_len = 0;
        s_resp[0] = '\0';
    }
    s_resp[s_resp_len++] = c;
    s_resp[s_resp_len] = '\0';
}

static void lte_send_raw(const uint8_t *buf, uint16_t len)
{
    uint16_t i;

    if((s_ready == 0) || (buf == 0))
    {
        return;
    }
    for(i = 0; i < len; i++)
    {
        while(USART_GetFlagStatus(UART4, USART_FLAG_TXE) == RESET)
        {
        }
        USART_SendData(UART4, buf[i]);
    }
}

static void lte_collect(void)
{
    int c;

    while((c = lte_pop()) >= 0)
    {
        lte_append((char)c);
    }
}

static uint8_t lte_wait_for(const char *token, uint32_t timeout_ms)
{
    uint32_t i;

    for(i = 0; i < timeout_ms; i++)
    {
        lte_collect();
        if(strstr(s_resp, token) != 0)
        {
            return 1;
        }
        Delay_Ms(1);
    }
    return 0;
}

const char *LTE_AT_Response(void)
{
    return s_resp;
}

uint8_t LTE_AT_Command(const char *cmd, uint32_t timeout_ms)
{
    char     line[160];
    uint16_t len;
    uint32_t i;

    if((s_ready == 0) || (cmd == 0))
    {
        return 0;
    }

    len = (uint16_t)strlen(cmd);
    if(len > (sizeof(line) - 3))
    {
        len = (uint16_t)(sizeof(line) - 3);
    }
    memcpy(line, cmd, len);
    line[len++] = '\r';
    line[len++] = '\n';
    line[len]   = '\0';

    lte_flush();
    lte_send_raw((const uint8_t *)line, len);

    for(i = 0; i < timeout_ms; i++)
    {
        lte_collect();

        if((strstr(s_resp, "ERROR") != 0) || (strstr(s_resp, "+CME ERROR") != 0))
        {
            return 0;
        }
        if(strstr(s_resp, "OK") != 0)
        {
            return 1;
        }
        Delay_Ms(1);
    }
    return 0;
}

uint8_t LTE_AT_Probe(void)
{
    uint8_t i;

    for(i = 0; i < 5; i++)
    {
        if(LTE_AT_Command("AT", 400))
        {
            Delay_Ms(50);
            (void)LTE_AT_Command("ATE0", 500);   /* 回显关闭失败不影响后续查询 */
            return 1;
        }
        Delay_Ms(200);
    }
    return 0;
}

uint32_t LTE_AT_Baud(void)
{
    return s_baud;
}

uint32_t LTE_AT_ScanBaud(void)
{
    static const uint32_t bauds[] = {115200, 9600, 38400, 57600, 230400, 460800, 921600};
    uint8_t i;

    for(i = 0; i < sizeof(bauds) / sizeof(bauds[0]); i++)
    {
        lte_set_baud(bauds[i]);
        lte_flush();
        lte_send_raw((const uint8_t *)"AT\r\n", 4);

        if(lte_wait_for("OK", 600))
        {
            return bauds[i];
        }
    }

    lte_set_baud(115200);
    return 0;
}

static void lte_copy_first_line(char *out, uint8_t outlen)
{
    const char *p = s_resp;
    uint8_t n = 0;

    if((out == 0) || (outlen == 0))
    {
        return;
    }
    out[0] = '\0';

    while((*p == '\r') || (*p == '\n'))
    {
        p++;
    }
    while(*p && (*p != '\r') && (*p != '\n') && (n < (uint8_t)(outlen - 1)))
    {
        out[n++] = *p++;
    }
    out[n] = '\0';

    if(strcmp(out, "OK") == 0)
    {
        out[0] = '\0';
    }
}

static void lte_copy_after(const char *prefix, char *out, uint8_t outlen)
{
    const char *p;
    uint8_t n = 0;

    if((out == 0) || (outlen == 0))
    {
        return;
    }
    out[0] = '\0';

    p = strstr(s_resp, prefix);
    if(p == 0)
    {
        return;
    }
    p += strlen(prefix);
    while((*p == ' ') || (*p == '\t') || (*p == '"'))
    {
        p++;
    }
    while(*p && (n < (uint8_t)(outlen - 1)) &&
          (*p != '\r') && (*p != '\n') && (*p != '"') && (*p != ','))
    {
        out[n++] = *p++;
    }
    out[n] = '\0';
}

static void lte_copy_quoted(char *out, uint8_t outlen)
{
    const char *p = strchr(s_resp, '"');
    uint8_t n = 0;

    if((p == 0) || (out == 0) || (outlen == 0))
    {
        return;
    }
    p++;
    while(*p && (*p != '"') && (n < (uint8_t)(outlen - 1)))
    {
        out[n++] = *p++;
    }
    out[n] = '\0';
}

static void lte_copy_digits(char *out, uint8_t outlen)
{
    const char *p = s_resp;
    uint8_t n = 0;

    if((out == 0) || (outlen == 0))
    {
        return;
    }
    out[0] = '\0';

    while(*p)
    {
        if((*p >= '0') && (*p <= '9'))
        {
            n = 0;
            while((*p >= '0') && (*p <= '9') && (n < (uint8_t)(outlen - 1)))
            {
                out[n++] = *p++;
            }
            out[n] = '\0';
            if(n >= 10)
            {
                return;
            }
        }
        else
        {
            p++;
        }
    }
    out[0] = '\0';
}

static uint8_t lte_parse_two_uint(const char *prefix, uint8_t *a, uint8_t *b)
{
    const char *p = strstr(s_resp, prefix);
    char       *end = 0;

    if(p == 0)
    {
        return 0;
    }
    p += strlen(prefix);
    *a = (uint8_t)strtoul(p, &end, 10);
    p = end;
    while((*p == ' ') || (*p == ','))
    {
        p++;
    }
    *b = (uint8_t)strtoul(p, &end, 10);
    return 1;
}

uint8_t LTE_AT_ReadInfo(lte_info_t *info)
{
    uint8_t a, b;

    if(info == 0)
    {
        return 0;
    }
    memset(info, 0, sizeof(*info));
    info->csq = 99;

    if(!LTE_AT_Probe())
    {
        return 0;
    }

    if(LTE_AT_Command("AT+CGMM", 1000))
    {
        lte_copy_first_line(info->model, sizeof(info->model));
    }
    if(LTE_AT_Command("AT+CGMR", 1000))
    {
        lte_copy_first_line(info->fw, sizeof(info->fw));
        if(strncmp(info->fw, "Revision:", 9) == 0)
        {
            memmove(info->fw, info->fw + 9, strlen(info->fw + 9) + 1);
        }
    }
    if(LTE_AT_Command("AT+CGSN=1", 1000))
    {
        lte_copy_after("+CGSN:", info->imei, sizeof(info->imei));
        if(info->imei[0] == 0)
        {
            lte_copy_digits(info->imei, sizeof(info->imei));
        }
    }
    if(LTE_AT_Command("AT+CIMI", 1500))
    {
        lte_copy_digits(info->imsi, sizeof(info->imsi));
    }

    if(LTE_AT_Command("AT+CPIN?", 1000))
    {
        info->sim_ready = (strstr(s_resp, "READY") != 0) ? 1 : 0;
    }
    if(LTE_AT_Command("AT+CSQ", 1000) && lte_parse_two_uint("+CSQ:", &a, &b))
    {
        info->csq = a;
    }
    if(LTE_AT_Command("AT+CEREG?", 1500) && lte_parse_two_uint("+CEREG:", &a, &b))
    {
        info->creg = b;
    }
    if(LTE_AT_Command("AT+CGATT?", 1500) && lte_parse_two_uint("+CGATT:", &a, &b))
    {
        info->attached = b;
    }

    if(LTE_AT_Command("AT+CGPADDR=1", 1500))
    {
        lte_copy_quoted(info->ip, sizeof(info->ip));
    }

    return (info->model[0] != 0 || info->imei[0] != 0) ? 1 : 0;
}

uint8_t LTE_AT_GetCsq(void)
{
    uint8_t a = 99, b = 99;

    if(LTE_AT_Command("AT+CSQ", 1000) && lte_parse_two_uint("+CSQ:", &a, &b))
    {
        s_csq_cache = a;
        return a;
    }
    s_csq_cache = 99;
    return 99;
}

uint8_t LTE_AT_LastCsq(void)
{
    return s_csq_cache;
}

uint8_t LTE_AT_GetCereg(void)
{
    uint8_t a = 0, b = 0;

    if(LTE_AT_Command("AT+CEREG?", 1500) && lte_parse_two_uint("+CEREG:", &a, &b))
    {
        return b;
    }
    return 0;
}

static uint8_t lte_days_in_month(uint16_t year, uint8_t month)
{
    static const uint8_t days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

    if((month < 1) || (month > 12))
    {
        return 0;
    }
    if((month == 2) &&
       (((year % 4 == 0) && (year % 100 != 0)) || (year % 400 == 0)))
    {
        return 29;
    }
    return days[month - 1];
}

uint8_t LTE_AT_SyncTime(void)
{
    const char *p;
    int yy, mo, dd, hh, mi, ss;
    uint16_t year;
    uint8_t  month, day, hour;

    if(!LTE_AT_Command("AT+CCLK?", 1500))
    {
        return 0;
    }

    p = strstr(s_resp, "+CCLK:");
    if(p == 0)
    {
        return 0;
    }

    if(sscanf(p, "+CCLK: \"%d/%d/%d,%d:%d:%d", &yy, &mo, &dd, &hh, &mi, &ss) == 6)
    {
        if((yy >= 0) && (yy <= 99) && (mo >= 1) && (mo <= 12) &&
           (dd >= 1) && (dd <= 31) && (hh >= 0) && (hh <= 23) &&
           (mi >= 0) && (mi <= 59) && (ss >= 0) && (ss <= 59))
        {
            /* ML307N 的 CCLK 为 UTC；中国区换算为 UTC+8 */
            year = (uint16_t)(2000 + yy);
            month = (uint8_t)mo;
            day = (uint8_t)dd;
            hour = (uint8_t)(hh + 8);

            while(hour >= 24)
            {
                hour = (uint8_t)(hour - 24);
                day++;
                if(day > lte_days_in_month(year, month))
                {
                    day = 1;
                    month++;
                    if(month > 12)
                    {
                        month = 1;
                        year++;
                    }
                }
            }

            return SYS_TIME_Set(year, month, day, hour, (uint8_t)mi, (uint8_t)ss);
        }
    }
    return 0;
}

uint8_t LTE_AT_SetAPN(const char *apn)
{
    char cmd[96];

    if((apn == 0) || (*apn == 0))
    {
        apn = "CMNET";
    }

    snprintf(cmd, sizeof(cmd), "AT+CGDCONT=1,\"IP\",\"%s\"", apn);
    if(!LTE_AT_Command(cmd, 1000))
    {
        return 0;
    }
    return LTE_AT_Command("AT+CGACT=1,1", 5000);
}

uint8_t LTE_AT_Ping(const char *host, uint32_t timeout_ms)
{
    char cmd[96];

    if((host == 0) || (*host == 0))
    {
        return 0;
    }

    snprintf(cmd, sizeof(cmd), "AT+MPING=\"%s\",30,1", host);
    lte_flush();
    lte_send_raw((const uint8_t *)cmd, (uint16_t)strlen(cmd));
    lte_send_raw((const uint8_t *)"\r\n", 2);

    if(!lte_wait_for("OK", 1200))
    {
        return 0;
    }
    if(!lte_wait_for("+MPING:", timeout_ms))
    {
        return 0;
    }
    return (strstr(s_resp, "+MPING: 3") == 0) ? 1 : 0;
}

/* 旧版 AT+MLBSLOC 使用的智能硬件定位 Key，占位值，公开仓库不保存真实 Key */
#define LTE_LBS_APIKEY      "YOUR_AMAP_LBS_KEY"
#define LTE_LBS_TIMEOUT     15000u
#define LTE_LBS_SERVER_IP   "106.52.59.186"

static uint8_t lbs_locate_once(uint8_t method, lte_lbs_t *out)
{
    char cmd[128];
    char line[160];
    uint16_t len;
    uint32_t i;
    int stat = 0;

    (void)LTE_AT_Command("AT+MPSRAT=\"LTE\"", 2000);
    (void)LTE_AT_Command("AT+CGATT=1", 3000);

    snprintf(cmd, sizeof(cmd), "AT+MLBSCFG=\"method\",%u", (unsigned int)method);
    if(!LTE_AT_Command(cmd, 2000))
    {
        return 0;
    }

    snprintf(cmd, sizeof(cmd), "AT+MLBSCFG=\"apikey\",\"%s\"", LTE_LBS_APIKEY);
    if(!LTE_AT_Command(cmd, 2000))
    {
        return 0;
    }

    (void)LTE_AT_Command("AT+MLBSCFG=\"signen\",0", 2000);
    (void)LTE_AT_Command("AT+MLBSCFG=\"nearbtsen\",1", 2000);
    (void)LTE_AT_Command("AT+MLBSCFG=\"precision\",8", 2000);

    len = (uint16_t)strlen("AT+MLBSLOC");
    memcpy(line, "AT+MLBSLOC", len);
    line[len++] = '\r';
    line[len++] = '\n';
    line[len] = '\0';

    lte_flush();
    lte_send_raw((const uint8_t *)line, len);

    for(i = 0; i < LTE_LBS_TIMEOUT; i++)
    {
        const char *p;

        lte_collect();
        p = strstr(s_resp, "+MLBSLOC:");
        if(p != 0)
        {
            memset(out, 0, sizeof(*out));
            if(sscanf(p, "+MLBSLOC: %d", &stat) >= 1)
            {
                out->stat = (uint8_t)stat;
            }
            if(sscanf(p, "+MLBSLOC: %d, %15[^,], %15[^,], %11[^,]",
                      &stat, out->longitude, out->latitude, out->radius) >= 3)
            {
                out->stat = (uint8_t)stat;
                printf("[LBS ] method=%u raw: %s\r\n",
                       (unsigned int)method, s_resp);
                return (stat == 100) ? 1 : 0;
            }
            printf("[LBS ] method=%u parse fail: %s\r\n",
                   (unsigned int)method, s_resp);
            return 0;
        }
        if(strstr(s_resp, "ERROR") != 0)
        {
            return 0;
        }
        Delay_Ms(1);
    }
    printf("[LBS ] method=%u timeout: %s\r\n", (unsigned int)method, s_resp);
    return 0;
}

uint8_t LTE_AT_LbsLocate(lte_lbs_t *out)
{
    if(out == 0)
    {
        return 0;
    }
    if(lbs_locate_once(10, out))
    {
        return 1;
    }
    return lbs_locate_once(11, out);
}

static uint8_t lte_miprd(uint8_t id, uint16_t read_len, uint32_t timeout_ms)
{
    char     cmd[48];
    uint16_t n;
    uint32_t i;

    snprintf(cmd, sizeof(cmd), "AT+MIPRD=%u,%u",
             (unsigned int)id, (unsigned int)read_len);
    n = (uint16_t)strlen(cmd);

    lte_flush();
    lte_send_raw((const uint8_t *)cmd, n);
    lte_send_raw((const uint8_t *)"\r\n", 2);

    for(i = 0; i < timeout_ms; i++)
    {
        lte_collect();
        if(strstr(s_resp, "+MIPRD:") != 0)
        {
            return 1;
        }
        if(strstr(s_resp, "ERROR") != 0)
        {
            return 0;
        }
        Delay_Ms(1);
    }
    return 0;
}

uint8_t LTE_AT_QueryAddress(const char *lng, const char *lat,
                            char *buf, uint16_t len)
{
    char body[160];
    char req[320];
    const char *p;
    const char *q;
    uint16_t body_len;
    uint16_t req_len;
    uint16_t copy_len;
    uint8_t i;

    if((lng == 0) || (lat == 0) || (buf == 0) || (len < 2))
    {
        return 0;
    }
    buf[0] = '\0';

    snprintf(body, sizeof(body), "lng=%s&lat=%s", lng, lat);
    body_len = (uint16_t)strlen(body);
    req_len = (uint16_t)snprintf(req, sizeof(req),
        "POST /lbs2addr HTTP/1.1\r\n"
        "Host: weiming.ltd\r\n"
        "User-Agent: CH32V208\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\n"
        "Content-Length: %u\r\n"
        "Connection: close\r\n"
        "\r\n%s",
        (unsigned int)body_len, body);

    if(!LTE_AT_TcpOpen(3, LTE_LBS_SERVER_IP, 80))
    {
        printf("[HTTP ] TCP open fail\r\n");
        return 0;
    }
    if(!LTE_AT_TcpSend(3, (const uint8_t *)req, req_len))
    {
        printf("[HTTP ] TCP send fail: %s\r\n", s_resp);
        (void)LTE_AT_TcpClose(3);
        return 0;
    }

    for(i = 0; i < 4; i++)
    {
        if(lte_miprd(3, 2048, 3000))
        {
            p = strstr(s_resp, "\"address\":\"");
            if(p != 0)
            {
                p += 10;
                q = strchr(p, '"');
                if(q != 0)
                {
                    copy_len = (uint16_t)(q - p);
                    if(copy_len > (uint16_t)(len - 1))
                    {
                        copy_len = (uint16_t)(len - 1);
                    }
                    memcpy(buf, p, copy_len);
                    buf[copy_len] = '\0';
                    break;
                }
            }
        }
        Delay_Ms(500);
    }

    (void)LTE_AT_TcpClose(3);
    if(buf[0] == '\0')
    {
        printf("[HTTP ] no address raw: %s\r\n", s_resp);
        return 0;
    }
    return 1;
}

uint8_t LTE_AT_ReadCell(lte_cell_t *out)
{
    const char *p;
    char tacstr[16];
    char cidstr[16];
    int mcc = 0;
    int mnc = 0;

    if(out == 0)
    {
        return 0;
    }
    memset(out, 0, sizeof(*out));

    {
        uint8_t ok = LTE_AT_Command("AT+CEREG=2", 1000);
        printf("[CELL ] cereg2=%u resp=%s\r\n", (unsigned int)ok, s_resp);
    }
    if(!LTE_AT_Command("AT+CEREG?", 2000))
    {
        printf("[CELL ] cereg? fail resp=%s\r\n", s_resp);
        return 0;
    }
    p = strstr(s_resp, "+CEREG:");
    if(p == 0)
    {
        printf("[CELL ] cereg? no data resp=%s\r\n", s_resp);
        return 0;
    }

    tacstr[0] = '\0';
    cidstr[0] = '\0';
    if(sscanf(p, "+CEREG: %*d, %*d, \"%15[^\"]\", \"%15[^\"]\"",
              tacstr, cidstr) < 2)
    {
        printf("[CELL ] cereg parse fail resp=%s\r\n", s_resp);
        return 0;
    }

    out->tac = (uint16_t)strtoul(tacstr, 0, 16);
    out->cid = (uint32_t)strtoul(cidstr, 0, 16);

    if(!LTE_AT_Command("AT+MUESTATS=\"cell\"", 2500))
    {
        printf("[CELL ] muestats fail resp=%s\r\n", s_resp);
        return 0;
    }
    p = strstr(s_resp, "+MUESTATS: \"scell\"");
    if(p == 0)
    {
        printf("[CELL ] muestats no scell resp=%s\r\n", s_resp);
        return 0;
    }
    if(sscanf(p, "+MUESTATS: \"scell\", %*d, %d, %d", &mcc, &mnc) < 2)
    {
        printf("[CELL ] muestats parse fail resp=%s\r\n", s_resp);
        return 0;
    }

    out->mcc = (uint16_t)mcc;
    out->mnc = (uint16_t)mnc;
    return (out->mcc != 0 && out->tac != 0 && out->cid != 0) ? 1 : 0;
}

static void lte_copy_json_number(const char *key, char *buf, uint16_t len)
{
    const char *p = strstr(s_resp, key);
    const char *q;
    uint16_t n = 0;

    buf[0] = '\0';
    if(p == 0)
    {
        return;
    }
    p += strlen(key);
    q = p;
    while(*q && *q != ',' && *q != '}' && *q != '"' &&
          (uint16_t)(n + 1) < len)
    {
        buf[n++] = *q++;
    }
    buf[n] = '\0';
}

static void lte_copy_json_string(const char *key, char *buf, uint16_t len)
{
    const char *p = strstr(s_resp, key);
    const char *q;
    uint16_t n = 0;

    buf[0] = '\0';
    if(p == 0)
    {
        return;
    }
    p += strlen(key);
    if(*p != '"')
    {
        return;
    }
    p++;
    q = p;
    while(*q && *q != '"' && (uint16_t)(n + 1) < len)
    {
        buf[n++] = *q++;
    }
    buf[n] = '\0';
}

static uint8_t lte_http_post_cell(const char *body)
{
    char cmd[256];
    uint32_t i;

    (void)LTE_AT_Command("AT+MHTTPDEL=0", 800);

    if(!LTE_AT_Command("AT+MHTTPCREATE=\"http://106.52.59.186:80\"", 4000))
    {
        printf("[HTTP ] MHTTPCREATE FAIL\r\n");
        return 0;
    }
    if(!LTE_AT_Command("AT+MHTTPCFG=\"header\",0,\"Content-Type: application/x-www-form-urlencoded\"", 1500))
    {
        printf("[HTTP ] MHTTPCFG FAIL\r\n");
        (void)LTE_AT_Command("AT+MHTTPDEL=0", 800);
        return 0;
    }

    snprintf(cmd, sizeof(cmd), "AT+MHTTPCONTENT=0,0,0,\"%s\"", body);
    if(!LTE_AT_Command(cmd, 2000))
    {
        printf("[HTTP ] MHTTPCONTENT FAIL\r\n");
        (void)LTE_AT_Command("AT+MHTTPDEL=0", 800);
        return 0;
    }

    snprintf(cmd, sizeof(cmd), "AT+MHTTPREQUEST=0,2,0,\"/cell2addr\"");
    lte_flush();
    lte_send_raw((const uint8_t *)cmd, (uint16_t)strlen(cmd));
    lte_send_raw((const uint8_t *)"\r\n", 2);

    for(i = 0; i < 15000; i++)
    {
        lte_collect();
        if(strstr(s_resp, "+MHTTPURC: \"content\"") != 0)
        {
            return 1;
        }
        if(strstr(s_resp, "ERROR") != 0)
        {
            printf("[HTTP ] MHTTPREQUEST ERROR: %s\r\n", s_resp);
            (void)LTE_AT_Command("AT+MHTTPDEL=0", 800);
            return 0;
        }
        Delay_Ms(1);
    }

    printf("[HTTP ] MHTTPREQUEST timeout: %s\r\n", s_resp);
    (void)LTE_AT_Command("AT+MHTTPDEL=0", 800);
    return 0;
}

uint8_t LTE_AT_CellLocate(lte_loc_t *out)
{
    lte_cell_t cell;
    char body[160];

    if(out == 0)
    {
        return 0;
    }
    memset(out, 0, sizeof(*out));

    if(!LTE_AT_ReadCell(&cell))
    {
        printf("[CELL ] read cell FAIL: %s\r\n", s_resp);
        return 0;
    }
    printf("[CELL ] mcc=%u mnc=%u tac=%u cid=%lu\r\n",
           (unsigned int)cell.mcc, (unsigned int)cell.mnc,
           (unsigned int)cell.tac, (unsigned long)cell.cid);

    snprintf(body, sizeof(body), "mcc=%u&mnc=%u&tac=%u&cid=%lu",
             (unsigned int)cell.mcc, (unsigned int)cell.mnc,
             (unsigned int)cell.tac, (unsigned long)cell.cid);
    if(!lte_http_post_cell(body))
    {
        printf("[CELL ] HTTP post FAIL\r\n");
        return 0;
    }

    if(strstr(s_resp, "\"lng\":") != 0)
    {
        char rangebuf[16];

        lte_copy_json_number("\"lng\":", out->longitude, sizeof(out->longitude));
        lte_copy_json_number("\"lat\":", out->latitude, sizeof(out->latitude));
        lte_copy_json_string("\"address\":", out->address, sizeof(out->address));
        lte_copy_json_number("\"range\":", rangebuf, sizeof(rangebuf));
        out->range = (uint16_t)atoi(rangebuf);
    }
    if(out->longitude[0] == '\0')
    {
        printf("[CELL ] no location raw: %s\r\n", s_resp);
        return 0;
    }
    return 1;
}

uint8_t LTE_AT_TcpOpen(uint8_t id, const char *host, uint16_t port)
{
    char cmd[160];
    char token[24];

    if((host == 0) || (*host == 0))
    {
        return 0;
    }

    snprintf(cmd, sizeof(cmd), "AT+MIPCLOSE=%u", (unsigned int)id);
    (void)LTE_AT_Command(cmd, 800);

    snprintf(cmd, sizeof(cmd), "AT+MIPOPEN=%u,\"TCP\",\"%s\",%u",
             (unsigned int)id, host, (unsigned int)port);
    if(!LTE_AT_Command(cmd, 12000))
    {
        return 0;
    }

    snprintf(token, sizeof(token), "+MIPOPEN: %u,0", (unsigned int)id);
    return lte_wait_for(token, 3000);
}

uint8_t LTE_AT_TcpSend(uint8_t id, const uint8_t *data, uint16_t len)
{
    char    cmd[48];
    uint8_t ok;

    if((data == 0) || (len == 0))
    {
        return 0;
    }

    snprintf(cmd, sizeof(cmd), "AT+MIPSEND=%u,%u", (unsigned int)id, (unsigned int)len);
    lte_flush();
    lte_send_raw((const uint8_t *)cmd, (uint16_t)strlen(cmd));
    lte_send_raw((const uint8_t *)"\r\n", 2);

    if(!lte_wait_for(">", 2000))
    {
        return 0;
    }

    lte_send_raw(data, len);
    ok = lte_wait_for("OK", 3000);
    return ok;
}

uint8_t LTE_AT_TcpClose(uint8_t id)
{
    char cmd[48];

    snprintf(cmd, sizeof(cmd), "AT+MIPCLOSE=%u", (unsigned int)id);
    return LTE_AT_Command(cmd, 1000);
}
