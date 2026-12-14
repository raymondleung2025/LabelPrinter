/********************************** (C) COPYRIGHT *******************************
* File Name          : utf8_util.c
* Description        : UTF-8 边界工具（全链路统一 UTF-8，本文件不含任何编码表）
*******************************************************************************/
#include "utf8_util.h"

/*********************************************************************
 * @fn      Utf8_TrimTail
 *
 * @brief   把长度截到完整字符边界：末尾若是半个多字节字符，就把它退回
 *
 * @param   buf - 数据   len - 原长度
 *
 * @return  可安全发送的长度
 */
uint16_t Utf8_TrimTail(const uint8_t *buf, uint16_t len)
{
    uint16_t i = len;

    if(len == 0)
    {
        return 0;
    }

    /* 从末尾往回跳过所有 10xxxxxx 续字节 */
    while((i > 0) && ((buf[i - 1] & 0xC0) == 0x80))
    {
        i--;
    }

    if(i == 0)
    {
        return len;
    }

    {
        uint8_t  lead = buf[i - 1];
        uint16_t need = 1;

        if((lead & 0xE0) == 0xC0)      need = 2;
        else if((lead & 0xF0) == 0xE0) need = 3;
        else if((lead & 0xF8) == 0xF0) need = 4;

        if((uint16_t)(len - (i - 1)) >= need)
        {
            return len;                 /* 末尾是完整字符 */
        }
        return (uint16_t)(i - 1);       /* 去掉半个字符 */
    }
}

/*********************************************************************
 * @fn      Utf8_IsValid
 *
 * @brief   整段字节是否是合法 UTF-8
 *
 * @return  1 = 合法
 */
uint8_t Utf8_IsValid(const uint8_t *buf, uint16_t len)
{
    uint16_t i = 0;

    while(i < len)
    {
        uint8_t c = buf[i];

        if(c < 0x80)
        {
            i++;
        }
        else if((c & 0xE0) == 0xC0)
        {
            if(((i + 1) >= len) || ((buf[i + 1] & 0xC0) != 0x80))
            {
                return 0;
            }
            i += 2;
        }
        else if((c & 0xF0) == 0xE0)
        {
            if(((i + 2) >= len) ||
               ((buf[i + 1] & 0xC0) != 0x80) || ((buf[i + 2] & 0xC0) != 0x80))
            {
                return 0;
            }
            i += 3;
        }
        else if((c & 0xF8) == 0xF0)
        {
            if(((i + 3) >= len) ||
               ((buf[i + 1] & 0xC0) != 0x80) || ((buf[i + 2] & 0xC0) != 0x80) ||
               ((buf[i + 3] & 0xC0) != 0x80))
            {
                return 0;
            }
            i += 4;
        }
        else
        {
            return 0;
        }
    }

    return 1;
}
