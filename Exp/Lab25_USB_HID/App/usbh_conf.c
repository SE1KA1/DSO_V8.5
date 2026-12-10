/**
 * @file usbh_conf.c
 * @brief USB Host low-level glue for Lab25 (USB FS embedded PHY, HID).
 *
 * PA11/PA12 = USB_OTG_FS DM/DP.  The core-board Type-C port does not source
 * VBUS, so the keyboard/mouse must get 5 V from a powered hub or a 5 V
 * injection cable; the data lines are the normal FS pair.
 */
#include "usbh_core.h"
#include "usbh_conf.h"
#include "stm32h7xx_hal.h"
#include "bsp_uart.h"

#include <string.h>

HCD_HandleTypeDef hhcd;

static uint8_t s_toggle[16];

/* ---- static pool for USBH_malloc ------------------------------------- */
#define USBH_POOL_BYTES 8192u
/* 8-byte aligned: class handles are accessed as 32-bit words. */
static uint8_t  s_pool[USBH_POOL_BYTES] __attribute__((aligned(8)));
static uint32_t s_pool_used;

void *USBH_MallocPool(size_t size)
{
    uint32_t aligned = ((uint32_t)size + 7u) & ~7u;

    if ((s_pool_used + aligned) > USBH_POOL_BYTES) {
        return NULL;
    }
    {
        void *p = &s_pool[s_pool_used];
        s_pool_used += aligned;
        return p;
    }
}

void USBH_FreePool(void *ptr)
{
    (void)ptr;
}

/* ---- low-level driver ------------------------------------------------ */
USBH_StatusTypeDef USBH_LL_Init(USBH_HandleTypeDef *phost)
{
    (void)memset(&hhcd, 0, sizeof(hhcd));
    hhcd.Instance = USB_OTG_FS;
    hhcd.Init.speed = HCD_SPEED_FULL;
    hhcd.Init.phy_itface = HCD_PHY_EMBEDDED;
    hhcd.Init.use_external_vbus = DISABLE;   /* VBUS must come from outside */
    hhcd.Init.Host_channels = 12u;
    hhcd.Init.dma_enable = DISABLE;
    hhcd.Init.Sof_enable = ENABLE;
    hhcd.Init.low_power_enable = DISABLE;
    hhcd.Init.lpm_enable = DISABLE;
    hhcd.Init.battery_charging_enable = DISABLE;
    hhcd.Init.vbus_sensing_enable = DISABLE;

    if (HAL_HCD_Init(&hhcd) != HAL_OK) {
        return USBH_FAIL;
    }

    hhcd.pData = phost;
    phost->pData = &hhcd;
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_DeInit(USBH_HandleTypeDef *phost)
{
    (void)phost;
    (void)HAL_HCD_DeInit(&hhcd);
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_Start(USBH_HandleTypeDef *phost)
{
    (void)phost;
    return (HAL_HCD_Start(&hhcd) == HAL_OK) ? USBH_OK : USBH_FAIL;
}

USBH_StatusTypeDef USBH_LL_Stop(USBH_HandleTypeDef *phost)
{
    (void)phost;
    return (HAL_HCD_Stop(&hhcd) == HAL_OK) ? USBH_OK : USBH_FAIL;
}

USBH_SpeedTypeDef USBH_LL_GetSpeed(USBH_HandleTypeDef *phost)
{
    (void)phost;
    switch (HAL_HCD_GetCurrentSpeed(&hhcd)) {
    case 0u:  return USBH_SPEED_HIGH;
    case 2u:  return USBH_SPEED_LOW;
    default:  return USBH_SPEED_FULL;
    }
}

#define CONF_HPRT0 \
    (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + USB_OTG_HOST_PORT_BASE))

USBH_StatusTypeDef USBH_LL_ResetPort(USBH_HandleTypeDef *phost)
{
    HAL_StatusTypeDef st;

    BSP_UART_Printf("[Lab25] LL_ResetPort enter HPRT0=0x%08lX\r\n",
                    (unsigned long)CONF_HPRT0);
    st = HAL_HCD_ResetPort(&hhcd);
    BSP_UART_Printf("[Lab25] LL_ResetPort done st=%u HPRT0=0x%08lX\r\n",
                    (unsigned)st, (unsigned long)CONF_HPRT0);
    (void)phost;
    return (st == HAL_OK) ? USBH_OK : USBH_FAIL;
}

uint32_t USBH_LL_GetLastXferSize(USBH_HandleTypeDef *phost, uint8_t pipe)
{
    (void)phost;
    return HAL_HCD_HC_GetXferCount(&hhcd, pipe);
}

USBH_StatusTypeDef USBH_LL_DriverVBUS(USBH_HandleTypeDef *phost, uint8_t state)
{
    (void)phost;
    (void)state;   /* no on-board VBUS switch on the FS path */
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_OpenPipe(USBH_HandleTypeDef *phost,
                                    uint8_t pipe_num, uint8_t epnum,
                                    uint8_t dev_address, uint8_t speed,
                                    uint8_t ep_type, uint16_t mps)
{
    (void)phost;
    s_toggle[pipe_num & 0x0Fu] = 0u;
    return (HAL_HCD_HC_Init(&hhcd, pipe_num, epnum, dev_address,
                            speed, ep_type, mps) == HAL_OK)
               ? USBH_OK : USBH_FAIL;
}

USBH_StatusTypeDef USBH_LL_ClosePipe(USBH_HandleTypeDef *phost, uint8_t pipe)
{
    (void)phost;
    (void)HAL_HCD_HC_Halt(&hhcd, pipe);
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_SubmitURB(USBH_HandleTypeDef *phost, uint8_t pipe,
                                     uint8_t direction, uint8_t ep_type,
                                     uint8_t token, uint8_t *pbuff,
                                     uint16_t length, uint8_t do_ping)
{
    (void)phost;
    return (HAL_HCD_HC_SubmitRequest(&hhcd, pipe, direction, ep_type, token,
                                     pbuff, length, do_ping) == HAL_OK)
               ? USBH_OK : USBH_FAIL;
}

USBH_URBStateTypeDef USBH_LL_GetURBState(USBH_HandleTypeDef *phost,
                                         uint8_t pipe)
{
    (void)phost;
    return (USBH_URBStateTypeDef)HAL_HCD_HC_GetURBState(&hhcd, pipe);
}

USBH_StatusTypeDef USBH_LL_SetToggle(USBH_HandleTypeDef *phost, uint8_t pipe,
                                     uint8_t toggle)
{
    (void)phost;
    s_toggle[pipe & 0x0Fu] = (uint8_t)(toggle & 1u);
    return USBH_OK;
}

uint8_t USBH_LL_GetToggle(USBH_HandleTypeDef *phost, uint8_t pipe)
{
    (void)phost;
    return s_toggle[pipe & 0x0Fu];
}

void USBH_Delay(uint32_t Delay)
{
    HAL_Delay(Delay);
}

/* ---- HAL HCD callbacks ----------------------------------------------- */
void HAL_HCD_MspInit(HCD_HandleTypeDef *hcd)
{
    GPIO_InitTypeDef gpio;

    if (hcd->Instance != USB_OTG_FS) {
        return;
    }

    __HAL_RCC_PWR_CLK_ENABLE();
    /* VDD33USB is supplied externally; enable only the detector. */
    HAL_PWREx_EnableUSBVoltageDetector();

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USB2_OTG_FS_CLK_ENABLE();

    (void)memset(&gpio, 0, sizeof(gpio));
    gpio.Pin = GPIO_PIN_11 | GPIO_PIN_12;   /* DM / DP */
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF10_OTG1_FS;
    HAL_GPIO_Init(GPIOA, &gpio);

    HAL_NVIC_SetPriority(OTG_FS_IRQn, 5u, 0u);
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
}

void HAL_HCD_MspDeInit(HCD_HandleTypeDef *hcd)
{
    if (hcd->Instance != USB_OTG_FS) {
        return;
    }
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    __HAL_RCC_USB2_OTG_FS_CLK_DISABLE();
}

volatile uint32_t g_sof_cnt;

void HAL_HCD_SOF_Callback(HCD_HandleTypeDef *hcd)
{
    g_sof_cnt++;
    if (hcd->pData != NULL) {
        USBH_LL_IncTimer((USBH_HandleTypeDef *)hcd->pData);
    }
}

void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *hcd)
{
    BSP_UART_Printf("[Lab25] HCD connect callback HPRT0=0x%08lX\r\n",
                    (unsigned long)CONF_HPRT0);
    if (hcd->pData != NULL) {
        (void)USBH_LL_Connect((USBH_HandleTypeDef *)hcd->pData);
    }
}

void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *hcd)
{
    BSP_UART_SendString("[Lab25] HCD disconnect callback\r\n");
    if (hcd->pData != NULL) {
        (void)USBH_LL_Disconnect((USBH_HandleTypeDef *)hcd->pData);
    }
}

void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *hcd)
{
    BSP_UART_Printf("[Lab25] HCD port enabled HPRT0=0x%08lX speed=%lu\r\n",
                    (unsigned long)CONF_HPRT0,
                    (unsigned long)HAL_HCD_GetCurrentSpeed(hcd));
}

void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *hcd)
{
    (void)hcd;
    BSP_UART_Printf("[Lab25] HCD port disabled HPRT0=0x%08lX\r\n",
                    (unsigned long)CONF_HPRT0);
}

void OTG_FS_IRQHandler(void)
{
    HAL_HCD_IRQHandler(&hhcd);
}
