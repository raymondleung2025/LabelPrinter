#ifndef __W25Q128_H
#define __W25Q128_H

#include <stdint.h>

/* W25Q128 / SPI1:
 *   PA4 -> CS
 *   PA5 -> CLK
 *   PA6 -> DO/MISO
 *   PA7 -> DI/MOSI
 */

void     W25Q_Init(void);

uint32_t W25Q_ReadJedecID(void);
uint8_t  W25Q_IsPresent(void);
uint8_t  W25Q_ReadStatus(void);
uint8_t  W25Q_WaitReady(uint32_t timeout_ms);

uint8_t  W25Q_Read(uint32_t addr, void *buf, uint32_t len);

/* 写入前必须先擦除对应扇区；W25Q_Write 会按 256 字节页自动拆分。 */
uint8_t  W25Q_WritePage(uint32_t addr, const void *buf, uint16_t len);
uint8_t  W25Q_Write(uint32_t addr, const void *buf, uint32_t len);

uint8_t  W25Q_EraseSector(uint32_t addr);       /* 4KB */
uint8_t  W25Q_EraseChip(void);

/* 在最后一个 4KB 扇区做擦除/写入/回读校验，完成后擦除测试扇区 */
uint8_t  W25Q_SelfTest(void);

/* 识别 W25Q 中是否已有 12/16/20px 三套 GBK 字库。
 * bit0=12px, bit1=16px, bit2=20px。 */
uint8_t  W25Q_DetectFonts(void);
uint8_t  W25Q_DetectAsciiFonts(void);
void     W25Q_FontMaskString(uint8_t mask, char *buf, uint8_t len);

#endif /* __W25Q128_H */
