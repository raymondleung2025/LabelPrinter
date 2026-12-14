/********************************** (C) COPYRIGHT *******************************
* File Name          : board_io.c
* Description        : 板级外设实现
*                      4 个按键 UP=PC1 / DOWN=PC0 / OK=PD4 / CANCEL=PA3
*                      （去抖 + 按下沿事件）
*                      蜂鸣器 PA2（有源：GPIO；无源模式需确认 TIM 通道）
*                      电池检测 PC4/ADC1_IN14（8 次平均）
*******************************************************************************/
#include "board_io.h"
#include "debug.h"

/* 1ms 计时（TIM2 中断里累加，见 User/ch32v20x_it.c） */
extern volatile uint32_t g_ms_tick;

/* 顺序必须与 BTN_UP/DOWN/OK/CANCEL 的位序一致 */
static GPIO_TypeDef *const s_btn_port[BTN_NUM] = {
    BTN_UP_PORT, BTN_DOWN_PORT, BTN_OK_PORT, BTN_CANCEL_PORT};
static const uint16_t s_btn_pin[BTN_NUM] = {
    BTN_UP_PIN, BTN_DOWN_PIN, BTN_OK_PIN, BTN_CANCEL_PIN};

/* ------------------------------------------------------------------ */
/* 按键                                                                */
/* ------------------------------------------------------------------ */
static uint8_t  s_btn_stable = 0;       /* 稳定状态，1 = 按下 */
static uint8_t  s_btn_events = 0;       /* 按下沿事件，读后清 */
static uint8_t  s_btn_cnt[BTN_NUM] = {0};
static uint32_t s_btn_last = 0;

static void buttons_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    RCC_APB2PeriphClockCmd(BTN_RCC, ENABLE);

#if BUTTON_ACTIVE_LOW
    gpio.GPIO_Mode  = GPIO_Mode_IPU;        /* 内部上拉，按下接地为低 */
#else
    gpio.GPIO_Mode  = GPIO_Mode_IPD;        /* 内部下拉，按下接 VCC 为高 */
#endif
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin = BTN_UP_PIN;
    GPIO_Init(BTN_UP_PORT, &gpio);
    gpio.GPIO_Pin = BTN_DOWN_PIN;
    GPIO_Init(BTN_DOWN_PORT, &gpio);
    gpio.GPIO_Pin = BTN_OK_PIN;
    GPIO_Init(BTN_OK_PORT, &gpio);
    gpio.GPIO_Pin = BTN_CANCEL_PIN;
    GPIO_Init(BTN_CANCEL_PORT, &gpio);
}

void Board_Poll(void)
{
    uint8_t  i;

    /* 5ms 采样一次 */
    if((g_ms_tick - s_btn_last) < 5)
    {
        return;
    }
    s_btn_last = g_ms_tick;

    for(i = 0; i < BTN_NUM; i++)
    {
        uint8_t level   = GPIO_ReadInputDataBit(s_btn_port[i], s_btn_pin[i]) ? 1 : 0;
        uint8_t pressed;
        uint8_t now;

#if BUTTON_ACTIVE_LOW
        pressed = level ? 0 : 1;
#else
        pressed = level ? 1 : 0;
#endif

        now = (uint8_t)((s_btn_stable >> i) & 0x01);

        if(pressed != now)
        {
            if(++s_btn_cnt[i] >= (BTN_DEBOUNCE_MS / 5))
            {
                s_btn_cnt[i] = 0;
                if(pressed)
                {
                    s_btn_stable |= (uint8_t)(1 << i);
                    s_btn_events |= (uint8_t)(1 << i);
                }
                else
                {
                    s_btn_stable &= (uint8_t)~(1 << i);
                }
            }
        }
        else
        {
            s_btn_cnt[i] = 0;
        }
    }
}

uint8_t Board_Buttons(void)
{
    return s_btn_stable;
}

uint8_t Board_GetEvents(void)
{
    uint8_t e = s_btn_events;

    s_btn_events = 0;
    return e;
}

/* ------------------------------------------------------------------ */
/* 蜂鸣器                                                              */
/* ------------------------------------------------------------------ */
static uint8_t  s_bz_on    = 0;
static uint32_t s_bz_off   = 0;

#if BUZZER_ACTIVE
static void buzzer_hw_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    RCC_APB2PeriphClockCmd(BUZZER_RCC, ENABLE);

    gpio.GPIO_Pin   = BUZZER_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BUZZER_PORT, &gpio);

    GPIO_ResetBits(BUZZER_PORT, BUZZER_PIN);        /* 默认不响 */
}
#else
/* 无源蜂鸣器：PA7 = TIM3_CH2，出 50% 方波 */
static void buzzer_hw_init(void)
{
    GPIO_InitTypeDef  gpio = {0};
    TIM_TimeBaseInitTypeDef tb = {0};
    TIM_OCInitTypeDef oc = {0};

    RCC_APB2PeriphClockCmd(BUZZER_RCC, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);

    gpio.GPIO_Pin   = BUZZER_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BUZZER_PORT, &gpio);

    tb.TIM_Prescaler     = (uint16_t)(SystemCoreClock / 1000000 - 1);   /* 1MHz */
    tb.TIM_Period        = (uint16_t)(1000000 / BUZZER_PWM_HZ_DEFAULT - 1);
    tb.TIM_ClockDivision = 0;
    tb.TIM_CounterMode   = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM3, &tb);

    oc.TIM_OCMode      = TIM_OCMode_PWM1;
    oc.TIM_OutputState = TIM_OutputState_Enable;
    oc.TIM_Pulse       = (uint16_t)((tb.TIM_Period + 1) / 2);
    oc.TIM_OCPolarity  = TIM_OCPolarity_High;
    TIM_OC2Init(TIM3, &oc);
    TIM_OC2PreloadConfig(TIM3, TIM_OCPreload_Enable);
    TIM_ARRPreloadConfig(TIM3, ENABLE);
    TIM_Cmd(TIM3, ENABLE);

    /* 默认关掉输出（占空比 0） */
    TIM_SetCompare2(TIM3, 0);
}
#endif

void Buzzer_On(void)
{
    s_bz_on = 1;
#if BUZZER_ACTIVE
    GPIO_SetBits(BUZZER_PORT, BUZZER_PIN);
#else
    {
        uint16_t arr = TIM3->ATRLR;
        TIM_SetCompare2(TIM3, (uint16_t)((arr + 1) / 2));     /* 50% 占空比 */
    }
#endif
}

void Buzzer_Off(void)
{
    s_bz_on = 0;
#if BUZZER_ACTIVE
    GPIO_ResetBits(BUZZER_PORT, BUZZER_PIN);
#else
    TIM_SetCompare2(TIM3, 0);
#endif
}

uint8_t Buzzer_IsOn(void)
{
    return s_bz_on;
}

void Buzzer_Beep(uint16_t ms)
{
    if(ms == 0)
    {
        ms = 50;
    }
    Buzzer_On();
    s_bz_off = g_ms_tick + ms;
}

void Buzzer_Poll(void)
{
    if(s_bz_on && (int32_t)(g_ms_tick - s_bz_off) >= 0)
    {
        Buzzer_Off();
    }
}

/* 无源模式：改音调（有源模式忽略） */
void Buzzer_Tone(uint16_t hz)
{
#if !BUZZER_ACTIVE
    if(hz < 100)
    {
        return;
    }
    TIM3->ATRLR = (uint16_t)(1000000 / hz - 1);
    if(s_bz_on)
    {
        TIM_SetCompare2(TIM3, (uint16_t)((TIM3->ATRLR + 1) / 2));
    }
#else
    (void)hz;
#endif
}

/* ------------------------------------------------------------------ */
/* 电池检测（PC4 / ADC1_IN14）                                         */
/* ------------------------------------------------------------------ */
static void battery_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    ADC_InitTypeDef  adc  = {0};

    RCC_APB2PeriphClockCmd(BAT_RCC | BAT_ADC_RCC, ENABLE);

    gpio.GPIO_Pin  = BAT_PIN;
    gpio.GPIO_Mode = GPIO_Mode_AIN;             /* 模拟输入 */
    GPIO_Init(BAT_PORT, &gpio);

    RCC_ADCCLKConfig(RCC_PCLK2_Div8);           /* 96MHz/8 = 12MHz (<14MHz) */

    ADC_DeInit(ADC1);
    adc.ADC_Mode               = ADC_Mode_Independent;
    adc.ADC_ScanConvMode       = DISABLE;
    adc.ADC_ContinuousConvMode = DISABLE;
    adc.ADC_ExternalTrigConv   = ADC_ExternalTrigConv_None;
    adc.ADC_DataAlign          = ADC_DataAlign_Right;
    adc.ADC_NbrOfChannel       = 1;
    ADC_Init(ADC1, &adc);

    ADC_Cmd(ADC1, ENABLE);
    ADC_BufferCmd(ADC1, ENABLE);                /* 开缓冲，读数更稳 */

    /* 上电校准 */
    ADC_ResetCalibration(ADC1);
    while(ADC_GetResetCalibrationStatus(ADC1) == SET)
    {
    }
    ADC_StartCalibration(ADC1);
    while(ADC_GetCalibrationStatus(ADC1) == SET)
    {
    }

    /* 分压节点挂 100nF，源阻抗 10k -> RC 约 1ms，等电容充满再采第一次 */
    Delay_Ms(10);
}

static uint16_t battery_raw(void)
{
    ADC_RegularChannelConfig(ADC1, BAT_ADC_CHANNEL, 1, ADC_SampleTime_239Cycles5);
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);
    while(ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC) == RESET)
    {
    }
    return ADC_GetConversionValue(ADC1);
}

uint16_t Board_Battery_Pin_mV(void)
{
    uint32_t sum = 0;
    uint8_t  i;

    for(i = 0; i < 8; i++)
    {
        sum += battery_raw();
    }
    sum /= 8;

    /* raw(0~4095) -> mV */
    return (uint16_t)((sum * BAT_VREF_MV) / 4096);
}

uint16_t Board_Battery_mV(void)
{
    uint32_t pin = Board_Battery_Pin_mV();
    uint32_t mv;

    /* 引脚电压 × 分压比 × 标定系数，一次算完减少截断误差；
     * 分母 100000 = 100(分压) × 1000(千分比)，加 50000 做四舍五入。
     * 2064 mV × 200 × 1020 / 100000 ≈ 4210.6 -> 4211 mV */
    mv = (pin * BAT_DIVIDER_MUL * BAT_CAL_PERMILLE + 50000UL) / 100000UL;

    if(mv > 0xFFFF)
    {
        mv = 0xFFFF;
    }
    return (uint16_t)mv;
}

/*********************************************************************
 * @fn      Board_Battery_Percent
 *
 * @brief   电量百分比：两段折线等比映射
 *            3000mV ~ 3750mV  ->  0%  ~ 30%
 *            3750mV ~ 4200mV  ->  30% ~ 100%
 *          两端钳位：≤3000 -> 0%，≥4200 -> 100%
 *          每段都做四舍五入（分子加 分母/2）
 *
 * @return  0~100
 */
uint8_t Board_Battery_Percent(void)
{
    uint16_t mv = Board_Battery_mV();
    uint32_t pct;
    uint32_t span;

    if(mv >= BAT_PCT_V3_MV)
    {
        return 100;
    }
    if(mv <= BAT_PCT_V1_MV)
    {
        return 0;
    }

    if(mv < BAT_PCT_V2_MV)
    {
        /* 第 1 段：3000~3800mV -> 0~10% */
        span = (uint32_t)(BAT_PCT_V2_MV - BAT_PCT_V1_MV);
        pct  = ((uint32_t)(mv - BAT_PCT_V1_MV) * BAT_PCT_V2_PCT + span / 2) / span;
    }
    else
    {
        /* 第 2 段：3800~4200mV -> 10~100% */
        span = (uint32_t)(BAT_PCT_V3_MV - BAT_PCT_V2_MV);
        pct  = (uint32_t)BAT_PCT_V2_PCT +
               (((uint32_t)(mv - BAT_PCT_V2_MV) * (100 - BAT_PCT_V2_PCT) + span / 2) / span);
    }

    if(pct > 100)
    {
        pct = 100;
    }
    return (uint8_t)pct;
}

/* ------------------------------------------------------------------ */
/* 总初始化                                                            */
/* ------------------------------------------------------------------ */
void Board_Init(void)
{
    buttons_init();
    buzzer_hw_init();
    battery_init();

    s_btn_stable = 0;
    s_btn_events = 0;
    s_btn_last   = g_ms_tick;
    s_bz_on      = 0;
}
