LAB_NAME    := Lab28_USB_CDC
LAB_SOURCES := App/main.c App/usbd_conf.c App/usbd_desc.c App/usbd_cdc_if.c

REPO        := $(abspath ../..)
USBD_DIR    := $(REPO)/Libraries/STM32_USB_Device_Library
HAL_DIR_EXT := $(REPO)/Libraries/STM32H7xx_HAL_Driver

LAB_EXTRA_SOURCES := \
    $(USBD_DIR)/Core/Src/usbd_core.c \
    $(USBD_DIR)/Core/Src/usbd_ctlreq.c \
    $(USBD_DIR)/Core/Src/usbd_ioreq.c \
    $(USBD_DIR)/Class/CDC/Src/usbd_cdc.c \
    $(HAL_DIR_EXT)/Src/stm32h7xx_hal_pcd.c \
    $(HAL_DIR_EXT)/Src/stm32h7xx_hal_pcd_ex.c \
    $(HAL_DIR_EXT)/Src/stm32h7xx_ll_usb.c

LAB_EXTRA_INCLUDES := \
    -I$(USBD_DIR)/Core/Inc \
    -I$(USBD_DIR)/Class/CDC/Inc

include ../Common/exp_common.mk
