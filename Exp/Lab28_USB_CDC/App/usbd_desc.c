/**
 * @file usbd_desc.c
 * @brief Minimal USB device descriptors for the CDC ACM enumeration test.
 */
#include "usbd_core.h"
#include "usbd_desc.h"
#include "usbd_conf.h"
#include "usbd_cdc.h"
#include "usbd_ctlreq.h"

#include <stdio.h>
#include <string.h>

#define USBD_VID   0x0483u
#define USBD_PID   0x5740u

static uint8_t s_device_desc[18] = {
    0x12, 0x01,             /* bLength, DEVICE */
    0x00, 0x02,             /* bcdUSB 2.00 */
    0x02, 0x00, 0x00,       /* class/subclass/protocol: CDC */
    0x40,                   /* EP0 max packet */
    (uint8_t)(USBD_VID & 0xFFu), (uint8_t)(USBD_VID >> 8),
    (uint8_t)(USBD_PID & 0xFFu), (uint8_t)(USBD_PID >> 8),
    0x00, 0x02,             /* bcdDevice 2.00 */
    0x01, 0x02, 0x03,       /* iManufacturer/iProduct/iSerial */
    0x01                    /* bNumConfigurations */
};

static uint8_t s_langid[4]  = { 0x04, 0x03, 0x09, 0x04 };
static uint8_t s_manuf[64];
static uint8_t s_product[64];
static uint8_t s_serial[64];
static uint8_t s_config_str[64];
static uint8_t s_if_str[64];

static uint8_t *get_device_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    *length = sizeof(s_device_desc);
    return s_device_desc;
}

static uint8_t *get_langid_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    *length = sizeof(s_langid);
    return s_langid;
}

static uint8_t *get_manuf_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    USBD_GetString((uint8_t *)"DSO Lab", s_manuf, length);
    return s_manuf;
}

static uint8_t *get_product_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    USBD_GetString((uint8_t *)"H743 CDC test", s_product, length);
    return s_product;
}

static uint8_t *get_serial_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    char txt[25];
    volatile uint32_t *uid = (volatile uint32_t *)0x1FF1E800UL;

    (void)speed;
    (void)snprintf(txt, sizeof(txt), "%08lX%08lX",
                   (unsigned long)uid[0], (unsigned long)uid[1]);
    USBD_GetString((uint8_t *)txt, s_serial, length);
    return s_serial;
}

static uint8_t *get_config_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    return USBD_CDC.GetFSConfigDescriptor(length);
}

static uint8_t *get_if_desc(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    USBD_GetString((uint8_t *)"CDC data", s_if_str, length);
    return s_if_str;
}

static uint8_t *get_config_str(USBD_SpeedTypeDef speed, uint16_t *length)
{
    (void)speed;
    USBD_GetString((uint8_t *)"CDC config", s_config_str, length);
    return s_config_str;
}

USBD_DescriptorsTypeDef FS_Desc = {
    get_device_desc,
    get_langid_desc,
    get_manuf_desc,
    get_product_desc,
    get_serial_desc,
    get_config_str,
    get_if_desc,
};
