/********************************** (C) COPYRIGHT  *******************************
 * File Name          : debug.c
 * Author             : WCH / 移植整理
 * Version            : V1.0.1
 * Date               : 2026/11/27
 * Description        : 延时函数 + printf 重定向
 *
 * 【本工程改动】printf 不再走 USART1，而是重定向到 USB CDC：
 *      int _write(...)  ->  CDC_Write(...)   （见 User/cdc_debug.c）
 *   所以 main() 里直接 printf() 就能在电脑的 USB 串口上看到输出，
 *   不用再接 PA9 的串口线。
*********************************************************************************
* Copyright (c) 2021 Nanjing Qinheng Microelectronics Co., Ltd.
*******************************************************************************/
#include "debug.h"
#include "cdc_debug.h"

static uint8_t  p_us = 0;
static uint16_t p_ms = 0;

#define DEBUG_DATA0_ADDRESS  ((volatile uint32_t*)0xE0000380)
#define DEBUG_DATA1_ADDRESS  ((volatile uint32_t*)0xE0000384)

/*********************************************************************
 * @fn      Delay_Init
 *
 * @brief   初始化延时（SysTick 轮询方式，不占用中断）
 *
 * @return  none
 */
void Delay_Init(void)
{
    p_us = SystemCoreClock / 8000000;
    p_ms = (uint16_t)p_us * 1000;
}

/*********************************************************************
 * @fn      Delay_Us
 *
 * @brief   微秒级延时
 *
 * @param   n - 微秒数
 *
 * @return  none
 */
void Delay_Us(uint32_t n)
{
    uint32_t i;

    SysTick->SR &= ~(1 << 0);
    i = (uint32_t)n * p_us;

    SysTick->CMP = i;
    SysTick->CTLR |= (1 << 4);
    SysTick->CTLR |= (1 << 5) | (1 << 0);

    while((SysTick->SR & (1 << 0)) != (1 << 0));
    SysTick->CTLR &= ~(1 << 0);
}

/*********************************************************************
 * @fn      Delay_Ms
 *
 * @brief   毫秒级延时
 *
 * @param   n - 毫秒数
 *
 * @return  none
 */
void Delay_Ms(uint32_t n)
{
    uint32_t i;

    SysTick->SR &= ~(1 << 0);
    i = (uint32_t)n * p_ms;

    SysTick->CMP = i;
    SysTick->CTLR |= (1 << 4);
    SysTick->CTLR |= (1 << 5) | (1 << 0);

    while((SysTick->SR & (1 << 0)) != (1 << 0));
    SysTick->CTLR &= ~(1 << 0);
}

/*********************************************************************
 * @fn      USART_Printf_Init
 *
 * @brief   初始化调试串口（本工程用 USB CDC 做调试口，此函数只作备用）
 *
 * @param   baudrate - 波特率
 *
 * @return  none
 */
void USART_Printf_Init(uint32_t baudrate)
{
    GPIO_InitTypeDef  GPIO_InitStructure;
    USART_InitTypeDef USART_InitStructure;

#if(DEBUG == DEBUG_UART1)
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_9;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

#elif(DEBUG == DEBUG_UART2)
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_2;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOA, &GPIO_InitStructure);

#elif(DEBUG == DEBUG_UART3)
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    GPIO_InitStructure.GPIO_Pin = GPIO_Pin_10;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Mode = GPIO_Mode_AF_PP;
    GPIO_Init(GPIOB, &GPIO_InitStructure);

#endif

    USART_InitStructure.USART_BaudRate = baudrate;
    USART_InitStructure.USART_WordLength = USART_WordLength_8b;
    USART_InitStructure.USART_StopBits = USART_StopBits_1;
    USART_InitStructure.USART_Parity = USART_Parity_No;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode = USART_Mode_Tx;

#if(DEBUG == DEBUG_UART1)
    USART_Init(USART1, &USART_InitStructure);
    USART_Cmd(USART1, ENABLE);

#elif(DEBUG == DEBUG_UART2)
    USART_Init(USART2, &USART_InitStructure);
    USART_Cmd(USART2, ENABLE);

#elif(DEBUG == DEBUG_UART3)
    USART_Init(USART3, &USART_InitStructure);
    USART_Cmd(USART3, ENABLE);

#endif
}

/*********************************************************************
 * @fn      SDI_Printf_Enable
 *
 * @brief   打开 WCH-Link 的 SDI 打印通道（本工程未使用）
 *
 * @return  none
 */
void SDI_Printf_Enable(void)
{
    *(DEBUG_DATA0_ADDRESS) = 0;
    Delay_Init();
    Delay_Ms(1);
}

/*********************************************************************
 * @fn      _write
 *
 * @brief   printf 的底层写函数：重定向到 USB CDC
 *          内部再做一次攒包：遇到 '\n' 或攒满 128 字节才发一包，
 *          避免 stdio 逐字节调用时把 USB 包打碎。
 *
 * @param   fd   - 文件描述符（newlib 传 1）
 *          buf  - 数据
 *          size - 长度
 *
 * @return  size
 */
#define CDC_WR_BUF_SIZE     128
static uint8_t  s_wr_buf[CDC_WR_BUF_SIZE];
static uint16_t s_wr_len = 0;

__attribute__((used))
int _write(int fd, char *buf, int size)
{
    (void)fd;

    for(int i = 0; i < size; i++)
    {
        s_wr_buf[s_wr_len++] = (uint8_t)buf[i];

        if((s_wr_len >= CDC_WR_BUF_SIZE) || (buf[i] == '\n'))
        {
            (void)CDC_Write(s_wr_buf, s_wr_len);
            s_wr_len = 0;
        }
    }

    return size;
}

/*********************************************************************
 * @fn      _sbrk
 *
 * @brief   堆扩展（printf/malloc 需要）
 *
 * @param   incr - 增量
 *
 * @return  原堆顶指针
 */
__attribute__((used))
void *_sbrk(ptrdiff_t incr)
{
    extern char _end[];
    extern char _heap_end[];
    static char *curbrk = _end;

    if((curbrk + incr < _end) || (curbrk + incr > _heap_end))
    {
        return NULL - 1;
    }

    curbrk += incr;
    return curbrk - incr;
}
