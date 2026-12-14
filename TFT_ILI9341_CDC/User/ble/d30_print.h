/********************************** (C) COPYRIGHT *******************************
* File Name          : d30_print.h
* Description        : D30 (Phomemo/YACOLAI) 标签打印机 BLE Central 驱动
*                      按 docs/D30_BLE_PROTOCOL.md 实现：
*                      Service FF00 / Write FF02 / Notify FF03 / CCCD 2902
*******************************************************************************/
#ifndef __D30_PRINT_H
#define __D30_PRINT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 触发一次打印：连接 D30 并把本机基本信息打成 96x400 标签。
 * fw_version 由调用方传入（菜单页的 MENU_FW_VERSION）。 */
void        D30_PrintInfo(const char *fw_version);

/* 只重建标签位图，不连接打印机；用于屏幕预览 */
void        D30_BuildPreview(void);

/* 读取逻辑画布 400x96 上的一个点，供屏幕 WYSIWYG 预览 */
uint8_t     D30_PreviewBit(uint16_t lx, uint16_t ly);

/* 菜单/状态页显示用 */
const char *D30_StatusText(void);
const char *D30_DetailLine(uint8_t idx);

/* 快速模式：FF02 改用 Write Without Response，连续发送不等 WRITE_RSP。
 * 默认关闭；开启后可能更快，但 D30 缓冲溢出时可能出现标签缺行。 */
void        D30_SetFastMode(uint8_t on);
uint8_t     D30_FastMode(void);

#ifdef __cplusplus
}
#endif

#endif /* __D30_PRINT_H */
