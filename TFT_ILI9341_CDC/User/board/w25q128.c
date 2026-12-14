#include "w25q128.h"
#include "ch32v20x.h"
#include "debug.h"

#include <stdio.h>
#include <string.h>

#define W25Q_CS_LOW()       GPIO_ResetBits(GPIOA, GPIO_Pin_4)
#define W25Q_CS_HIGH()      GPIO_SetBits(GPIOA, GPIO_Pin_4)

#define W25Q_CMD_READ_ID    0x9F
#define W25Q_CMD_READ       0x03
#define W25Q_CMD_WRITE      0x02
#define W25Q_CMD_WREN       0x06
#define W25Q_CMD_RDSR       0x05
#define W25Q_CMD_ERASE4K    0x20
#define W25Q_CMD_ERASE_CHIP 0xC7

#define W25Q_SIZE           0x1000000u      /* 16 MB */

static uint32_t s_jedec_id = 0;

static uint8_t w25q_xfer(uint8_t data)
{
    uint32_t timeout = 100000;

    while((SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_TXE) == RESET) && --timeout)
    {
    }
    SPI_I2S_SendData(SPI1, data);

    timeout = 100000;
    while((SPI_I2S_GetFlagStatus(SPI1, SPI_I2S_FLAG_RXNE) == RESET) && --timeout)
    {
    }
    return (uint8_t)SPI_I2S_ReceiveData(SPI1);
}

static void w25q_write_enable(void)
{
    W25Q_CS_LOW();
    w25q_xfer(W25Q_CMD_WREN);
    W25Q_CS_HIGH();
}

void W25Q_Init(void)
{
    GPIO_InitTypeDef gpio = {0};
    SPI_InitTypeDef  spi  = {0};

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_SPI1, ENABLE);

    /* PA4=CS，先配置为高，避免上电毛刺 */
    gpio.GPIO_Pin   = GPIO_Pin_4;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);
    W25Q_CS_HIGH();

    /* PA5=CLK, PA7=MOSI */
    gpio.GPIO_Pin   = GPIO_Pin_5 | GPIO_Pin_7;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio);

    /* PA6=MISO 上拉输入，避免芯片不在位时悬空 */
    gpio.GPIO_Pin   = GPIO_Pin_6;
    gpio.GPIO_Mode  = GPIO_Mode_IPU;
    GPIO_Init(GPIOA, &gpio);

    spi.SPI_Direction         = SPI_Direction_2Lines_FullDuplex;
    spi.SPI_Mode              = SPI_Mode_Master;
    spi.SPI_DataSize          = SPI_DataSize_8b;
    spi.SPI_CPOL              = SPI_CPOL_Low;
    spi.SPI_CPHA              = SPI_CPHA_1Edge;
    spi.SPI_NSS               = SPI_NSS_Soft;
    spi.SPI_BaudRatePrescaler = SPI_BaudRatePrescaler_16;  /* 7.5 MHz */
    spi.SPI_FirstBit          = SPI_FirstBit_MSB;
    spi.SPI_CRCPolynomial     = 7;
    SPI_Init(SPI1, &spi);
    SPI_Cmd(SPI1, ENABLE);

    Delay_Ms(10);                       /* flash 上电稳定 */
    s_jedec_id = W25Q_ReadJedecID();
}

uint32_t W25Q_ReadJedecID(void)
{
    uint32_t id;

    W25Q_CS_LOW();
    w25q_xfer(W25Q_CMD_READ_ID);
    id  = (uint32_t)w25q_xfer(0) << 16;
    id |= (uint32_t)w25q_xfer(0) << 8;
    id |= (uint32_t)w25q_xfer(0);
    W25Q_CS_HIGH();

    s_jedec_id = id;
    return id;
}

uint8_t W25Q_IsPresent(void)
{
    if(s_jedec_id == 0)
    {
        W25Q_ReadJedecID();
    }
    return ((s_jedec_id == 0xEF4018u) || (s_jedec_id == 0xEF1718u)) ? 1 : 0;
}

uint8_t W25Q_ReadStatus(void)
{
    uint8_t status;

    W25Q_CS_LOW();
    w25q_xfer(W25Q_CMD_RDSR);
    status = w25q_xfer(0);
    W25Q_CS_HIGH();
    return status;
}

uint8_t W25Q_WaitReady(uint32_t timeout_ms)
{
    while(timeout_ms--)
    {
        if((W25Q_ReadStatus() & 0x01) == 0)
        {
            return 1;
        }
        Delay_Ms(1);
    }
    return 0;
}

uint8_t W25Q_Read(uint32_t addr, void *buf, uint32_t len)
{
    uint8_t *p = (uint8_t *)buf;

    if((buf == 0) || (len == 0) ||
       (addr >= W25Q_SIZE) || (len > (W25Q_SIZE - addr)))
    {
        return 0;
    }

    W25Q_CS_LOW();
    w25q_xfer(W25Q_CMD_READ);
    w25q_xfer((uint8_t)(addr >> 16));
    w25q_xfer((uint8_t)(addr >> 8));
    w25q_xfer((uint8_t)addr);
    while(len--)
    {
        *p++ = w25q_xfer(0);
    }
    W25Q_CS_HIGH();
    return 1;
}

uint8_t W25Q_WritePage(uint32_t addr, const void *buf, uint16_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint16_t i;

    if((buf == 0) || (len == 0) || (len > 256) ||
       (addr >= W25Q_SIZE) || (len > (W25Q_SIZE - addr)))
    {
        return 0;
    }
    if((addr & 0xFFu) + len > 256u)
    {
        return 0;                       /* 不能跨页 */
    }

    w25q_write_enable();

    W25Q_CS_LOW();
    w25q_xfer(W25Q_CMD_WRITE);
    w25q_xfer((uint8_t)(addr >> 16));
    w25q_xfer((uint8_t)(addr >> 8));
    w25q_xfer((uint8_t)addr);
    for(i = 0; i < len; i++)
    {
        w25q_xfer(p[i]);
    }
    W25Q_CS_HIGH();

    return W25Q_WaitReady(20);
}

uint8_t W25Q_Write(uint32_t addr, const void *buf, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)buf;

    if((buf == 0) || (len == 0) ||
       (addr >= W25Q_SIZE) || (len > (W25Q_SIZE - addr)))
    {
        return 0;
    }

    while(len)
    {
        uint16_t room = (uint16_t)(256u - (addr & 0xFFu));
        uint16_t chunk = (len > room) ? room : (uint16_t)len;

        if(!W25Q_WritePage(addr, p, chunk))
        {
            return 0;
        }
        addr += chunk;
        p    += chunk;
        len  -= chunk;
    }
    return 1;
}

uint8_t W25Q_EraseSector(uint32_t addr)
{
    if((addr & 0xFFFu) || (addr >= W25Q_SIZE))
    {
        return 0;                       /* 必须 4KB 对齐且在容量内 */
    }

    w25q_write_enable();

    W25Q_CS_LOW();
    w25q_xfer(W25Q_CMD_ERASE4K);
    w25q_xfer((uint8_t)(addr >> 16));
    w25q_xfer((uint8_t)(addr >> 8));
    w25q_xfer((uint8_t)addr);
    W25Q_CS_HIGH();

    return W25Q_WaitReady(500);
}

uint8_t W25Q_EraseChip(void)
{
    w25q_write_enable();

    W25Q_CS_LOW();
    w25q_xfer(W25Q_CMD_ERASE_CHIP);
    W25Q_CS_HIGH();

    return W25Q_WaitReady(60000);
}

uint8_t W25Q_SelfTest(void)
{
    uint8_t  wbuf[256];
    uint8_t  rbuf[256];
    uint16_t i;
    uint32_t addr = 0x00FF000u;         /* W25Q128 最后一个 4KB 扇区 */

    for(i = 0; i < sizeof(wbuf); i++)
    {
        wbuf[i] = (uint8_t)(0xA5u ^ (uint8_t)i);
    }

    if(!W25Q_EraseSector(addr))
    {
        return 0;
    }
    if(!W25Q_Write(addr, wbuf, sizeof(wbuf)))
    {
        return 0;
    }
    if(!W25Q_Read(addr, rbuf, sizeof(rbuf)))
    {
        return 0;
    }

    for(i = 0; i < sizeof(wbuf); i++)
    {
        if(rbuf[i] != wbuf[i])
        {
            W25Q_EraseSector(addr);
            return 0;
        }
    }

    return W25Q_EraseSector(addr);      /* 测试后恢复为空扇区 */
}

/* ---------------- GBK 字库识别 ----------------
 * 参考工程：D:\CH582F-ST7789
 *   12px: 0x00100000, 72 B/glyph
 *   16px: 0x002A5000, 128 B/glyph
 *   20px: 0x00592000, 200 B/glyph
 * 用“中”(D6D0) 和“国”(B9FA) 两个字模的前 16 字节做签名。
 */
static const uint8_t s_font12_zhong[16] = {
    0x00, 0x00, 0x09, 0x90, 0x00, 0x00, 0x00, 0x00,
    0x08, 0x80, 0x00, 0x00, 0x07, 0x89, 0x8D, 0xD8};
static const uint8_t s_font12_guo[16] = {
    0x18, 0x99, 0x99, 0x99, 0x99, 0x81, 0x3E, 0x55,
    0x55, 0x55, 0x55, 0xE3, 0x3A, 0x27, 0x77, 0x77};
static const uint8_t s_font16_zhong[16] = {
    0x00, 0x00, 0x00, 0x0B, 0xB0, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x0B, 0xB0, 0x00, 0x00, 0x00};
static const uint8_t s_font16_guo[16] = {
    0x06, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x60,
    0x0D, 0xDA, 0xAA, 0xAA, 0xAA, 0xAA, 0xAD, 0xD0};
static const uint8_t s_font20_zhong[16] = {
    0x00, 0x00, 0x00, 0x00, 0x0A, 0xA0, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0E, 0xE0};
static const uint8_t s_font20_guo[16] = {
    0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x07, 0xEF, 0xFF, 0xFF, 0xFF, 0xFF};

/* ASCII 字库签名：'A' 和 '0' */
static const uint8_t s_ascii12_A[16] = {
    0x00, 0x01, 0x00, 0x00, 0x00, 0x4F, 0x60, 0x00,
    0x00, 0xAC, 0xB0, 0x00, 0x01, 0xD2, 0xD2, 0x00};
static const uint8_t s_ascii12_0[16] = {
    0x00, 0x15, 0x20, 0x00, 0x03, 0xDB, 0xE6, 0x00,
    0x0D, 0x60, 0x3E, 0x10, 0x2D, 0x00, 0x9F, 0x40};
static const uint8_t s_ascii16_A[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x73,
    0x00, 0x00, 0x00, 0x0D, 0xFB, 0x00, 0x00, 0x00};
static const uint8_t s_ascii16_0[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2A, 0xC9,
    0x20, 0x00, 0x03, 0xFC, 0x8D, 0xF2, 0x00, 0x0C};
static const uint8_t s_ascii20_A[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x10, 0x00, 0x00, 0x00, 0x00, 0x5F, 0xF5};
static const uint8_t s_ascii20_0[16] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x03, 0x31, 0x00, 0x00, 0x00, 0x06, 0xFF, 0xFF};

static uint32_t gbk_slot(uint8_t b1, uint8_t b2)
{
    uint32_t trail;

    if((b1 < 0x81) || (b1 > 0xFE) || (b2 < 0x40) || (b2 > 0xFE) || (b2 == 0x7F))
    {
        return 0xFFFFFFFFUL;
    }

    trail = (b2 > 0x7F) ? ((uint32_t)b2 - 0x41UL) : ((uint32_t)b2 - 0x40UL);
    return ((uint32_t)(b1 - 0x81) * 190UL) + trail;
}

static uint8_t font_present(uint32_t base, uint16_t bytes_per_glyph,
                            const uint8_t *sig_zhong, const uint8_t *sig_guo)
{
    uint8_t  buf[16];
    uint32_t slot;

    slot = gbk_slot(0xD6, 0xD0);        /* 中 */
    if((slot == 0xFFFFFFFFUL) ||
       !W25Q_Read(base + slot * bytes_per_glyph, buf, sizeof(buf)) ||
       (memcmp(buf, sig_zhong, sizeof(buf)) != 0))
    {
        return 0;
    }

    slot = gbk_slot(0xB9, 0xFA);        /* 国 */
    if((slot == 0xFFFFFFFFUL) ||
       !W25Q_Read(base + slot * bytes_per_glyph, buf, sizeof(buf)) ||
       (memcmp(buf, sig_guo, sizeof(buf)) != 0))
    {
        return 0;
    }

    return 1;
}

uint8_t W25Q_DetectFonts(void)
{
    uint8_t mask = 0;

    if(font_present(0x00100000UL, 72,  s_font12_zhong, s_font12_guo))
    {
        mask |= 0x01;
    }
    if(font_present(0x002A5000UL, 128, s_font16_zhong, s_font16_guo))
    {
        mask |= 0x02;
    }
    if(font_present(0x00592000UL, 200, s_font20_zhong, s_font20_guo))
    {
        mask |= 0x04;
    }
    return mask;
}

static uint8_t ascii_present(uint32_t base, uint16_t bytes_per_glyph,
                             const uint8_t *sig_A, const uint8_t *sig_0)
{
    uint8_t  buf[16];
    uint32_t off;

    off = base + (uint32_t)(0x41 - 0x20) * bytes_per_glyph;   /* 'A' */
    if(!W25Q_Read(off, buf, sizeof(buf)) || (memcmp(buf, sig_A, sizeof(buf)) != 0))
    {
        return 0;
    }

    off = base + (uint32_t)(0x30 - 0x20) * bytes_per_glyph;   /* '0' */
    if(!W25Q_Read(off, buf, sizeof(buf)) || (memcmp(buf, sig_0, sizeof(buf)) != 0))
    {
        return 0;
    }
    return 1;
}

uint8_t W25Q_DetectAsciiFonts(void)
{
    uint8_t mask = 0;

    if(ascii_present(0x00C26000UL, 48,  s_ascii12_A, s_ascii12_0))
    {
        mask |= 0x01;
    }
    if(ascii_present(0x00C28000UL, 80,  s_ascii16_A, s_ascii16_0))
    {
        mask |= 0x02;
    }
    if(ascii_present(0x00C2A000UL, 120, s_ascii20_A, s_ascii20_0))
    {
        mask |= 0x04;
    }
    return mask;
}

void W25Q_FontMaskString(uint8_t mask, char *buf, uint8_t len)
{
    char tmp[16];

    if((buf == 0) || (len == 0))
    {
        return;
    }

    tmp[0] = '\0';
    if(mask & 0x01)
    {
        strcat(tmp, "12");
    }
    if(mask & 0x02)
    {
        if(tmp[0]) strcat(tmp, "+");
        strcat(tmp, "16");
    }
    if(mask & 0x04)
    {
        if(tmp[0]) strcat(tmp, "+");
        strcat(tmp, "20");
    }

    snprintf(buf, len, "%s", tmp[0] ? tmp : "none");
}
