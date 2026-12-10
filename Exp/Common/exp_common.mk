# Shared GCC build rules for the STM32H743 teaching labs.
# Each lab Makefile sets LAB_NAME / LAB_SOURCES, then includes this file.

EXP_COMMON_DIR := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
EXP_ROOT       := $(abspath $(EXP_COMMON_DIR)/..)
REPO_ROOT      := $(abspath $(EXP_ROOT)/..)
LAB_DIR        := $(CURDIR)

HAL_DIR        := $(REPO_ROOT)/Libraries/STM32H7xx_HAL_Driver
CMSIS_DIR      := $(REPO_ROOT)/Libraries/CMSIS
STARTUP_SRC    := $(CMSIS_DIR)/Device/ST/STM32H7xx/Source/Templates/gcc/startup_stm32h743xx.s
SYSTEM_SRC     := $(CMSIS_DIR)/Device/ST/STM32H7xx/Source/Templates/system_stm32h7xx.c
LDSCRIPT       := $(EXP_COMMON_DIR)/Linker/STM32H743II_FLASH.ld

BUILD_DIR      ?= build
TARGET         ?= $(LAB_NAME)

COMMON_SOURCES := \
    $(EXP_COMMON_DIR)/Src/bsp_led.c \
    $(EXP_COMMON_DIR)/Src/bsp_i2c_soft.c \
    $(EXP_COMMON_DIR)/Src/mcp23017.c \
    $(EXP_COMMON_DIR)/Src/bsp_uart.c \
    $(EXP_COMMON_DIR)/Src/bsp_delay.c \
    $(EXP_COMMON_DIR)/Src/exp_clock.c \
    $(EXP_COMMON_DIR)/Src/exp_board.c \
    $(EXP_COMMON_DIR)/Src/xo2_modea.c \
    $(EXP_COMMON_DIR)/Src/exp_it.c \
    $(EXP_COMMON_DIR)/Src/exp_syscalls.c

HAL_SOURCES := \
    $(HAL_DIR)/Src/stm32h7xx_hal.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_cortex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_rcc.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_rcc_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_gpio.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_uart.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_usart.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_tim.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_tim_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_dma.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_pwr.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_pwr_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_flash.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_flash_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_mdma.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_i2c.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_i2c_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_spi.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_qspi.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_adc.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_adc_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_dac.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_dac_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_rtc.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_rtc_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_sd.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_sd_ex.c \
    $(HAL_DIR)/Src/stm32h7xx_ll_sdmmc.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_sdram.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_sram.c \
    $(HAL_DIR)/Src/stm32h7xx_ll_fmc.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_ltdc.c \
    $(HAL_DIR)/Src/stm32h7xx_hal_dma2d.c

C_SOURCES   := $(LAB_SOURCES) $(LAB_EXTRA_SOURCES) $(COMMON_SOURCES) \
               $(HAL_SOURCES) $(SYSTEM_SRC)
ASM_SOURCES := $(STARTUP_SRC)

C_DEFS      := -DUSE_HAL_DRIVER -DSTM32H743xx $(LAB_EXTRA_DEFS)
C_INCLUDES  := \
    -I$(EXP_COMMON_DIR)/Inc \
    -I$(LAB_DIR)/App \
    -I$(HAL_DIR)/Inc \
    -I$(CMSIS_DIR)/Include \
    -I$(CMSIS_DIR)/Device/ST/STM32H7xx/Include \
    $(LAB_EXTRA_INCLUDES)

MCU         := -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard
OPT         ?= -Og
CFLAGS      := $(MCU) $(C_DEFS) $(C_INCLUDES) $(OPT) -g3 -std=gnu11 \
               -Wall -Wextra -Wno-unused-parameter \
               -ffunction-sections -fdata-sections
LDFLAGS     := $(MCU) -T$(LDSCRIPT) -Wl,--gc-sections \
               -Wl,-Map=$(BUILD_DIR)/$(TARGET).map \
               --specs=nano.specs -u _printf_float
LIBS        := -lc -lm

CC          := arm-none-eabi-gcc
AS          := arm-none-eabi-gcc -x assembler-with-cpp
OBJCOPY     := arm-none-eabi-objcopy
SIZE        := arm-none-eabi-size

# The Ubuntu 16.04 gcc-arm-none-eabi (4.9.3) lacks a usable newlib and does
# not support the Cortex-M7 flags used here.  Require GCC 9+ (Ubuntu 20.04+).
GCC_MAJOR := $(shell $(CC) -dumpversion 2>/dev/null | cut -d. -f1)
ifneq ($(GCC_MAJOR),)
ifeq ($(shell [ $(GCC_MAJOR) -lt 9 ] && echo old),old)
$(error $(CC) $(GCC_MAJOR).x is too old; install GCC 9+ and libnewlib-arm-none-eabi)
endif
endif

OBJECTS     := $(addprefix $(BUILD_DIR)/,$(notdir $(C_SOURCES:.c=.o)))
OBJECTS     += $(addprefix $(BUILD_DIR)/,$(notdir $(ASM_SOURCES:.s=.o)))

vpath %.c $(sort $(dir $(C_SOURCES)))
vpath %.s $(sort $(dir $(ASM_SOURCES)))

.PHONY: all clean size

all: $(BUILD_DIR)/$(TARGET).elf $(BUILD_DIR)/$(TARGET).hex $(BUILD_DIR)/$(TARGET).bin

$(BUILD_DIR)/%.o: %.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.s | $(BUILD_DIR)
	$(AS) $(MCU) -c $< -o $@

$(BUILD_DIR)/$(TARGET).elf: $(OBJECTS) | $(BUILD_DIR)
	$(CC) $(OBJECTS) $(LDFLAGS) $(LIBS) -o $@
	$(SIZE) $@

$(BUILD_DIR)/$(TARGET).hex: $(BUILD_DIR)/$(TARGET).elf
	$(OBJCOPY) -O ihex $< $@

$(BUILD_DIR)/$(TARGET).bin: $(BUILD_DIR)/$(TARGET).elf
	$(OBJCOPY) -O binary -S $< $@

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

size: $(BUILD_DIR)/$(TARGET).elf
	$(SIZE) $<

clean:
	rm -rf $(BUILD_DIR)
