/**
 * @file usbh_conf.c
 * @brief USB Host low-level glue for the STM32H7 HAL (USB HS + USB3300 ULPI).
 *
 * ULPI pin map (base board):
 *   D0..D3 = PA3 / PB0 / PB1 / PB10
 *   D4..D7 = PB11 / PB12 / PB13 / PB5
 *   CLK    = PA5   (60 MHz from the PHY)
 *   STP    = PC0   DIR = PI11   NXT = PH4
 *
 * The 24 MHz PHY reference and the MIC2025 VBUS switch are on the base board.
 * If the VBUS switch needs a GPIO, define LABH_VBUS_EN_PORT / _PIN in the
 * project (see USBH_LL_DriverVBUS); otherwise VBUS is assumed to be enabled.
 */
#include "usbh_core.h"
#include "usbh_conf.h"
#include "stm32h7xx_hal.h"

#include <string.h>

HCD_HandleTypeDef hhcd;

static uint8_t s_toggle[16];

/* ---- static pool for USBH_malloc ------------------------------------- */
#define USBH_POOL_BYTES 8192u
/* The pool must be 8-byte aligned: class handles are accessed as 32-bit
 * words, and an odd base address (observed 0x20000671) causes unaligned
 * faults inside MSC/HID init. */
static uint8_t  s_pool[USBH_POOL_BYTES] __attribute__((aligned(8)));
static uint32_t s_pool_used;

void *USBH_MallocPool(size_t size)
{
    uint32_t aligned = ((uint32_t)size + 7u) & ~7u;

    if ((s_pool_used + aligned) > USBH_POOL_BYTES) {
        BSP_UART_Printf("[H] pool FAIL size=%u used=%lu/%u\r\n",
                        (unsigned)size, (unsigned long)s_pool_used,
                        (unsigned)USBH_POOL_BYTES);
        return NULL;
    }
    {
        void *p = &s_pool[s_pool_used];
        s_pool_used += aligned;
#if LABH_VERBOSE
        BSP_UART_Printf("[H] pool alloc size=%u used=%lu/%u ptr=%p\r\n",
                        (unsigned)size, (unsigned long)s_pool_used,
                        (unsigned)USBH_POOL_BYTES, p);
#endif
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
#if LABH_USE_HS_ULPI
    hhcd.Instance = USB_OTG_HS;
    hhcd.Init.speed = HCD_SPEED_HIGH;
    hhcd.Init.phy_itface = HCD_PHY_ULPI;
    /* USB3300 CPEN drives the MIC2025 VBUS_EN; the HAL only sets
     * GUSBCFG.ULPIEVBUSD (external VBUS drive) when this is ENABLE. */
    hhcd.Init.use_external_vbus = ENABLE;
#else
    hhcd.Instance = USB_OTG_FS;
    hhcd.Init.speed = HCD_SPEED_FULL;
    hhcd.Init.phy_itface = HCD_PHY_EMBEDDED;
    hhcd.Init.use_external_vbus = DISABLE;   /* VBUS must come from outside */
#endif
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

#if !LABH_USE_HS_ULPI
    /* Host turnaround time.  The HCD driver never programs TRDT, and the
     * reset value (1) is too short for 12 Mbps full-speed devices: SETUP
     * packets end in XACTERR while 1.5 Mbps low-speed devices still work.
     * USBD_FS_TRDT_VALUE (5) is ST's value for a 48 MHz FS PHY. */
    USB_OTG_FS->GUSBCFG =
        (USB_OTG_FS->GUSBCFG & ~USB_OTG_GUSBCFG_TRDT) | (9u << 10);
#endif

    /* Keep only the external-VBUS-drive bit (set by HAL from
     * use_external_vbus).  ULPIEVBUSI is intentionally NOT set: EXTVBUS is
     * wired to the MIC2025 FLG, which reads low, and the core would treat
     * that as "no VBUS" and refuse to drive CPEN. */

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

/* Use the instance actually selected by USBH_LL_Init (FS in the old lab,
 * but this appendix runs OTG_HS/ULPI). */
#define CONF_HPRT0 \
    (*(volatile uint32_t *)((uint32_t)hhcd.Instance + USB_OTG_HOST_PORT_BASE))

USBH_StatusTypeDef USBH_LL_ResetPort(USBH_HandleTypeDef *phost)
{
    HAL_StatusTypeDef st;

    BSP_UART_Printf("[H] LL_ResetPort enter HPRT0=0x%08lX\r\n",
                    (unsigned long)CONF_HPRT0);
    st = HAL_HCD_ResetPort(&hhcd);
    /* USB_ResetPort() drops PRST and returns immediately; a U-disk needs a
     * little recovery time before it can ACK the first SETUP, otherwise the
     * SETUP is NAK'd and the enumeration state machine stalls. */
    HAL_Delay(100u);
    BSP_UART_Printf("[H] LL_ResetPort done st=%u HPRT0=0x%08lX\r\n",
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
#if defined(LABH_VBUS_EN_PORT) && defined(LABH_VBUS_EN_PIN)
    HAL_GPIO_WritePin(LABH_VBUS_EN_PORT, LABH_VBUS_EN_PIN,
                      (state != 0u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
#else
    (void)state;   /* base board drives MIC2025 EN by default */
#endif
    return USBH_OK;
}

USBH_StatusTypeDef USBH_LL_OpenPipe(USBH_HandleTypeDef *phost,
                                    uint8_t pipe_num, uint8_t epnum,
                                    uint8_t dev_address, uint8_t speed,
                                    uint8_t ep_type, uint16_t mps)
{
    HAL_StatusTypeDef st;

    (void)phost;
#if LABH_VERBOSE
    BSP_UART_Printf("[H] OpenPipe ch=%u ep=%02X spd=%u type=%u mps=%u "
                    "lock=%u hcd=%u\r\n",
                    (unsigned)pipe_num, (unsigned)epnum, (unsigned)speed,
                    (unsigned)ep_type, (unsigned)mps,
                    (unsigned)hhcd.Lock, (unsigned)hhcd.State);
#endif
    if (pipe_num >= 15u) {
        BSP_UART_SendString("[H] OpenPipe: invalid channel\r\n");
        return USBH_FAIL;
    }
    s_toggle[pipe_num & 0x0Fu] = 0u;
    st = HAL_HCD_HC_Init(&hhcd, pipe_num, epnum, dev_address,
                         speed, ep_type, mps);
#if LABH_VERBOSE
    BSP_UART_Printf("[H] OpenPipe ch=%u done st=%u\r\n",
                    (unsigned)pipe_num, (unsigned)st);
#endif
    return (st == HAL_OK) ? USBH_OK : USBH_FAIL;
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

#if LABH_USE_HS_ULPI
    if (hcd->Instance != USB_OTG_HS) {
        return;
    }

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_GPIOI_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_ULPI_CLK_ENABLE();

    (void)memset(&gpio, 0, sizeof(gpio));
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF10_OTG2_HS;

    /* D0..D3 */
    gpio.Pin = GPIO_PIN_3;                  /* PA3  ULPI_D0 */
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_10 |
               GPIO_PIN_11 | GPIO_PIN_12 | GPIO_PIN_13 |
               GPIO_PIN_5;                  /* D1,D2,D3,D4,D5,D6,D7 */
    HAL_GPIO_Init(GPIOB, &gpio);

    /* CLK = PA5 (input from the PHY) */
    gpio.Pin = GPIO_PIN_5;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* STP = PC0, NXT = PH4, DIR = PI11 */
    gpio.Pin = GPIO_PIN_0;
    HAL_GPIO_Init(GPIOC, &gpio);
    gpio.Pin = GPIO_PIN_4;
    HAL_GPIO_Init(GPIOH, &gpio);
    gpio.Pin = GPIO_PIN_11;
    HAL_GPIO_Init(GPIOI, &gpio);

#if defined(LABH_VBUS_EN_PORT) && defined(LABH_VBUS_EN_PIN)
    HAL_GPIO_WritePin(LABH_VBUS_EN_PORT, LABH_VBUS_EN_PIN, GPIO_PIN_RESET);
    (void)memset(&gpio, 0, sizeof(gpio));
    gpio.Pin = LABH_VBUS_EN_PIN;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LABH_VBUS_EN_PORT, &gpio);
#endif

    HAL_NVIC_SetPriority(OTG_HS_IRQn, 5u, 0u);
    HAL_NVIC_EnableIRQ(OTG_HS_IRQn);
#else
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
#endif
}

void HAL_HCD_MspDeInit(HCD_HandleTypeDef *hcd)
{
#if LABH_USE_HS_ULPI
    if (hcd->Instance != USB_OTG_HS) {
        return;
    }
    HAL_NVIC_DisableIRQ(OTG_HS_IRQn);
    __HAL_RCC_USB1_OTG_HS_ULPI_CLK_DISABLE();
    __HAL_RCC_USB1_OTG_HS_CLK_DISABLE();
#else
    if (hcd->Instance != USB_OTG_FS) {
        return;
    }
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    __HAL_RCC_USB2_OTG_FS_CLK_DISABLE();
#endif
}

void HAL_HCD_SOF_Callback(HCD_HandleTypeDef *hcd)
{
    if (hcd->pData != NULL) {
        USBH_LL_IncTimer((USBH_HandleTypeDef *)hcd->pData);
    }
}

void HAL_HCD_Connect_Callback(HCD_HandleTypeDef *hcd)
{
    BSP_UART_Printf("[H] HCD connect HPRT0=0x%08lX\r\n",
                    (unsigned long)CONF_HPRT0);
    if (hcd->pData != NULL) {
        (void)USBH_LL_Connect((USBH_HandleTypeDef *)hcd->pData);
    }
}

void HAL_HCD_Disconnect_Callback(HCD_HandleTypeDef *hcd)
{
    if (hcd->pData != NULL) {
        (void)USBH_LL_Disconnect((USBH_HandleTypeDef *)hcd->pData);
    }
}

void HAL_HCD_PortEnabled_Callback(HCD_HandleTypeDef *hcd)
{
    (void)hcd;
}

void HAL_HCD_PortDisabled_Callback(HCD_HandleTypeDef *hcd)
{
    (void)hcd;
}

void OTG_HS_IRQHandler(void)
{
    HAL_HCD_IRQHandler(&hhcd);
}

void OTG_FS_IRQHandler(void)
{
    HAL_HCD_IRQHandler(&hhcd);
}
