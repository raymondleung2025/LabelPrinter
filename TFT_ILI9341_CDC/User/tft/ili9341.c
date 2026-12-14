/********************************** (C) COPYRIGHT *******************************
* File Name          : ili9341.c
* Description        : 2.4 寸 ILI9341 (240x320) 驱动（CH32V208 / 硬件 SPI2）
*
* 接线见 tft_board.h：
*   PB15 = SPI2_MOSI -> TFT_DATA
*   PB13 = SPI2_SCK  -> TFT_CLK
*   PB12 -> TFT_RESET
*   PB10 -> TFT_DC
*   PB11 -> TFT_BL   （高电平点亮）
*
* 说明：
*   - 只用单向 SPI（只发不收），所以 SPI 配成 1Line_Tx，速度最快。
*   - 模组没有 CS（板子上 CS 直接接地），如果模组有 CS 请接 GND。
*   - 字库用 font16.c 里的 4bpp 抗锯齿字模（ASCII 8x16 / 汉字 16x16 / 大号 16x24）。
*******************************************************************************/
#include "ili9341.h"
#include "board_io.h"
#include "debug.h"
#include "ch32v20x_flash.h"
#include <string.h>

#define TFT_LINE_BUF_MAX        960                     /* 480 像素 x 2 */
#define TFT_CFG_ADDR            0x08076000u             /* data flash 空闲页 */
#define TFT_CFG_MAGIC           0x54465431u             /* "TFT1" */

/* ------------------------------------------------------------------ */
/* 内部状态                                                            */
/* ------------------------------------------------------------------ */
static uint16_t s_w        = TFT_PANEL_W;
static uint16_t s_h        = TFT_PANEL_H;
static uint8_t  s_rot      = 2;
static uint8_t  s_bgr      = TFT_MADCTL_COLOR_ORDER;   /* 默认 RGB */
static uint8_t  s_panel_type = TFT_CTRL_ILI9341;       /* 本次实际运行 */
static uint8_t  s_saved_type = TFT_CTRL_ILI9341;       /* 下次开机使用 */
static uint16_t s_panel_w  = 240;
static uint16_t s_panel_h  = 320;
static uint8_t  s_linebuf[TFT_LINE_BUF_MAX];

/* 最大 20x20 汉字：20*20*2 = 800 字节 */
static uint8_t  s_glyph[20 * 24 * 2];

/* ------------------------------------------------------------------ */
/* 屏幕类型保存/读取                                                   */
/* ------------------------------------------------------------------ */
static uint8_t tft_cfg_load(void)
{
    uint32_t magic = *(volatile uint32_t *)TFT_CFG_ADDR;
    uint16_t type  = *(volatile uint16_t *)(TFT_CFG_ADDR + 4);

    if((magic == TFT_CFG_MAGIC) &&
       ((type == TFT_CTRL_ILI9341) || (type == TFT_CTRL_ST7796)))
    {
        return (uint8_t)type;
    }
    return (uint8_t)TFT_CTRL;
}

uint8_t TFT_GetPanelType(void)
{
    return s_saved_type;
}

uint8_t TFT_CurrentPanelType(void)
{
    return s_panel_type;
}

const char *TFT_PanelShortName(uint8_t type)
{
    return (type == TFT_CTRL_ST7796) ? "ST7796" : "ILI9341";
}

const char *TFT_CurrentPanelName(void)
{
    return (s_panel_type == TFT_CTRL_ST7796) ?
           "ST7796 3.5\" 320x480" : "ILI9341 2.4\" 240x320";
}

uint8_t TFT_SavePanelType(uint8_t type)
{
    uint32_t magic;
    uint16_t saved;

    if((type != TFT_CTRL_ILI9341) && (type != TFT_CTRL_ST7796))
    {
        return 0;
    }

    FLASH_Unlock();
    FLASH_ClearFlag(FLASH_FLAG_EOP | FLASH_FLAG_WRPRTERR);

    if(FLASH_ErasePage(TFT_CFG_ADDR) != FLASH_COMPLETE)
    {
        FLASH_Lock();
        return 0;
    }
    if(FLASH_ProgramWord(TFT_CFG_ADDR, TFT_CFG_MAGIC) != FLASH_COMPLETE)
    {
        FLASH_Lock();
        return 0;
    }
    if(FLASH_ProgramHalfWord((TFT_CFG_ADDR + 4), type) != FLASH_COMPLETE)
    {
        FLASH_Lock();
        return 0;
    }
    FLASH_Lock();

    magic = *(volatile uint32_t *)TFT_CFG_ADDR;
    saved = *(volatile uint16_t *)(TFT_CFG_ADDR + 4);
    if((magic != TFT_CFG_MAGIC) || (saved != type))
    {
        return 0;
    }

    s_saved_type = type;
    return 1;
}

/* ------------------------------------------------------------------ */
/* 底层：GPIO / SPI                                                    */
/* ------------------------------------------------------------------ */
#define TFT_DC_CMD()        GPIO_ResetBits(TFT_PORT, TFT_PIN_DC)
#define TFT_DC_DATA()       GPIO_SetBits(TFT_PORT, TFT_PIN_DC)
#define TFT_RST_LOW()       GPIO_ResetBits(TFT_PORT, TFT_PIN_RST)
#define TFT_RST_HIGH()      GPIO_SetBits(TFT_PORT, TFT_PIN_RST)

static void tft_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    RCC_APB2PeriphClockCmd(TFT_RCC_APB2, ENABLE);
    RCC_APB1PeriphClockCmd(TFT_RCC_APB1, ENABLE);

    /* SCK / MOSI 复用推挽 */
    gpio.GPIO_Pin   = TFT_PIN_SCK | TFT_PIN_MOSI;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(TFT_PORT, &gpio);

    /* RST / DC / PB11 普通推挽输出。
     * ILI9341：PB11 先输出低（背光关），后面再切 TIM2_CH4 PWM。
     * ST7796 ：PB11 直接作为 CS，保持低电平。 */
    gpio.GPIO_Pin   = TFT_PIN_RST | TFT_PIN_DC | TFT_PIN_PANEL_IO;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(TFT_PORT, &gpio);

    TFT_RST_HIGH();
    TFT_DC_DATA();
    GPIO_ResetBits(TFT_PORT, TFT_PIN_PANEL_IO);
}

static void tft_spi_init(void)
{
    SPI_InitTypeDef spi = {0};

    spi.SPI_Direction         = SPI_Direction_1Line_Tx;   /* 只发不收 */
    spi.SPI_Mode              = SPI_Mode_Master;
    spi.SPI_DataSize          = SPI_DataSize_8b;
    spi.SPI_CPOL              = SPI_CPOL_Low;             /* 模式 0 */
    spi.SPI_CPHA              = SPI_CPHA_1Edge;
    spi.SPI_NSS               = SPI_NSS_Soft;
    spi.SPI_BaudRatePrescaler = TFT_SPI_PRESCALER;
    spi.SPI_FirstBit          = SPI_FirstBit_MSB;
    spi.SPI_CRCPolynomial     = 7;
    SPI_Init(TFT_SPI, &spi);

    SPI_Cmd(TFT_SPI, ENABLE);
}

/* 连续发送（DC 由调用者设置） */
static void tft_send(const uint8_t *p, uint32_t len)
{
    while(len--)
    {
        while(SPI_I2S_GetFlagStatus(TFT_SPI, SPI_I2S_FLAG_TXE) == RESET)
        {
        }
        SPI_I2S_SendData(TFT_SPI, *p++);
    }
    while(SPI_I2S_GetFlagStatus(TFT_SPI, SPI_I2S_FLAG_BSY) == SET)
    {
    }
}

static void tft_write_cmd(uint8_t cmd)
{
    TFT_DC_CMD();
    tft_send(&cmd, 1);
}

static void tft_write_data(const uint8_t *dat, uint32_t len)
{
    TFT_DC_DATA();
    tft_send(dat, len);
}

static void tft_write_cmd_data(uint8_t cmd, const uint8_t *dat, uint32_t len)
{
    tft_write_cmd(cmd);
    if(len)
    {
        tft_write_data(dat, len);
    }
}

/*********************************************************************
 * @fn      TFT_SetWindow
 *
 * @brief   设置绘制窗口并进入写显存状态（0x2C）
 *
 * @return  none
 */
static void TFT_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    uint8_t buf[4];

    buf[0] = (uint8_t)(x0 >> 8);
    buf[1] = (uint8_t)(x0 & 0xFF);
    buf[2] = (uint8_t)(x1 >> 8);
    buf[3] = (uint8_t)(x1 & 0xFF);
    tft_write_cmd_data(0x2A, buf, 4);           /* CASET */

    buf[0] = (uint8_t)(y0 >> 8);
    buf[1] = (uint8_t)(y0 & 0xFF);
    buf[2] = (uint8_t)(y1 >> 8);
    buf[3] = (uint8_t)(y1 & 0xFF);
    tft_write_cmd_data(0x2B, buf, 4);           /* RASET */

    tft_write_cmd(0x2C);                        /* RAMWR */
}

/* ------------------------------------------------------------------ */
/* 对外：基本控制                                                      */
/* ------------------------------------------------------------------ */
uint16_t TFT_Width(void)
{
    return s_w;
}

uint16_t TFT_Height(void)
{
    return s_h;
}

/* 当前亮度（0~100），关背光时记住上一次的值，方便“开”时恢复 */
static uint8_t s_bl_level = 100;

/*********************************************************************
 * @fn      tft_bl_pwm_init
 *
 * @brief   PB11 = TIM2_CH4 输出 2kHz PWM 做背光调光
 *          TIM2 需要「部分重映射2」：CH3->PB10、CH4->PB11
 *          （PB10 仍是 DC 脚，用 GPIO 推挽，不受定时器影响）
 *
 * @return  none
 */
static void tft_bl_pwm_init(void)
{
    GPIO_InitTypeDef      gpio = {0};
    TIM_TimeBaseInitTypeDef tb = {0};
    TIM_OCInitTypeDef     oc   = {0};

    if(s_panel_type != TFT_CTRL_ILI9341)
    {
        return;
    }

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);

    /* TIM2 部分重映射2：CH3 -> PB10，CH4 -> PB11 */
    GPIO_PinRemapConfig(GPIO_PartialRemap2_TIM2, ENABLE);

    /* PB11 复用推挽 */
    gpio.GPIO_Pin   = TFT_PIN_PANEL_IO;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(TFT_PORT, &gpio);

    /* 定时器时基：120MHz / 120 = 1MHz，计数 500 -> 2kHz */
    tb.TIM_Prescaler     = (uint16_t)(TFT_BL_PWM_PRESCALER - 1);
    tb.TIM_Period        = (uint16_t)(TFT_BL_PWM_PERIOD - 1);
    tb.TIM_ClockDivision = 0;
    tb.TIM_CounterMode   = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM2, &tb);

    /* CH4 PWM1：占空比 = CCR / PERIOD */
    oc.TIM_OCMode      = TIM_OCMode_PWM1;
    oc.TIM_OutputState = TIM_OutputState_Enable;
    oc.TIM_Pulse       = TFT_BL_PWM_PERIOD;     /* 上电先给 100% */
    oc.TIM_OCPolarity  = TFT_BL_ACTIVE_LOW ? TIM_OCPolarity_Low : TIM_OCPolarity_High;
    TIM_OC4Init(TIM2, &oc);

    TIM_OC4PreloadConfig(TIM2, TIM_OCPreload_Enable);
    TIM_ARRPreloadConfig(TIM2, ENABLE);

    TIM_SetCompare4(TIM2, TFT_BL_PWM_PERIOD);
    TIM_Cmd(TIM2, ENABLE);
}

/*********************************************************************
 * @fn      TFT_BacklightLevel
 *
 * @brief   设置背光亮度（0 = 全灭，100 = 最亮）
 *
 * @param   pct - 0~100
 *
 * @return  none
 */
void TFT_BacklightLevel(uint8_t pct)
{
    if(pct > 100)
    {
        pct = 100;
    }
    s_bl_level = pct;

    if(s_panel_type != TFT_CTRL_ILI9341)
    {
        return;                         /* ST7796 的 BLK 不接管 */
    }

    if(pct == 0)
    {
        TIM_SetCompare4(TIM2, 0);
    }
    else
    {
        TIM_SetCompare4(TIM2, (uint16_t)(((uint32_t)TFT_BL_PWM_PERIOD * pct) / 100));
    }
}

uint8_t TFT_BacklightGetLevel(void)
{
    return s_bl_level;
}

/*********************************************************************
 * @fn      TFT_Backlight
 *
 * @brief   开关背光（开的时候恢复上一次的亮度）
 *
 * @param   on - 1 = 开，0 = 关
 *
 * @return  none
 */
void TFT_Backlight(uint8_t on)
{
    static uint8_t s_saved = 100;

    if(s_panel_type != TFT_CTRL_ILI9341)
    {
        s_bl_level = on ? 100 : 0;      /* ST7796 背光由板级决定 */
        return;
    }

    if(on)
    {
        s_bl_level = s_saved ? s_saved : 100;
        TIM_SetCompare4(TIM2, (uint16_t)(((uint32_t)TFT_BL_PWM_PERIOD * s_bl_level) / 100));
    }
    else
    {
        if(s_bl_level)
        {
            s_saved = s_bl_level;
        }
        s_bl_level = 0;
        TIM_SetCompare4(TIM2, 0);
    }
}

/*********************************************************************
 * @fn      TFT_BacklightReadback
 *
 * @brief   读回背光引脚的输出寄存器（诊断用：确认 GPIO 到底有没有翻转）
 *
 * @return  0 / 1
 */
uint8_t TFT_BacklightReadback(void)
{
    if(s_panel_type != TFT_CTRL_ILI9341)
    {
        return 1;                       /* ST7796：BLK 不接管 */
    }

    /* 注意：PWM 模式下 PB11 是定时器输出，这里读到的是 GPIO ODTR，
     * 恒为 0，不能用来判断背光是否亮 —— 请用 TFT_BacklightGetLevel()。 */
    return GPIO_ReadOutputDataBit(TFT_PORT, TFT_PIN_PANEL_IO) ? 1 : 0;
}

void TFT_SetInvert(uint8_t on)
{
    tft_write_cmd(on ? 0x21 : 0x20);            /* INVON / INVOFF */
}

/*********************************************************************
 * @fn      TFT_SetRotation
 *
 * @brief   0/1/2/3 -> 0:竖屏 240x320  1:横屏 320x240
 *                    2:竖屏翻转       3:横屏翻转
 *
 * @return  none
 */
void TFT_SetRotation(uint8_t rot)
{
    uint8_t madctl;

    s_rot = (uint8_t)(rot & 0x03);

    switch(s_rot)
    {
        case 0:  madctl = TFT_MADCTL_ROT0 | s_bgr; s_w = s_panel_w; s_h = s_panel_h; break;
        case 1:  madctl = TFT_MADCTL_ROT1 | s_bgr; s_w = s_panel_h; s_h = s_panel_w; break;
        case 2:  madctl = TFT_MADCTL_ROT2 | s_bgr; s_w = s_panel_w; s_h = s_panel_h; break;
        default: madctl = TFT_MADCTL_ROT3 | s_bgr; s_w = s_panel_h; s_h = s_panel_w; break;
    }

    tft_write_cmd_data(0x36, &madctl, 1);
}

/*********************************************************************
 * @fn      TFT_SetColorOrder
 *
 * @brief   设置 MADCTL 的 BGR 位（1 = BGR，多数 2.4" 模组；0 = RGB）
 *
 * @return  none
 */
void TFT_SetColorOrder(uint8_t bgr)
{
    s_bgr = bgr ? 0x08 : 0x00;
    TFT_SetRotation(s_rot);                     /* 重新下发 MADCTL */
}

/*********************************************************************
 * @fn      TFT_Init
 *
 * @brief   初始化：引脚 -> SPI -> 硬复位 -> ILI9341 初始化序列 -> 清屏
 *
 * @return  none
 */
void TFT_Init(void)
{
    static const uint8_t gamma_p[] = {
        0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1,
        0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00};
    static const uint8_t gamma_n[] = {
        0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1,
        0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F};
    uint8_t saved;
    uint8_t boot;

    saved = tft_cfg_load();
    boot  = saved;
    s_saved_type = saved;

#if BUTTON_ACTIVE_LOW
    if(GPIO_ReadInputDataBit(BTN_CANCEL_PORT, BTN_CANCEL_PIN) == 0)
#else
    if(GPIO_ReadInputDataBit(BTN_CANCEL_PORT, BTN_CANCEL_PIN) != 0)
#endif
    {
        boot = (saved == TFT_CTRL_ILI9341) ? TFT_CTRL_ST7796 : TFT_CTRL_ILI9341;
        printf("[TFT ] CANCEL held: force %s for this boot\r\n",
               TFT_PanelShortName(boot));
    }

    s_panel_type = boot;
    s_panel_w = (boot == TFT_CTRL_ST7796) ? 320 : 240;
    s_panel_h = (boot == TFT_CTRL_ST7796) ? 480 : 320;
    s_bgr = (boot == TFT_CTRL_ST7796) ? 0x08 : TFT_MADCTL_COLOR_ORDER;

    printf("[TFT ] panel=%s, saved=%s\r\n",
           TFT_CurrentPanelName(), TFT_PanelShortName(saved));

    tft_gpio_init();
    tft_spi_init();

    /* 硬件复位 */
    TFT_RST_HIGH();
    Delay_Ms(5);
    TFT_RST_LOW();
    Delay_Ms(20);
    TFT_RST_HIGH();
    Delay_Ms(120);

    tft_write_cmd(0x01);                        /* SWRESET */
    Delay_Ms(120);

    if(s_panel_type == TFT_CTRL_ST7796)
    {
    /* ST7796 3.5 寸 320x480 初始化序列 */
    {
        uint8_t d[14];

        d[0] = 0xC3; d[1] = 0x96;
        tft_write_cmd_data(0xF0, d, 2);         /* CMD2 BK0 */
        d[0] = 0x80; d[1] = 0x02; d[2] = 0x3B;
        tft_write_cmd_data(0xB6, d, 3);         /* Display function control */
        d[0] = 0x40; d[1] = 0x8A; d[2] = 0x00; d[3] = 0x00;
        d[4] = 0x29; d[5] = 0x19; d[6] = 0xA5; d[7] = 0x33;
        tft_write_cmd_data(0xE8, d, 8);         /* Display output control */
        d[0] = 0x06; tft_write_cmd_data(0xC1, d, 1);
        d[0] = 0xA7; tft_write_cmd_data(0xC2, d, 1);
        d[0] = 0x18; tft_write_cmd_data(0xC5, d, 1);
        d[0] = 0x01; tft_write_cmd_data(0xB4, d, 1);
        d[0] = 0xC6; tft_write_cmd_data(0xB7, d, 1);
        d[0] = 0x55; tft_write_cmd_data(0x3A, d, 1); /* 16bit/pixel */

        d[0] = 0xF0; d[1] = 0x09; d[2] = 0x0B; d[3] = 0x06;
        d[4] = 0x04; d[5] = 0x15; d[6] = 0x2F; d[7] = 0x54;
        d[8] = 0x42; d[9] = 0x3C; d[10] = 0x17; d[11] = 0x14;
        d[12] = 0x18; d[13] = 0x1B;
        tft_write_cmd_data(0xE0, d, 14);        /* Positive gamma */
        d[0] = 0xE0; d[1] = 0x09; d[2] = 0x0B; d[3] = 0x06;
        d[4] = 0x04; d[5] = 0x03; d[6] = 0x2B; d[7] = 0x43;
        d[8] = 0x42; d[9] = 0x3C; d[10] = 0x16; d[11] = 0x14;
        d[12] = 0x17; d[13] = 0x1B;
        tft_write_cmd_data(0xE1, d, 14);        /* Negative gamma */
        d[0] = 0x3C; tft_write_cmd_data(0xF0, d, 1);
        d[0] = 0x69; tft_write_cmd_data(0xF0, d, 1);
    }
    tft_write_cmd(0x11);                        /* SLPOUT */
    Delay_Ms(120);
    tft_write_cmd(0x13);                        /* Normal display mode */
    }
    else
    {
        uint8_t d;

        d = 0x03; tft_write_cmd_data(0xEF, &d, 1); d = 0x80; tft_write_cmd_data(0xEF, &d, 1);
        d = 0x02; tft_write_cmd_data(0xEF, &d, 1);

    {
        uint8_t d[3];

        d[0] = 0x00; d[1] = 0xC1; d[2] = 0x30; tft_write_cmd_data(0xCF, d, 3);   /* Power control B */
        d[0] = 0x64; d[1] = 0x03; d[2] = 0x12;
        { uint8_t e[4] = {0x64, 0x03, 0x12, 0x81};
          tft_write_cmd_data(0xED, e, 4); }                                      /* Power on sequence */
        d[0] = 0x85; d[1] = 0x00; d[2] = 0x78; tft_write_cmd_data(0xE8, d, 3);   /* Driver timing A */
        { uint8_t e[5] = {0x39, 0x2C, 0x00, 0x34, 0x02};
          tft_write_cmd_data(0xCB, e, 5); }                                      /* Power control A */
        d[0] = 0x20; tft_write_cmd_data(0xF7, d, 1);                             /* Pump ratio */
        d[0] = 0x00; d[1] = 0x00; tft_write_cmd_data(0xEA, d, 2);                /* Driver timing B */
        d[0] = 0x23; tft_write_cmd_data(0xC0, d, 1);                             /* Power control 1 */
        d[0] = 0x10; tft_write_cmd_data(0xC1, d, 1);                             /* Power control 2 */
        d[0] = 0x3E; d[1] = 0x28; tft_write_cmd_data(0xC5, d, 2);                /* VCOM control 1 */
        d[0] = 0x86; tft_write_cmd_data(0xC7, d, 1);                             /* VCOM control 2 */
        d[0] = 0x00; tft_write_cmd_data(0x37, d, 1);                             /* VSCRSADD */
        d[0] = 0x55; tft_write_cmd_data(0x3A, d, 1);                             /* 16bit/pixel */
        d[0] = 0x00; d[1] = 0x18; tft_write_cmd_data(0xB1, d, 2);                /* Frame rate */
        d[0] = 0x08; d[1] = 0x82; d[2] = 0x27; tft_write_cmd_data(0xB6, d, 3);   /* Display function */
        d[0] = 0x00; tft_write_cmd_data(0xF2, d, 1);                             /* 3Gamma disable */
        d[0] = 0x01; tft_write_cmd_data(0x26, d, 1);                             /* Gamma set */
        tft_write_cmd_data(0xE0, gamma_p, 15);
        tft_write_cmd_data(0xE1, gamma_n, 15);
    }

    tft_write_cmd(0x11);                        /* SLPOUT */
    Delay_Ms(120);
    }

    TFT_SetRotation(TFT_DEFAULT_ROTATION);      /* 面板配置里的默认方向 */

#if TFT_INVERT
    tft_write_cmd(0x21);
#else
    tft_write_cmd(0x20);
#endif

    tft_write_cmd(0x29);                        /* DISPON */
    Delay_Ms(20);

    TFT_Fill(TFT_BLACK);
    tft_bl_pwm_init();
    TFT_Backlight(1);
}

/* ------------------------------------------------------------------ */
/* 对外：绘图                                                          */
/* ------------------------------------------------------------------ */
void TFT_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    uint16_t i;

    if((w == 0) || (h == 0) || (x >= s_w) || (y >= s_h))
    {
        return;
    }
    if((x + w) > s_w)
    {
        w = (uint16_t)(s_w - x);
    }
    if((y + h) > s_h)
    {
        h = (uint16_t)(s_h - y);
    }

    for(i = 0; i < w; i++)
    {
        s_linebuf[i * 2]     = (uint8_t)(color >> 8);
        s_linebuf[i * 2 + 1] = (uint8_t)(color & 0xFF);
    }

    TFT_SetWindow(x, y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    TFT_DC_DATA();
    while(h--)
    {
        tft_send(s_linebuf, (uint32_t)w * 2);
    }
}

void TFT_Fill(uint16_t color)
{
    TFT_FillRect(0, 0, s_w, s_h, color);
}

void TFT_DrawPixel(uint16_t x, uint16_t y, uint16_t color)
{
    uint8_t buf[2];

    if((x >= s_w) || (y >= s_h))
    {
        return;
    }

    buf[0] = (uint8_t)(color >> 8);
    buf[1] = (uint8_t)(color & 0xFF);

    TFT_SetWindow(x, y, x, y);
    TFT_DC_DATA();
    tft_send(buf, 2);
}

void TFT_HLine(uint16_t x, uint16_t y, uint16_t w, uint16_t color)
{
    TFT_FillRect(x, y, w, 1, color);
}

void TFT_VLine(uint16_t x, uint16_t y, uint16_t h, uint16_t color)
{
    TFT_FillRect(x, y, 1, h, color);
}

void TFT_Rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    TFT_HLine(x, y, w, color);
    TFT_HLine(x, (uint16_t)(y + h - 1), w, color);
    TFT_VLine(x, y, h, color);
    TFT_VLine((uint16_t)(x + w - 1), y, h, color);
}

void TFT_Line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint16_t color)
{
    int16_t dx = (x1 > x0) ? (x1 - x0) : (x0 - x1);
    int16_t dy = (y1 > y0) ? (y0 - y1) : (y1 - y0);
    int16_t sx = (x0 < x1) ? 1 : -1;
    int16_t sy = (y0 < y1) ? 1 : -1;
    int16_t err = (int16_t)(dx + dy);

    while(1)
    {
        TFT_DrawPixel((uint16_t)x0, (uint16_t)y0, color);
        if((x0 == x1) && (y0 == y1))
        {
            break;
        }
        {
            int16_t e2 = (int16_t)(err * 2);
            if(e2 >= dy)
            {
                err = (int16_t)(err + dy);
                x0  = (int16_t)(x0 + sx);
            }
            if(e2 <= dx)
            {
                err = (int16_t)(err + dx);
                y0  = (int16_t)(y0 + sy);
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* 对外：文字（4bpp 抗锯齿字模）                                        */
/* ------------------------------------------------------------------ */
/*********************************************************************
 * @fn      lcd_aa_blit
 *
 * @brief   把 4bpp 抗锯齿字模画到屏幕（高半字节 = 左侧像素，0 透明 / 15 实心）
 *          先用 16 级 alpha 建查找表，再逐像素查表，省掉除法
 *
 * @return  none
 */
static void lcd_aa_blit(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                        const uint8_t *data, uint16_t fc, uint16_t bc)
{
    uint16_t lut[16];
    uint16_t k = 0;
    uint16_t px, py;
    int      fr, fg, fb, br, bg, bb;
    uint8_t  rowbytes = (uint8_t)((w + 1) >> 1);
    uint8_t  byte, a;

    if((x + w) > s_w)
    {
        w = (uint16_t)(s_w - x);
    }
    if((y + h) > s_h)
    {
        h = (uint16_t)(s_h - y);
    }
    if((w == 0) || (h == 0) || (x >= s_w) || (y >= s_h))
    {
        return;
    }

    fr = (fc >> 11) & 0x1F;
    fg = (fc >> 5) & 0x3F;
    fb = fc & 0x1F;
    br = (bc >> 11) & 0x1F;
    bg = (bc >> 5) & 0x3F;
    bb = bc & 0x1F;

    for(a = 0; a < 16; a++)
    {
        lut[a] = (uint16_t)((((br + ((fr - br) * a) / 15) & 0x1F) << 11) |
                            (((bg + ((fg - bg) * a) / 15) & 0x3F) << 5) |
                            ((bb + ((fb - bb) * a) / 15) & 0x1F));
    }

    for(py = 0; py < h; py++)
    {
        for(px = 0; px < w; px++)
        {
            byte = data[(uint16_t)(py * rowbytes) + (px >> 1)];
            a    = (px & 1) ? (uint8_t)(byte & 0x0F) : (uint8_t)(byte >> 4);
            s_glyph[k++] = (uint8_t)(lut[a] >> 8);
            s_glyph[k++] = (uint8_t)(lut[a] & 0xFF);
        }
    }

    TFT_SetWindow(x, y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    TFT_DC_DATA();
    tft_send(s_glyph, (uint32_t)w * h * 2);
}

void TFT_DrawBitmap4bpp(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                        const uint8_t *data, uint16_t fc, uint16_t bc)
{
    lcd_aa_blit(x, y, w, h, data, fc, bc);
}

void TFT_ShowAscii(uint16_t x, uint16_t y, uint8_t ch, uint16_t fc, uint16_t bc)
{
    if((ch < 0x20) || (ch > 0x7E))
    {
        ch = ' ';
    }
    lcd_aa_blit(x, y, FONT_ASCII_W, FONT_ASCII_H, font_ascii8x16[ch - 0x20], fc, bc);
}

void TFT_ShowString(uint16_t x, uint16_t y, const char *s, uint16_t fc, uint16_t bc)
{
    uint16_t cx = x;
    uint16_t cy = y;

    while(*s)
    {
        if(*s == '\n')
        {
            cx = x;
            cy = (uint16_t)(cy + 18);
            s++;
            continue;
        }
        if((uint16_t)(cx + 8) > s_w)
        {
            cx = x;
            cy = (uint16_t)(cy + 18);
        }
        TFT_ShowAscii(cx, cy, (uint8_t)*s, fc, bc);
        cx = (uint16_t)(cx + 8);
        s++;
    }
}

void TFT_ShowBig(uint16_t x, uint16_t y, const char *s, uint16_t fc, uint16_t bc)
{
    uint16_t i;

    while(*s)
    {
        for(i = 0; i < font_big16x24_num; i++)
        {
            if(font_big16x24[i].ch == *s)
            {
                lcd_aa_blit(x, y, FONT_BIG_W, FONT_BIG_H, font_big16x24[i].data, fc, bc);
                break;
            }
        }
        if(i >= font_big16x24_num)
        {
            TFT_FillRect(x, y, FONT_BIG_W, FONT_BIG_H, bc);
        }
        x = (uint16_t)(x + FONT_BIG_W);
        s++;
    }
}

uint16_t TFT_MeasureBig64(const char *s)
{
    uint16_t i;
    uint16_t w = 0;

    while(*s)
    {
        for(i = 0; i < font_big64_num; i++)
        {
            if(font_big64[i].ch == *s)
            {
                w = (uint16_t)(w + font_big64[i].width);
                break;
            }
        }
        s++;
    }
    return w;
}

void TFT_ShowBig64(uint16_t x, uint16_t y, const char *s, uint16_t fc, uint16_t bc)
{
    uint16_t i;
    uint8_t  w;

    while(*s)
    {
        w = 0;
        for(i = 0; i < font_big64_num; i++)
        {
            if(font_big64[i].ch == *s)
            {
                w = font_big64[i].width;
                lcd_aa_blit(x, y, w, FONT_BIG64_H,
                            font_big64[i].data, fc, bc);
                break;
            }
        }
        if(w == 0)
        {
            w = 16;
            TFT_FillRect(x, y, w, FONT_BIG64_H, bc);
        }
        x = (uint16_t)(x + w);
        s++;
    }
}

