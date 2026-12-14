#include "tof200f.h"
#include "debug.h"

extern volatile uint32_t g_ms_tick;

#define TOF_RX_RING_SIZE    64
#define TOF_FRAME_LEN       7
#define TOF_POLL_MS         100
#define TOF_AVG_MS          500
#define TOF_TIMEOUT_MS      1000

static volatile uint8_t  s_rx_ring[TOF_RX_RING_SIZE];
static volatile uint16_t s_rx_head = 0;
static volatile uint16_t s_rx_tail = 0;

static uint8_t  s_frame[TOF_FRAME_LEN];
static uint8_t  s_frame_len = 0;
static uint16_t s_distance = 0;
static uint8_t  s_valid = 0;
static uint32_t s_last_tx = 0;
static uint32_t s_last_rx = 0;
static uint32_t s_avg_tick = 0;
static uint32_t s_sum = 0;
static uint16_t s_count = 0;
static uint8_t  s_cfg_done = 0;
static uint8_t  s_cfg_retry = 0;
static uint32_t s_cfg_tick = 0;

/* Modbus-RTU 读 0x0010 距离寄存器，固定请求帧 */
static const uint8_t s_request[8] = {0x01, 0x03, 0x00, 0x10, 0x00, 0x01, 0x85, 0xCF};

/* 写 0x0005 = 0x0000：关闭连续输出 */
static const uint8_t s_cfg_no_auto[8] = {0x01, 0x06, 0x00, 0x05, 0x00, 0x00, 0x99, 0xCB};

static uint16_t tof_crc16(const uint8_t *buf, uint8_t len)
{
    uint16_t crc = 0xFFFF;
    uint8_t  i, j;

    for(i = 0; i < len; i++)
    {
        crc ^= buf[i];
        for(j = 0; j < 8; j++)
        {
            if(crc & 0x0001)
            {
                crc = (uint16_t)((crc >> 1) ^ 0xA001);
            }
            else
            {
                crc >>= 1;
            }
        }
    }
    return crc;
}

void USART1_IRQHandler(void) __attribute__((interrupt("WCH-Interrupt-fast")));

void USART1_IRQHandler(void)
{
    if(USART_GetITStatus(USART1, USART_IT_RXNE) != RESET)
    {
        uint8_t  d = (uint8_t)USART_ReceiveData(USART1);
        uint16_t next = (uint16_t)((s_rx_head + 1) % TOF_RX_RING_SIZE);

        if(next != s_rx_tail)
        {
            s_rx_ring[s_rx_head] = d;
            s_rx_head = next;
        }
        USART_ClearITPendingBit(USART1, USART_IT_RXNE);
    }
}

void TOF200F_Init(void)
{
    GPIO_InitTypeDef  gpio = {0};
    USART_InitTypeDef usart = {0};
    NVIC_InitTypeDef  nvic = {0};

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    gpio.GPIO_Pin   = GPIO_Pin_9;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    gpio.GPIO_Pin   = GPIO_Pin_10;
    gpio.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOA, &gpio);

    usart.USART_BaudRate            = 115200;
    usart.USART_WordLength          = USART_WordLength_8b;
    usart.USART_StopBits            = USART_StopBits_1;
    usart.USART_Parity              = USART_Parity_No;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART1, &usart);

    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);
    USART_Cmd(USART1, ENABLE);

    nvic.NVIC_IRQChannel                   = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = 2;
    nvic.NVIC_IRQChannelSubPriority        = 3;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);
}

static void tof_send_request(void)
{
    uint8_t i;

    for(i = 0; i < sizeof(s_request); i++)
    {
        while(USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET)
        {
        }
        USART_SendData(USART1, s_request[i]);
    }
}

static void tof_send_no_auto(void)
{
    uint8_t i;

    for(i = 0; i < sizeof(s_cfg_no_auto); i++)
    {
        while(USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET)
        {
        }
        USART_SendData(USART1, s_cfg_no_auto[i]);
    }
}

static void tof_parse_byte(uint8_t b)
{
    uint16_t crc;
    uint16_t dist;

    if((s_frame_len == 0) && (b != 0x01))
    {
        return;
    }

    s_frame[s_frame_len++] = b;
    if(s_frame_len < TOF_FRAME_LEN)
    {
        return;
    }

    s_frame_len = 0;

    if((s_frame[0] != 0x01) || (s_frame[1] != 0x03) || (s_frame[2] != 0x02))
    {
        return;
    }

    crc = tof_crc16(s_frame, 5);
    if(((uint8_t)(crc & 0xFF) != s_frame[5]) ||
       ((uint8_t)(crc >> 8) != s_frame[6]))
    {
        return;
    }

    dist = (uint16_t)(((uint16_t)s_frame[3] << 8) | s_frame[4]);
    if(dist <= 2000u)
    {
        s_sum += dist;
        s_count++;
        s_last_rx = g_ms_tick;
    }
}

void TOF200F_Poll(void)
{
    /* 上电后先写 0x0005=0，关闭模块自动连续输出；连发 3 次提高成功率 */
    if(!s_cfg_done)
    {
        if(s_cfg_retry == 0)
        {
            if(g_ms_tick < 500u)
            {
                return;
            }
            tof_send_no_auto();
            s_cfg_retry = 1;
            s_cfg_tick = g_ms_tick;
            return;
        }

        if((g_ms_tick - s_cfg_tick) >= 200u)
        {
            if(s_cfg_retry < 3)
            {
                tof_send_no_auto();
                s_cfg_retry++;
                s_cfg_tick = g_ms_tick;
                return;
            }

            s_cfg_done = 1;
            s_rx_tail = s_rx_head;      /* 丢弃配置阶段的回显/自动上报 */
            s_sum = 0;
            s_count = 0;
            s_avg_tick = g_ms_tick;
            s_last_tx = g_ms_tick;
        }
        return;
    }

    if((g_ms_tick - s_last_tx) >= TOF_POLL_MS)
    {
        s_last_tx = g_ms_tick;
        tof_send_request();
    }

    while(s_rx_tail != s_rx_head)
    {
        uint8_t b = s_rx_ring[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1) % TOF_RX_RING_SIZE);
        tof_parse_byte(b);
    }

    if((g_ms_tick - s_avg_tick) >= TOF_AVG_MS)
    {
        s_avg_tick = g_ms_tick;

        if(s_count)
        {
            s_distance = (uint16_t)(s_sum / s_count);
            s_valid = 1;
        }
        s_sum = 0;
        s_count = 0;
    }

    if(s_valid && ((g_ms_tick - s_last_rx) > TOF_TIMEOUT_MS))
    {
        s_valid = 0;
    }
}

uint8_t TOF200F_IsValid(void)
{
    return (s_valid && ((g_ms_tick - s_last_rx) <= TOF_TIMEOUT_MS)) ? 1 : 0;
}

uint8_t TOF200F_GetDistance(uint16_t *mm)
{
    if((mm == 0) || !TOF200F_IsValid())
    {
        return 0;
    }
    *mm = s_distance;
    return 1;
}
