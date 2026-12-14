/********************************** (C) COPYRIGHT *******************************
* File Name          : menu.h
* Description        : 竖屏 240x320 上下翻动菜单
*
* 按键（见 board_io.h）：
*   UP     PA6   上移
*   DOWN   PA5   下移
*   OK     PA4   进入/执行
*   CANCEL PA3   返回上一级
*******************************************************************************/
#ifndef __MENU_H
#define __MENU_H

#include "ch32v20x.h"

/* 管脚事件位（与 Board_GetEvents() 一致） */
#define KEY_UP_EVT          (1 << 0)
#define KEY_DOWN_EVT        (1 << 1)
#define KEY_OK_EVT          (1 << 2)
#define KEY_CANCEL_EVT      (1 << 3)

void Menu_Init(void);           /* 清屏 + 画菜单 */
void Menu_Key(uint8_t evt);     /* 传入 Board_GetEvents() 的位图 */
void Menu_Tick(void);           /* 主循环调用：刷新动态页（内部限速） */

#endif /* __MENU_H */
