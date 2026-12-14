/********************************** (C) COPYRIGHT *******************************
* File Name          : board_io.h
* Description        : 板级外设：4 个按键 + 蜂鸣器(PA7) + 电池检测(PC4/ADC14)
*
* 硬件（2026-12-04 按键 IO 变更）：
*   UP     -> PC1
*   DOWN   -> PC0
*   OK     -> PD4
*   CANCEL -> PA3
*   BUZZER -> PA2                 高电平响（有源蜂鸣器）；无源蜂鸣器见 BUZZER_PASSIVE
*   ADC    -> PC4 = ADC1_IN14，测电池电压（分压后）
*
* 注意：RJ45 Link/Data LED 已改到 PB0/PB1，PC0/PC1 专用于 UP/DOWN。
*
* 按键默认按“一端接 GND、内部上拉、按下为低”处理（最常见接法）。
* 如果你的板子是“一端接 VCC、内部下拉、按下为高”，把 BUTTON_ACTIVE_LOW 改成 0。
*******************************************************************************/
#ifndef __BOARD_IO_H
#define __BOARD_IO_H

#include "ch32v20x.h"

/* ---------------- 按键 ----------------
 * 逻辑编号（Board_GetEvents 的位序）：
 *   bit0 = UP     -> PC1
 *   bit1 = DOWN   -> PC0
 *   bit2 = OK     -> PD4
 *   bit3 = CANCEL -> PA3
 */
#define BTN_NUM                 4
#define BTN_RCC                 (RCC_APB2Periph_GPIOA | RCC_APB2Periph_GPIOC | RCC_APB2Periph_GPIOD)

#define BTN_UP                  0
#define BTN_DOWN                1
#define BTN_OK                  2
#define BTN_CANCEL              3

#define BTN_UP_PORT             GPIOC
#define BTN_UP_PIN              GPIO_Pin_1      /* PC1 */
#define BTN_DOWN_PORT           GPIOC
#define BTN_DOWN_PIN            GPIO_Pin_0      /* PC0 */
#define BTN_OK_PORT             GPIOD
#define BTN_OK_PIN              GPIO_Pin_4      /* PD4 */
#define BTN_CANCEL_PORT         GPIOA
#define BTN_CANCEL_PIN          GPIO_Pin_3      /* PA3 */

#define BUTTON_ACTIVE_LOW       1               /* 1 = 按下为低电平（内部上拉） */
#define BTN_DEBOUNCE_MS         15              /* 去抖时间 */

/* ---------------- 蜂鸣器 ---------------- */
#define BUZZER_PORT             GPIOA
#define BUZZER_PIN              GPIO_Pin_2      /* PA2（有源蜂鸣器 GPIO 输出） */
#define BUZZER_RCC              RCC_APB2Periph_GPIOA

#define BUZZER_ACTIVE           1               /* 1 = 有源蜂鸣器（GPIO 高电平响）
                                                   0 = 无源蜂鸣器（用 TIM3_CH2 PWM 出方波） */
#define BUZZER_PWM_HZ_DEFAULT   2700            /* 无源模式下默认音调 */

/* ---------------- 电池检测 ---------------- */
#define BAT_PORT                GPIOC
#define BAT_PIN                 GPIO_Pin_4      /* PC4 = ADC1_IN14 */
#define BAT_RCC                 RCC_APB2Periph_GPIOC
#define BAT_ADC_CHANNEL         ADC_Channel_14
#define BAT_ADC_RCC             RCC_APB2Periph_ADC1

/* 分压比例（按原理图）：BAT4.2 --R5 20k--+--R9 20k-- GND，中点接 ADC，
 * 并挂 C8 100nF 滤波。所以 电池电压 = 引脚电压 × (20k+20k)/20k = × 2。
 *   BAT_DIVIDER_MUL = 2 × 100 = 200
 * 换电阻时按 (R5+R9)/R9 × 100 计算。
 * 注意：源阻抗 = 20k // 20k = 10k，配合 100nF 的 RC ≈ 1ms，
 *       上电后要等几 ms 让电容充满再采样（下面 battery_init 里已加延时）。 */
#define BAT_R5_OHM              20000
#define BAT_R9_OHM              20000
#define BAT_DIVIDER_MUL         200

/* ADC 参考电压 = VDDA。你的板子实测 VDDA = 3.333V（不是 3.3V），
 * 原先按 3300 算会让读数偏低 3300/3333 ≈ 1%（在 4.2V 上约 41mV）。 */
#define BAT_VREF_MV             3333

/* 残余增益标定系数（千分比）：
 *   修正 VDDA 之后，固件给出 4169 mV，万用表仍是 4211 mV
 *   4211 / 4169 = 1.0101  ->  BAT_CAL_PERMILLE = 1010
 * 这部分来自：20k 分压电阻 ±1%、ADC 增益/INL 误差、万用表自身误差。
 * 换板子/换电源后重新标定：
 *   BAT_CAL_PERMILLE(新) = BAT_CAL_PERMILLE(旧) × 万用表电压 / 固件显示电压
 */
#define BAT_CAL_PERMILLE        1010

/* ---------------- API ---------------- */
void     Board_Init(void);

/* 每 5ms 左右调用一次（主循环里无条件调用即可，内部自己限速） */
void     Board_Poll(void);

/* 当前稳定按下的按键位图（bit0=KEY1 ... bit3=KEY4），1 = 按下 */
uint8_t  Board_Buttons(void);

/* 本次读取到的“按下沿”事件位图（读后自动清），1 = 刚刚按下 */
uint8_t  Board_GetEvents(void);

/* 蜂鸣器 */
void     Buzzer_On(void);
void     Buzzer_Off(void);
void     Buzzer_Beep(uint16_t ms);              /* 非阻塞：响 ms 毫秒后自动停 */
void     Buzzer_Poll(void);                     /* 主循环调用，处理自动停止 */
uint8_t  Buzzer_IsOn(void);
void     Buzzer_Tone(uint16_t hz);              /* 无源模式：设音调；有源模式忽略 */

/* 电池 */
uint16_t Board_Battery_Pin_mV(void);            /* PC4 引脚电压 mV（实测值） */
uint16_t Board_Battery_mV(void);                /* 换算成电池电压 mV（× 分压比） */

/* 电量百分比：两段折线映射（两端钳位）
 *   3.000V ~ 3.750V  ->  0%  ~ 30%
 *   3.750V ~ 4.200V  ->  30% ~ 100%
 *   ≤3.000V 显示 0%，≥4.200V 显示 100%
 */
#define BAT_PCT_V1_MV           3000    /* 第 1 段起点：0%  */
#define BAT_PCT_V2_MV           3750    /* 折点：30%        */
#define BAT_PCT_V2_PCT          30
#define BAT_PCT_V3_MV           4200    /* 第 2 段终点：100% */

uint8_t  Board_Battery_Percent(void);

#endif /* __BOARD_IO_H */
