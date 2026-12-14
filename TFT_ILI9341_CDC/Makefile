# ============================================================================
#  CH32V208WBU6  USB CDC 调试串口范例 —— 命令行编译
#
#  用法：
#      make                      # 生成 obj/TFT_ILI9341_CDC.hex / .bin
#      make clean
#
#  工具链：
#      默认用 PATH 里的 riscv-none-embed-gcc；
#      如果工具链不在 PATH，用 TOOLBIN 指定（注意结尾要带 /），例如：
#      make TOOLBIN=D:/MounRiver/MounRiver_Studio2/toolchain/.../bin/
#
#  本工程也可以直接用 MounRiver Studio 打开 .project 编译。
# ============================================================================

# 默认按 ILI9341 构建；输出文件名固定，便于烧录工具记住路径
TFT_CTRL ?= TFT_CTRL_ILI9341
TARGET  := TFT_ST7796_CDC_Default-ILI9341-320x480

BUILD   := obj
TOOLBIN ?=

CC      := $(TOOLBIN)riscv-none-embed-gcc
OBJCOPY := $(TOOLBIN)riscv-none-embed-objcopy
OBJDUMP := $(TOOLBIN)riscv-none-embed-objdump
SIZE    := $(TOOLBIN)riscv-none-embed-size

ARCH := -march=rv32imac -mabi=ilp32 -mcmodel=medany -msmall-data-limit=8 -mno-save-restore

INC := -IUser -IUser/USB_Device -IUser/tft -IUser/board -IUser/ui -IUser/net -IUser/ETH -IUser/ble -IBLE/HAL -IBLE/LIB -IBLE/APP -IBLE/Profile -ICore -IDebug -IPeripheral/inc -IStartup

CFLAGS := $(ARCH) -Os -ffunction-sections -fdata-sections -fno-common \
          -fsigned-char -g -std=gnu99 -Wall -Wno-missing-braces \
          -DCH32V20x_D8W $(INC)

CFLAGS += -DTFT_CTRL=$(TFT_CTRL)

LDFLAGS := $(ARCH) -Os -nostartfiles -Xlinker --gc-sections \
           -T Ld/Link.ld -Wl,-Map,"$(BUILD)/$(TARGET).map" \
           -L Lib -lwchnet_gcc8 -L BLE/LIB -lwchble_gcc8 \
           --specs=nano.specs --specs=nosys.specs -lm \
           -Xlinker --print-memory-usage

C_SRC := User/main.c \
         User/tft/ili9341.c \
         User/tft/gbk_font.c \
         User/tft/gbk_map.c \
         User/tft/utf8_gbk.c \
         User/board/board_io.c \
         User/board/w25q128.c \
         User/board/sys_time.c \
         User/board/lte_at.c \
         User/board/tof200f.c \
         User/board/label_report.c \
         User/ui/menu.c \
         User/ui/calendar.c \
         User/net/net_app.c \
         User/ble/ble_link.c \
         User/ble/d30_print.c \
         User/ble/utf8_util.c \
         BLE/APP/peripheral.c \
         BLE/Profile/gattprofile.c \
         BLE/Profile/devinfoservice.c \
         BLE/HAL/MCU.c \
         BLE/HAL/RTC.c \
         BLE/HAL/SLEEP.c \
         BLE/HAL/KEY.c \
         BLE/HAL/LED.c \
         User/ETH/eth_driver.c \
         User/tft/font16.c \
         User/tft/font64.c \
         User/cdc_debug.c \
         User/ch32v20x_it.c \
         User/system_ch32v20x.c \
         User/USB_Device/ch32v20x_usbfs_device.c \
         User/USB_Device/usb_desc.c \
         Core/core_riscv.c \
         Debug/debug.c \
         $(wildcard Peripheral/src/*.c)

ASM_SRC := Startup/startup_ch32v20x_D8W.S BLE/LIB/ble_task_scheduler.S

OBJ := $(addprefix $(BUILD)/,$(notdir $(C_SRC:.c=.o))) \
       $(addprefix $(BUILD)/,$(notdir $(ASM_SRC:.S=.o)))

vpath %.c $(sort $(dir $(C_SRC)))
vpath %.S $(sort $(dir $(ASM_SRC)))

.PHONY: all clean

all: $(BUILD)/$(TARGET).hex $(BUILD)/$(TARGET).bin
	@echo.
	@$(SIZE) $(BUILD)/$(TARGET).elf

$(BUILD):
	@if not exist "$(BUILD)" mkdir "$(BUILD)"

$(BUILD)/%.o: %.c | $(BUILD)
	@echo   CC  $(notdir $<)
	@$(CC) -c $(CFLAGS) $< -o $@

$(BUILD)/%.o: %.S | $(BUILD)
	@echo   AS  $(notdir $<)
	@$(CC) -x assembler-with-cpp -c $(CFLAGS) $< -o $@

$(BUILD)/$(TARGET).elf: $(OBJ)
	@echo   LD  $(TARGET).elf
	@$(CC) $(OBJ) $(LDFLAGS) -o $@

$(BUILD)/$(TARGET).hex: $(BUILD)/$(TARGET).elf
	@echo   HEX $(TARGET).hex
	@$(OBJCOPY) -O ihex $< $@

$(BUILD)/$(TARGET).bin: $(BUILD)/$(TARGET).elf
	@echo   BIN $(TARGET).bin
	@$(OBJCOPY) -O binary $< $@

clean:
	@if exist "$(BUILD)" rmdir /s /q "$(BUILD)"
	@echo cleaned
