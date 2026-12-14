# V3-V2版本的IO变更记录

- 适用工程：`TFT_ILI9341_CDC`
- 适用固件：`V2.0.0`（第 8～11 节补充部分适用 `V2.9.x`）
- 记录日期：`2026-12-10`（补充记录：`2026-12-14`）
- 说明：本记录整理本次按键、蜂鸣器、RJ45 指示灯 IO 变更，最终映射以本文为准。

## 1. IO 变更总表

| 功能 | 旧 IO | 新 IO | 说明 |
|---|---|---|---|
| 按键 UP | PA6 | **PC1** | 与 DOWN 一起从 GPIOA 移到 GPIOC |
| 按键 DOWN | PA5 | **PC0** | 原为 RJ45 Link LED |
| 按键 OK | PA4 | **PD4** | 与 CANCEL 交换了端口 |
| 按键 CANCEL | PA3 | **PA3** | 引脚不变 |
| 蜂鸣器 | PA7 | **PA2** | 当前为有源蜂鸣器，高电平响 |
| RJ45 Link LED | PC0 | **PB0** | 原 PC0 改作 DOWN 按键 |
| RJ45 Data LED | PC1 | **PB1** | 原 PC1 改作 UP 按键 |

最终按键顺序仍为：

```text
bit0 = UP     -> PC1
bit1 = DOWN   -> PC0
bit2 = OK     -> PD4
bit3 = CANCEL -> PA3
```

## 2. 按键

### 2.1 代码位置

- `User/board/board_io.h`
  - `BTN_UP_PORT` / `BTN_UP_PIN`
  - `BTN_DOWN_PORT` / `BTN_DOWN_PIN`
  - `BTN_OK_PORT` / `BTN_OK_PIN`
  - `BTN_CANCEL_PORT` / `BTN_CANCEL_PIN`
  - `BTN_RCC` 同时使能 `GPIOA | GPIOC | GPIOD`
- `User/board/board_io.c`
  - `s_btn_port[]` / `s_btn_pin[]`：逐按键端口和引脚
  - `buttons_init()`：分别初始化 PC1、PC0、PD4、PA3
  - `Board_Poll()`：逐按键使用 `GPIO_ReadInputDataBit()`
- `User/main.c`
  - 启动日志更新为：
    ```text
    [BOARD] keys PC1=UP PC0=DOWN PD4=OK PA3=CANCEL
    ```

### 2.2 注意事项

- 按键仍按“内部上拉、按下接地为低”处理：
  - `BUTTON_ACTIVE_LOW = 1`
- 如果实际按键是“按下接高”，需要把 `BUTTON_ACTIVE_LOW` 改为 `0`。
- PC0/PC1 已从 ETH LED 改为按键，不能再被 ETH LED 推挽输出占用。
- PA2 同时是 `DEBUG_UART2` 的 TX 引脚；当前工程使用 `DEBUG_UART1`（PA9），所以不冲突。若以后切换 `DEBUG_UART2`，需要重新分配蜂鸣器引脚。

## 3. 蜂鸣器

- 旧：`PA7`（原注释中也是 TIM3_CH2）
- 新：`PA2`
- 当前配置：
  - `BUZZER_ACTIVE = 1`
  - 有源蜂鸣器，GPIO 高电平响
- 代码位置：
  - `User/board/board_io.h`：`BUZZER_PORT` / `BUZZER_PIN`
  - `User/board/board_io.c`：`Buzzer_On()` / `Buzzer_Off()`

注意：

- 如果以后改成无源蜂鸣器 `BUZZER_ACTIVE = 0`，原 PWM 实现是按 `PA7/TIM3_CH2` 写的；改到 PA2 后需要重新选择定时器和通道。

## 4. RJ45 指示灯

- 旧：
  - Link LED -> `PC0`
  - Data LED -> `PC1`
- 新：
  - Link LED -> **PB0**
  - Data LED -> **PB1**
- `ETH_LED_ENABLE` 已恢复为 `1`，重新启用 ETH LED 输出。

代码位置：

- `User/ETH/eth_driver.h`
  - `ETH_LED_ENABLE = 1`
- `User/ETH/eth_driver.c`
  - `ETH_LedLinkSet()`：`GPIOB / GPIO_Pin_0`
  - `ETH_LedDataSet()`：`GPIOB / GPIO_Pin_1`
  - `ETH_LedConfiguration()`：初始化 `GPIOB` 的 PB0/PB1

LED 极性：

- 当前代码：
  - `LED_OFF` -> 输出高
  - 点亮 -> 输出低
- 如果实际 RJ45 LED 是高电平点亮，需要把 `SetBits/ResetBits` 两处对调。

## 5. 相关文件清单

```text
User/board/board_io.h
User/board/board_io.c
User/ETH/eth_driver.h
User/ETH/eth_driver.c
User/main.c
User/ui/menu.c
User/ble/d30_print.c
```

## 6. 构建与验证

本次最终版本：`V2.0.0`

构建结果：

```text
FLASH: 269412 B (58.73%)
RAM:   46896 B (71.56%)
HEX:   obj/TFT_ILI9341_CDC.hex
SHA256: 22ABCABE896B59A940C6274E568EC49C9C1E8BF4583C8ABA7CBAFAD442963508
HEX 校验: BadRecords=0, EOF 正常
```

验证状态：

- [x] 编译通过，无警告
- [ ] 四个按键实机方向/功能确认
- [ ] RJ45 Link/Data LED 实机点亮确认
- [ ] 蜂鸣器 PA2 实机响度/极性确认

## 7. 变更结论

本次变更后：

- 四个按键不再集中在 GPIOA，改为 `PC1/PC0/PD4/PA3` 分散布局。
- PC0/PC1 从 RJ45 LED 释放给按键使用。
- RJ45 LED 迁移到 PB0/PB1，并重新启用 ETH LED。
- 蜂鸣器从 PA7 迁移到 PA2。
- 软件按键位序和菜单键值映射保持不变，无需修改菜单逻辑。

---

## 8. W25Q128 外部存储芯片

> 补充记录：2026-12-14，适用固件 `V2.9.x`。以下引脚和参数以当前工程代码为准。

### 8.1 引脚连接

W25Q128 接在 `SPI1` 上，使用软件片选：

| W25Q128 引脚 | CH32V208 引脚 | 说明 |
|---|---|---|
| `/CS` | **PA4** | 软件控制，低电平选中 |
| `CLK` | **PA5** | SPI1_SCK |
| `DO` / `MISO` | **PA6** | 上拉输入 |
| `DI` / `MOSI` | **PA7** | SPI1_MOSI |
| `VCC` | 3.3V | 3.3V 供电 |
| `GND` | GND | 共地 |

注意：

- PA4 在初始化时先输出高电平，避免上电毛刺误选中。
- PA6 配置为 `GPIO_Mode_IPU`，芯片不在位时避免 MISO 悬空。
- 该组引脚不要同时分配给其他 SPI 从设备。

### 8.2 SPI 参数

| 参数 | 当前值 |
|---|---|
| SPI 外设 | `SPI1` |
| 模式 | 主机、全双工 |
| 数据位 | 8 bit |
| CPOL | Low |
| CPHA | 1Edge |
| 位序 | MSB First |
| NSS | 软件控制 |
| 预分频 | `SPI_BaudRatePrescaler_16` |
| 速率 | 代码注释为 **7.5 MHz** |
| DMA | 未使用，查询方式收发 |

### 8.3 芯片参数

| 项目 | 参数 |
|---|---|
| 型号 | W25Q128 / 兼容 16MB SPI Flash |
| 容量 | 16 MB = `0x1000000` |
| 地址宽度 | 24 bit |
| 页大小 | 256 B |
| 扇区大小 | 4 KB |
| JEDEC ID | `0xEF4018`、`0xEF1718` |

### 8.4 驱动使用的命令

| 命令 | 值 | 作用 |
|---|---|---|
| `READ_ID` | `0x9F` | 读 JEDEC ID |
| `READ` | `0x03` | 读数据 |
| `WRITE` | `0x02` | 页编程 |
| `WREN` | `0x06` | 写使能 |
| `RDSR` | `0x05` | 读状态寄存器 |
| `ERASE4K` | `0x20` | 4KB 扇区擦除 |
| `ERASE_CHIP` | `0xC7` | 整片擦除 |

### 8.5 读写约束

- 写入前必须先擦除对应 4KB 扇区。
- 单次页写不能跨 256 字节页边界。
- `W25Q_Write()` 会按 256 字节页自动拆分。
- 每次写/擦除后等待状态寄存器 `SR.bit0` 变为 0。
- 读地址范围必须满足：
  ```text
  addr < 0x1000000
  len <= 0x1000000 - addr
  ```
- 4KB 擦除地址必须 4KB 对齐。

### 8.6 当前字库分区

| 区域 | 起始地址 | 单字大小 | 说明 |
|---|---|---|---|
| GBK 12px | `0x00100000` | 72 B | 12×12 中文 |
| GBK 16px | `0x002A5000` | 128 B | 16×16 中文 |
| GBK 20px | `0x00592000` | 200 B | 20×20 中文 |
| ASCII 12px | `0x00C26000` | 48 B | 12px 英文 |
| ASCII 16px | `0x00C28000` | 80 B | 16px 英文 |
| ASCII 20px | `0x00C2A000` | 120 B | 20px 英文 |

字库识别方式：

- 中文用“中”(`D6D0`)、“国”(`B9FA`) 的前 16 字节做签名。
- ASCII 用 `'A'`、`'0'` 的前 16 字节做签名。
- `W25Q_DetectFonts()` 返回：
  ```text
  bit0 = 12px
  bit1 = 16px
  bit2 = 20px
  ```
- `W25Q_DetectAsciiFonts()` 位定义相同。
- `W25Q_FontMaskString()` 输出 `12+16+20` 或 `none`。

### 8.7 主要 API

| 函数 | 作用 |
|---|---|
| `W25Q_Init()` | 初始化 SPI1 和 CS，读取 JEDEC ID |
| `W25Q_ReadJedecID()` | 读 JEDEC ID |
| `W25Q_IsPresent()` | 判断芯片是否在位 |
| `W25Q_ReadStatus()` | 读状态寄存器 |
| `W25Q_WaitReady()` | 等待写/擦除完成 |
| `W25Q_Read()` | 任意地址读 |
| `W25Q_WritePage()` | 单页写，不能跨页 |
| `W25Q_Write()` | 自动分页写 |
| `W25Q_EraseSector()` | 4KB 扇区擦除 |
| `W25Q_EraseChip()` | 整片擦除 |
| `W25Q_SelfTest()` | 最后一个 4KB 扇区读写校验 |
| `W25Q_DetectFonts()` | 检测中文字库 |
| `W25Q_DetectAsciiFonts()` | 检测 ASCII 字库 |

### 8.8 注意事项

- `W25Q_SelfTest()` 使用最后一个扇区 `0x00FF000`，测试完成后会擦除该扇区。
- 字库存放在外部 W25Q，芯片不在位或字库未烧录时，中文显示会失败或降级。
- 不要对正在执行代码的内部 Flash 做 W25Q 地址操作，两者地址空间独立。
- SPI1 当前只挂 W25Q，若增加其他 SPI1 设备，必须重新分配 CS 并避免总线冲突。

---

## 9. UART4 与 4G 模组通讯协议

### 9.1 物理层

| 项目 | 参数 |
|---|---|
| 模组 | 中移 OneMO ML307N-DL（以 `AT+CGMM` 为准） |
| MCU 串口 | `UART4` |
| MCU TX | **PC10** |
| MCU RX | **PC11** |
| 波特率 | **115200** |
| 数据格式 | 8 数据位、1 停止位、无校验（8N1） |
| 流控 | 无 |
| 电平 | 3.3V TTL |
| 接收方式 | RXNE 中断 + 512 字节环形缓冲 |
| 中断优先级 | 抢占 2，子优先级 2 |

注意：

- PC10 是 MCU 发送，接模组 RX；PC11 是 MCU 接收，接模组 TX。
- 不要接 RS232 电平，模组 AT 口是 3.3V TTL。
- 当前无硬件流控，模组大量输出 URC 时要及时读取。

### 9.2 AT 帧格式

AT 命令为 ASCII 文本，以 `\r\n` 结束：

```text
AT+CMD\r\n
```

模组返回：

```text
\r\n<response>\r\n
OK\r\n
```

或：

```text
ERROR\r\n
+CME ERROR: <err>\r\n
```

当前驱动：

- 上电后先发 `AT` 探测，再发 `ATE0` 关闭回显。
- `LTE_AT_Command()` 负责：
  - 清空接收缓冲；
  - 发送命令并自动追加 `\r\n`；
  - 每 1ms 轮询一次接收环形缓冲；
  - 检测到 `OK` 返回成功；
  - 检测到 `ERROR` / `+CME ERROR` 返回失败；
  - 超时返回失败。
- 单次响应缓存：512 字节。
- 接收环形缓冲：512 字节。
- 支持波特率扫描：
  ```text
  115200, 9600, 38400, 57600, 230400, 460800, 921600
  ```

### 9.3 初始化与身份信息命令

| 命令 | 作用 | 当前用途 |
|---|---|---|
| `AT` | 通讯探测 | 上电握手 |
| `ATE0` | 关闭回显 | 避免响应混入命令 |
| `AT+CGMM` | 模组型号 | 型号识别 |
| `AT+CGMR` | 固件版本 | 版本显示 |
| `AT+CGSN=1` | IMEI | 设备信息 |
| `AT+CIMI` | IMSI | SIM 信息 |
| `AT+CPIN?` | SIM 状态 | 判断 READY |
| `AT+CSQ` | 信号强度 | 顶部信号格 |
| `AT+CEREG?` | LTE 注册状态 | 判断驻网 |
| `AT+CGATT?` | PS 附着状态 | 网络状态 |
| `AT+CGPADDR=1` | PDP 地址 | 获取模组 IP |

### 9.4 网络与数据命令

| 命令 | 作用 |
|---|---|
| `AT+CGATT=1` | 附着 PS 网络 |
| `AT+CGACT=1,1` | 激活 PDP 上下文 |
| `AT+CGPADDR=1` | 查询 PDP IP |
| `AT+CEREG=2` | 打开 TAC/CI 扩展注册信息 |
| `AT+CEREG?` | 读取 TAC、CI |
| `AT+MUESTATS="cell"` | 读取服务小区 MCC/MNC/EARFCN/PCI/RSRP |
| `AT+MUESTATS="radio"` | 读取无线状态和 `last_cellid` |
| `AT+CCLK?` | 读取模组网络时间 |
| `AT+MPING="host",30,1` | Ping 测试 |
| `AT+MIPOPEN=id,"TCP","host",port` | 打开 TCP |
| `AT+MIPSEND=id,len` | 发送 TCP 数据 |
| `AT+MIPRD=id,len` | 读取 TCP 数据 |
| `AT+MIPCLOSE=id` | 关闭 TCP |

TCP 发送流程：

```text
AT+MIPOPEN=0,"TCP","host",80
+MIPOPEN: 0,0

AT+MIPSEND=0,<len>
>
<len 字节数据>
OK

AT+MIPRD=0,2048
+MIPRD: 0,<unread>,<len>,<data>

AT+MIPCLOSE=0
```

注意：

- TCP 数据也可能通过 URC 上报：
  ```text
  +MIPURC: "rtcp",<id>,<len>,<data>
  +MIPURC: "disconn",<id>,<state>
  ```
- `AT+MIPRD` 和 URC 不要同时假设只有一种收包方式。
- 当前心跳上报使用 TCP：
  ```text
  服务器：106.52.59.186:80
  路径：/label-printer/...
  ```

### 9.5 HTTP 客户端命令

模组自带 HTTP 客户端，当前基站地址查询使用该方式：

```text
AT+MHTTPDEL=0

AT+MHTTPCREATE="http://106.52.59.186:80"
+MHTTPCREATE: 0

AT+MHTTPCFG="header",0,"Content-Type: application/x-www-form-urlencoded"

AT+MHTTPCONTENT=0,0,0,"mcc=460&mnc=11&tac=30057&cid=77769634"

AT+MHTTPREQUEST=0,2,0,"/cell2addr"
```

`AT+MHTTPREQUEST` 参数：

```text
0     = HTTP 实例 ID
2     = POST
0     = content 序号
path  = /cell2addr
```

返回 URC：

```text
+MHTTPURC: "header",0,200,<len>,HTTP/1.1 200 OK
+MHTTPURC: "content",0,<len>,<total>,<len>,{"ok":true,...}
```

清理：

```text
AT+MHTTPDEL=0
```

当前服务端接口：

```text
POST http://weiming.ltd/cell2addr
参数：mcc、mnc、tac、cid
```

服务端处理：

```text
OpenCellID 查询 WGS84 经纬度
→ WGS84 转 GCJ-02
→ 高德 /lbs2addr 逆地理编码
→ 返回中文地址
```

如果 OpenCellID 未收录该基站，服务端会尝试用设备公网 IP 做城市级兜底。

**重要注意：**

当前代码中 `AT+MHTTPCREATE` 使用：

```text
http://106.52.59.186:80
```

如果 nginx 只按 `weiming.ltd` 匹配站点，使用 IP 作为 Host 会命中默认策略并返回 444。此时应改为：

```text
AT+MHTTPCREATE="http://weiming.ltd:80"
```

或者在 nginx 的 IP server 块中增加 `/cell2addr` 的 location。

### 9.6 基站信息读取

读取 LTE 小区标识：

```text
AT+CEREG=2
AT+CEREG?
```

返回示例：

```text
+CEREG: 2,1,"7569","04A2ABA2",7,1
```

字段：

```text
TAC = 0x7569     = 30057
CI  = 0x04A2ABA2 = 77769634
```

读取 MCC/MNC：

```text
AT+MUESTATS="cell"
```

返回示例：

```text
+MUESTATS: "scell",4,460,11,1506,,107,-950,-80,-690,110,10
```

关键字段：

```text
MCC   = 460
MNC   = 11
EARFCN = 1506
PCI   = 107
RSRP  = -950 (0.1 dBm)
```

组合后提交给服务端：

```text
mcc=460&mnc=11&tac=30057&cid=77769634
```

### 9.7 时间同步

```text
AT+CCLK?
```

返回格式：

```text
+CCLK: "yy/MM/dd,hh:mm:ss+zz"
```

当前处理：

- 模组返回 UTC 时间；
- 固件加 8 小时转为北京时间；
- 自动处理跨天、跨月、跨年；
- 写入 RTC 后顶部时钟立即更新。

### 9.8 旧版 LBS 命令（当前不再依赖）

```text
AT+MPSRAT="LTE"
AT+MLBSCFG="method",10
AT+MLBSCFG="apikey","..."
AT+MLBSCFG="signen",0
AT+MLBSCFG="nearbtsen",1
AT+MLBSCFG="precision",8
AT+MLBSLOC
```

返回：

```text
+MLBSLOC: <stat>,<longitude>,<latitude>[,<radius>][,<descr>]
```

状态：

```text
100 = 成功
126 = 获取位置失败
```

说明：

- `AT+MLBSLOC` 需要高德 **智能硬件定位** apikey。
- 普通高德 Web服务 Key 不能用于该命令。
- 当前工程已改为读取 MCC/MNC/TAC/CI，再走自建 `/cell2addr`。

### 9.9 UART4 注意事项

- 模组 URC 是异步输出的，不能假设每条命令只返回一条响应。
- `AT+MIPRD`、`+MIPURC`、`+MHTTPURC` 都可能携带数据。
- 长耗时命令必须设置足够超时：
  - `AT+MIPOPEN`：12s
  - HTTP 请求：约 15s
  - LBS：约 15s/次
- 当前 `LTE_AT_Command()` 是阻塞式，等待期间会占用主循环。
- 模组未驻网、SIM 未就绪或天线断开时，命令可能返回 `ERROR` 或超时。
- 顶部信号格使用 `AT+CSQ` 缓存，不在 UI 每秒刷新时发 AT 命令。

---

## 10. UART1 与 TOF200F 激光测距

### 10.1 物理层

| 项目 | 参数 |
|---|---|
| 传感器 | TOF200F 激光测距 |
| MCU 串口 | `USART1` |
| MCU TX | **PA9** |
| MCU RX | **PA10** |
| 波特率 | **115200** |
| 数据格式 | 8N1 |
| 流控 | 无 |
| 电平 | 3.3V TTL |
| 接收方式 | RXNE 中断 + 64 字节环形缓冲 |
| 中断优先级 | 抢占 2，子优先级 3 |

注意：

- PA9/PA10 已分配给 TOF，不要同时打开 `DEBUG_UART1`。
- 当前调试输出走 USB CDC，不占用 UART1。
- 传感器和 MCU 必须共地。

### 10.2 协议类型

TOF200F 使用 **Modbus-RTU**：

```text
从机地址：0x01
功能码：0x03（读保持寄存器）
寄存器：0x0010（距离）
数据长度：1 个寄存器
```

### 10.3 关闭自动连续输出

上电后先写：

```text
01 06 00 05 00 00 99 CB
```

含义：

```text
从机 0x01
功能码 0x06（写单寄存器）
寄存器 0x0005
值 0x0000（关闭连续输出）
CRC = 0xCB99，低字节在前：99 CB
```

发送策略：

- 上电 500ms 后开始；
- 连发 3 次；
- 每次间隔 200ms；
- 成功后丢弃配置阶段回显/自动上报。

### 10.4 距离读取请求

固定请求帧：

```text
01 03 00 10 00 01 85 CF
```

字段：

```text
01      从机地址
03      读保持寄存器
00 10   寄存器地址 0x0010
00 01   读取 1 个寄存器
85 CF   CRC16
```

### 10.5 距离响应帧

固定 7 字节：

```text
01 03 02 HH LL CRCL CRCH
```

字段：

```text
01      从机地址
03      功能码
02      数据字节数
HH LL   距离，高字节在前，单位 mm
CRCL    CRC 低字节
CRCH    CRC 高字节
```

CRC：

- 算法：Modbus CRC16
- 初值：`0xFFFF`
- 多项式：`0xA001`
- 计算范围：前 5 字节
- 低字节先发送

解析规则：

- 帧头必须是 `0x01`；
- 功能码必须是 `0x03`；
- 字节数必须是 `0x02`；
- CRC 必须匹配；
- 距离值 `<= 2000 mm` 才计入有效值。

### 10.6 轮询与滤波

| 参数 | 值 | 说明 |
|---|---|---|
| `TOF_POLL_MS` | 100ms | 每 100ms 发一次读取请求 |
| `TOF_AVG_MS` | 500ms | 每 500ms 计算一次平均值 |
| `TOF_TIMEOUT_MS` | 1000ms | 超过 1s 无有效帧则判定失效 |

流程：

```text
每 100ms 发送一次 01 03 00 10 00 01 85 CF
→ 中断收字节
→ 7 字节帧解析
→ CRC 校验
→ 累加距离
→ 每 500ms 求平均
→ TOF200F_GetDistance() 返回 mm
```

### 10.7 注意事项

- 传感器上电后可能自动连续输出，必须先写 `0x0005=0` 关闭。
- 如果未关闭自动输出，接收缓冲会被周期帧占满，影响请求响应。
- 距离超过 2000mm 的帧会被丢弃。
- 超过 1 秒没有有效帧，`TOF200F_IsValid()` 返回 0。
- 当前没有做多点中值滤波，只做 500ms 算术平均。
- PA9 同时是 USART1_TX，若以后需要调试串口，请改用 USB CDC 或其他 UART。

---

## 11. 本次补充涉及文件

```text
User/board/w25q128.h
User/board/w25q128.c
User/board/lte_at.h
User/board/lte_at.c
User/board/tof200f.h
User/board/tof200f.c
User/board/label_report.c
User/tft/gbk_font.h
User/tft/gbk_font.c
User/main.c
```

