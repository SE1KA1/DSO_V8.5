/**
 * @file usbh_conf.h
 * @brief USB Host library configuration for Lab25 (USB FS host, HID).
 */
#ifndef USBH_CONF_H
#define USBH_CONF_H

#include <stddef.h>
#include <string.h>
#include "stm32h7xx_hal.h"
#include "bsp_uart.h"

#define USBH_MAX_NUM_ENDPOINTS                2
#define USBH_MAX_NUM_INTERFACES               2
#define USBH_MAX_NUM_CONFIGURATION            1
#define USBH_MAX_NUM_SUPPORTED_CLASS          1
#define USBH_MAX_SIZE_CONFIGURATION           0x200
#define USBH_MAX_DATA_BUFFER                  0x200
#define USBH_DEBUG_LEVEL                      0
#define USBH_USE_OS                           0

/* Static pool: the Keil startup heap is only 2 KB, too small for the host
 * stack, and we want the same code to work on both toolchains. */
void *USBH_MallocPool(size_t size);
void USBH_FreePool(void *ptr);
#define USBH_malloc USBH_MallocPool
#define USBH_free   USBH_FreePool
#define USBH_memset memset
#define USBH_memcpy memcpy

/* Route the USB Host library's user log to the UART so enumeration
 * progress is visible without a debugger. */
#define USBH_UsrLog(...)                                                \
    do {                                                                \
        BSP_UART_SendString("[USBH] ");                                 \
        BSP_UART_Printf(__VA_ARGS__);                                   \
        BSP_UART_SendString("\r\n");                                    \
    } while (0)
#define USBH_ErrLog(...)                                                \
    do {                                                                \
        BSP_UART_SendString("[USBH][E] ");                              \
        BSP_UART_Printf(__VA_ARGS__);                                   \
        BSP_UART_SendString("\r\n");                                    \
    } while (0)
#define USBH_DbgLog(...)  do { } while (0)

#endif /* USBH_CONF_H */
