LAB_NAME    := Lab25_USB_HID
LAB_SOURCES := App/main.c App/usbh_conf.c

REPO          := $(abspath ../..)
USBH_DIR      := $(REPO)/Libraries/STM32_USB_Host_Library
HAL_DIR_EXT   := $(REPO)/Libraries/STM32H7xx_HAL_Driver

LAB_EXTRA_SOURCES := \
    $(USBH_DIR)/Core/Src/usbh_core.c \
    $(USBH_DIR)/Core/Src/usbh_ctlreq.c \
    $(USBH_DIR)/Core/Src/usbh_ioreq.c \
    $(USBH_DIR)/Core/Src/usbh_pipes.c \
    $(USBH_DIR)/Class/HID/Src/usbh_hid.c \
    $(USBH_DIR)/Class/HID/Src/usbh_hid_keybd.c \
    $(USBH_DIR)/Class/HID/Src/usbh_hid_mouse.c \
    $(USBH_DIR)/Class/HID/Src/usbh_hid_parser.c \
    $(HAL_DIR_EXT)/Src/stm32h7xx_hal_hcd.c \
    $(HAL_DIR_EXT)/Src/stm32h7xx_ll_usb.c

LAB_EXTRA_INCLUDES := \
    -I$(USBH_DIR)/Core/Inc \
    -I$(USBH_DIR)/Class/HID/Inc

include ../Common/exp_common.mk
