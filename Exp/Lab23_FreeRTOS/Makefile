LAB_NAME    := Lab23_FreeRTOS
LAB_SOURCES := App/main.c

FREERTOS_DIR := $(abspath ../..)/FreeRTOS

LAB_EXTRA_SOURCES := \
    $(FREERTOS_DIR)/tasks.c \
    $(FREERTOS_DIR)/queue.c \
    $(FREERTOS_DIR)/list.c \
    $(FREERTOS_DIR)/timers.c \
    $(FREERTOS_DIR)/portable/MemMang/heap_4.c \
    $(FREERTOS_DIR)/portable/GCC/ARM_CM7/r0p1/port.c

LAB_EXTRA_INCLUDES := \
    -I$(FREERTOS_DIR)/include \
    -I$(FREERTOS_DIR)/portable/GCC/ARM_CM7/r0p1

LAB_EXTRA_DEFS := -DEXP_USE_FREERTOS

include ../Common/exp_common.mk
