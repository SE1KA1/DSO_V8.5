/**
 * @file usbd_cdc_if.c
 * @brief CDC ACM interface: echoes every received byte back to the PC.
 */
#include "usbd_cdc_if.h"
#include "usbd_core.h"

#define APP_RX_DATA_SIZE 64u
#define APP_TX_DATA_SIZE 64u

extern USBD_HandleTypeDef hUsbDeviceFS;

static uint8_t UserRxBuffer[APP_RX_DATA_SIZE];
static uint8_t UserTxBuffer[APP_TX_DATA_SIZE];

static int8_t CDC_Init(void);
static int8_t CDC_DeInit(void);
static int8_t CDC_Control(uint8_t cmd, uint8_t *pbuf, uint16_t length);
static int8_t CDC_Receive(uint8_t *pbuf, uint32_t *Len);

USBD_CDC_ItfTypeDef USBD_Interface_fops_FS = {
    CDC_Init,
    CDC_DeInit,
    CDC_Control,
    CDC_Receive,
};

static int8_t CDC_Init(void)
{
    (void)USBD_CDC_SetTxBuffer(&hUsbDeviceFS, UserTxBuffer, 0u);
    (void)USBD_CDC_SetRxBuffer(&hUsbDeviceFS, UserRxBuffer);
    (void)USBD_CDC_ReceivePacket(&hUsbDeviceFS);
    return USBD_OK;
}

static int8_t CDC_DeInit(void)
{
    return USBD_OK;
}

static int8_t CDC_Control(uint8_t cmd, uint8_t *pbuf, uint16_t length)
{
    (void)cmd;
    (void)pbuf;
    (void)length;
    return USBD_OK;
}

static int8_t CDC_Receive(uint8_t *pbuf, uint32_t *Len)
{
    uint32_t n = *Len;
    uint32_t i;

    if (n > APP_TX_DATA_SIZE) {
        n = APP_TX_DATA_SIZE;
    }
    for (i = 0u; i < n; i++) {
        UserTxBuffer[i] = pbuf[i];
    }

    (void)USBD_CDC_SetTxBuffer(&hUsbDeviceFS, UserTxBuffer, (uint16_t)n);
    (void)USBD_CDC_TransmitPacket(&hUsbDeviceFS);

    (void)USBD_CDC_SetRxBuffer(&hUsbDeviceFS, UserRxBuffer);
    (void)USBD_CDC_ReceivePacket(&hUsbDeviceFS);
    return USBD_OK;
}
