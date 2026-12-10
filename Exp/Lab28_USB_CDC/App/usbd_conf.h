/**
 * @file usbd_conf.h
 * @brief USB Device library configuration for the Lab28 CDC enumeration test.
 */
#ifndef USBD_CONF_H
#define USBD_CONF_H

#include <stddef.h>
#include <string.h>
#include "stm32h7xx_hal.h"

#define USBD_MAX_NUM_INTERFACES       1
#define USBD_MAX_NUM_CONFIGURATION    1
#define USBD_MAX_STR_DESC_SIZ         0x100
#define USBD_SUPPORT_USER_STRING      0
#define USBD_SELF_POWERED             1
#define USBD_DEBUG_LEVEL              0
#define USBD_LPM_ENABLED              0
#define USBD_CDC_INTERVAL             2000

void *USBD_MallocPool(size_t size);
void USBD_FreePool(void *ptr);
#define USBD_malloc USBD_MallocPool
#define USBD_free   USBD_FreePool
#define USBD_memset memset
#define USBD_memcpy memcpy

#define USBD_UsrLog(...)  do { } while (0)
#define USBD_ErrLog(...)  do { } while (0)
#define USBD_DbgLog(...)  do { } while (0)

#endif /* USBD_CONF_H */
