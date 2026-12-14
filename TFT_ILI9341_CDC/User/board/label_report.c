#include "label_report.h"
#include "label_report_cfg.h"
#include "lte_at.h"
#include "board_io.h"
#include "net_app.h"

#include <stdio.h>
#include <string.h>

extern volatile uint32_t g_ms_tick;

#define LABEL_SERVER_IP     "106.52.59.186"
#define LABEL_SERVER_PORT   80
#define LABEL_API_TOKEN     LABEL_REPORT_API_TOKEN
#define LABEL_HB_MS         60000u

static char     s_device_id[24] = "LP-UNKNOWN";
static char     s_fw[20] = "";
static uint32_t s_last_hb = 0;
static uint32_t s_last_sync = 0;
static uint8_t  s_busy = 0;
static uint8_t  s_pending_print = 0;
static uint16_t s_print_count = 0;
static char     s_print_title[80] = "";
static char     s_print_content[768] = "";

static void json_escape(const char *in, char *out, uint16_t outlen)
{
    uint16_t n = 0;

    while(*in && (n + 2 < outlen))
    {
        unsigned char c = (unsigned char)*in++;

        if((c == '"') || (c == '\\'))
        {
            out[n++] = '\\';
            out[n++] = (char)c;
        }
        else if(c == '\n')
        {
            out[n++] = '\\';
            out[n++] = 'n';
        }
        else if(c == '\r')
        {
            out[n++] = '\\';
            out[n++] = 'r';
        }
        else if(c == '\t')
        {
            out[n++] = '\\';
            out[n++] = 't';
        }
        else if(c < 0x20)
        {
            out[n++] = ' ';
        }
        else
        {
            out[n++] = (char)c;
        }
    }
    out[n] = '\0';
}

static uint8_t label_http_post(const char *path, const char *json)
{
    char req[1600];
    int  n;
    uint8_t ok;

    n = snprintf(req, sizeof(req),
                 "POST %s HTTP/1.0\r\n"
                 "Host: weiming.ltd\r\n"
                 "X-Device-Token: %s\r\n"
                 "Content-Type: application/json\r\n"
                 "Content-Length: %u\r\n"
                 "Connection: close\r\n\r\n"
                 "%s",
                 path, LABEL_API_TOKEN,
                 (unsigned int)strlen(json), json);
    if((n <= 0) || (n >= (int)sizeof(req)))
    {
        return 0;
    }

    (void)LTE_AT_Command("AT+CGATT=1", 3000);

    if(!LTE_AT_TcpOpen(0, LABEL_SERVER_IP, LABEL_SERVER_PORT))
    {
        return 0;
    }

    ok = LTE_AT_TcpSend(0, (const uint8_t *)req, (uint16_t)n);
    (void)LTE_AT_TcpClose(0);
    return ok;
}

void LABEL_Init(const char *fw_version)
{
    uint8_t *mac = Net_Mac();

    if((mac != 0) && ((mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]) != 0))
    {
        snprintf(s_device_id, sizeof(s_device_id), "LP-%02X%02X%02X",
                 mac[3], mac[4], mac[5]);
    }

    if(fw_version != 0)
    {
        strncpy(s_fw, fw_version, sizeof(s_fw) - 1);
        s_fw[sizeof(s_fw) - 1] = '\0';
    }

    s_last_hb = 0;
    s_last_sync = 0;
    s_pending_print = 0;
    s_print_count = 0;
}

void LABEL_ReportPrint(const char *title, const char *content)
{
    if(content == 0)
    {
        return;
    }

    if(title != 0)
    {
        strncpy(s_print_title, title, sizeof(s_print_title) - 1);
        s_print_title[sizeof(s_print_title) - 1] = '\0';
    }
    else
    {
        s_print_title[0] = '\0';
    }

    strncpy(s_print_content, content, sizeof(s_print_content) - 1);
    s_print_content[sizeof(s_print_content) - 1] = '\0';
    s_print_count++;
    s_pending_print = 1;
}

static void label_send_heartbeat(void)
{
    char json[640];
    uint8_t csq = LTE_AT_GetCsq();
    uint8_t creg = LTE_AT_GetCereg();

    snprintf(json, sizeof(json),
             "{\"device_id\":\"%s\",\"name\":\"网络标签打印机\","
             "\"model\":\"ML307N\",\"fw\":\"%s\","
             "\"battery_mv\":%u,\"battery_pct\":%u,"
             "\"csq\":%u,\"creg\":%u,\"uptime\":%lu,\"print_count\":%u}",
             s_device_id, s_fw,
             (unsigned int)Board_Battery_mV(),
             (unsigned int)Board_Battery_Percent(),
             (unsigned int)csq, (unsigned int)creg,
             (unsigned long)(g_ms_tick / 1000u),
             (unsigned int)s_print_count);

    (void)label_http_post("/label-printer/api/heartbeat.php", json);
}

static void label_send_print(void)
{
    char title[160];
    char content[900];
    char json[1200];

    json_escape(s_print_title, title, sizeof(title));
    json_escape(s_print_content, content, sizeof(content));

    snprintf(json, sizeof(json),
             "{\"device_id\":\"%s\",\"title\":\"%s\","
             "\"content\":\"%s\",\"bytes\":%u}",
             s_device_id, title, content,
             (unsigned int)strlen(s_print_content));

    (void)label_http_post("/label-printer/api/print.php", json);
}

void LABEL_Poll(void)
{
    if(s_busy)
    {
        return;
    }

    if(s_pending_print)
    {
        s_busy = 1;
        label_send_print();
        s_pending_print = 0;
        s_busy = 0;
        return;
    }

    /* 4G 网络校时：开机 8 秒后一次，之后每 6 小时一次 */
    if((s_last_sync == 0 && g_ms_tick >= 8000u) ||
       (s_last_sync != 0 && (g_ms_tick - s_last_sync) >= (6u * 3600u * 1000u)))
    {
        s_last_sync = g_ms_tick;
        (void)LTE_AT_SyncTime();
        (void)LTE_AT_GetCsq();          /* 刷新顶部信号格缓存 */
    }

    if((s_last_hb == 0 && g_ms_tick >= 10000u) ||
       (s_last_hb != 0 && (g_ms_tick - s_last_hb) >= LABEL_HB_MS))
    {
        s_last_hb = g_ms_tick;
        s_busy = 1;
        label_send_heartbeat();
        s_busy = 0;
    }
}
