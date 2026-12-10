/**
 * @file main.c
 * @brief Lab28: USB FS CDC ACM enumeration test (core-board port check).
 *
 * The STM32 enumerates as a virtual COM port on the core-board Type-C USB FS
 * connector.  The PC supplies VBUS, so this test does NOT need the external
 * 5 V that the FS host lab requires.  Type characters in the COM terminal:
 * every received byte is echoed back.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include "usbd_core.h"
#include "usbd_cdc.h"
#include "usbd_desc.h"
#include "usbd_cdc_if.h"

#include <string.h>

USBD_HandleTypeDef hUsbDeviceFS;

extern PCD_HandleTypeDef hpcd_USB_OTG_FS;
extern volatile uint32_t g_usb_reset_cnt;
extern volatile uint32_t g_usb_setup_cnt;
extern volatile uint8_t g_usb_last_req;
extern volatile uint8_t g_usb_last_type;

#define LAB28_DCTL (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + 0x804u))
#define LAB28_DSTS (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + 0x808u))

/* USB FS kernel clock: HSI48 (internal 48 MHz RC) for the diagnostic build.
 * PLL3Q was verified ready/selected but the core still stayed in soft reset,
 * so HSI48 is used to rule out the PLL3 path. */
static int usb_clock_48m(void)
{
    RCC_OscInitTypeDef osc;
    RCC_PeriphCLKInitTypeDef pc;

    (void)memset(&osc, 0, sizeof(osc));
    osc.OscillatorType = RCC_OSCILLATORTYPE_HSI48;
    osc.HSI48State = RCC_HSI48_ON;
    osc.PLL.PLLState = RCC_PLL_NONE;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        return -1;
    }

    (void)memset(&pc, 0, sizeof(pc));
    pc.PeriphClockSelection = RCC_PERIPHCLK_USB;
    pc.UsbClockSelection = RCC_USBCLKSOURCE_HSI48;
    return (HAL_RCCEx_PeriphCLKConfig(&pc) == HAL_OK) ? 0 : -2;
}

int main(void)
{
    uint8_t configured = 0u;
    uint32_t last_tick = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab28] USB FS CDC ACM enumeration test\r\n");
    BSP_UART_SendString("[Lab28] PA11/PA12, PC supplies VBUS; "
                        "open the new COM port and type\r\n");

    if (usb_clock_48m() != 0) {
        BSP_UART_SendString("[Lab28] USB 48 MHz clock FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }

    BSP_UART_Printf("[Lab28] RCC_CR=0x%08lX PLL3RDY=%u D2CCIP2R=0x%08lX "
                    "USBSEL=%lu\r\n",
                    (unsigned long)RCC->CR,
                    (unsigned)((RCC->CR & RCC_CR_PLL3RDY) ? 1u : 0u),
                    (unsigned long)RCC->D2CCIP2R,
                    (unsigned long)((RCC->D2CCIP2R & RCC_D2CCIP2R_USBSEL) >>
                                    RCC_D2CCIP2R_USBSEL_Pos));

    if (USBD_Init(&hUsbDeviceFS, &FS_Desc, 0u) != USBD_OK) {
        BSP_UART_SendString("[Lab28] USBD_Init FAILED\r\n");
        for (;;) {
            }
    }
    BSP_UART_Printf("[Lab28] PWR_CR3=0x%08lX USBREGEN=%u USB33RDY=%u\r\n",
                    (unsigned long)PWR->CR3,
                    (unsigned)((PWR->CR3 & PWR_CR3_USBREGEN) ? 1u : 0u),
                    (unsigned)((PWR->CR3 & PWR_CR3_USB33RDY) ? 1u : 0u));

    if (USBD_RegisterClass(&hUsbDeviceFS, USBD_CDC_CLASS) != USBD_OK) {
        BSP_UART_SendString("[Lab28] CDC class register FAILED\r\n");
        for (;;) {
        }
    }
    if (USBD_CDC_RegisterInterface(&hUsbDeviceFS, &USBD_Interface_fops_FS)
            != USBD_OK) {
        BSP_UART_SendString("[Lab28] CDC interface register FAILED\r\n");
        for (;;) {
        }
    }
    if (USBD_Start(&hUsbDeviceFS) != USBD_OK) {
        BSP_UART_SendString("[Lab28] USBD_Start FAILED\r\n");
        for (;;) {
        }
    }

    BSP_UART_Printf("[Lab28] after USBD_Start: inst=%08lX GSNPSID=%08lX "
                    "GRSTCTL=%08lX GCCFG=%08lX GAHBCFG=%08lX DCTL=%08lX\r\n",
                    (unsigned long)(uint32_t)hpcd_USB_OTG_FS.Instance,
                    (unsigned long)USB_OTG_FS->GSNPSID,
                    (unsigned long)USB_OTG_FS->GRSTCTL,
                    (unsigned long)USB_OTG_FS->GCCFG,
                    (unsigned long)USB_OTG_FS->GAHBCFG,
                    (unsigned long)LAB28_DCTL);

    /* Experiment: try GCCFG.PWRDWN = 0 and start the PCD again.  If CSRST
     * then clears, the bit polarity is opposite to the ST FS init code. */
    USB_OTG_FS->GCCFG &= ~USB_OTG_GCCFG_PWRDWN;
    HAL_Delay(10u);
    BSP_UART_Printf("[Lab28] pwr0: GRSTCTL=%08lX GCCFG=%08lX\r\n",
                    (unsigned long)USB_OTG_FS->GRSTCTL,
                    (unsigned long)USB_OTG_FS->GCCFG);
    (void)HAL_PCD_Start(&hpcd_USB_OTG_FS);
    HAL_Delay(10u);
    BSP_UART_Printf("[Lab28] retry start: GAHBCFG=%08lX DCTL=%08lX "
                    "GRSTCTL=%08lX\r\n",
                    (unsigned long)USB_OTG_FS->GAHBCFG,
                    (unsigned long)LAB28_DCTL,
                    (unsigned long)USB_OTG_FS->GRSTCTL);

    /* If the core is still in soft reset, force device mode and pulse CSRST
     * manually, then re-run the device init.  This separates "clock/reset
     * hardware" from "HAL init ordering". */
    if ((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) {
        uint32_t t0 = HAL_GetTick();

        USB_OTG_FS->GUSBCFG |= USB_OTG_GUSBCFG_FDMOD;
        USB_OTG_FS->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
        while (((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) &&
               ((HAL_GetTick() - t0) < 100u)) {
        }
        BSP_UART_Printf("[Lab28] manual reset: GRSTCTL=%08lX\r\n",
                        (unsigned long)USB_OTG_FS->GRSTCTL);
        if ((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) == 0u) {
            (void)USB_DevInit(USB_OTG_FS, hpcd_USB_OTG_FS.Init);
            HAL_PCDEx_SetRxFiFo(&hpcd_USB_OTG_FS, 0x40u);
            HAL_PCDEx_SetTxFiFo(&hpcd_USB_OTG_FS, 0u, 0x40u);
            HAL_PCDEx_SetTxFiFo(&hpcd_USB_OTG_FS, 1u, 0x40u);
            (void)HAL_PCD_Start(&hpcd_USB_OTG_FS);
            HAL_Delay(10u);
            BSP_UART_Printf("[Lab28] manual reinit: GAHBCFG=%08lX "
                            "DCTL=%08lX GRSTCTL=%08lX\r\n",
                            (unsigned long)USB_OTG_FS->GAHBCFG,
                            (unsigned long)LAB28_DCTL,
                            (unsigned long)USB_OTG_FS->GRSTCTL);
        }
    }

    /* The board does not wire OTG_FS VBUS sensing (PA9 is USART1_TX), so
     * force the B-session valid override and make sure the device is not
     * soft-disconnected.  Without a valid session the D+ pull-up stays off
     * and the PC never sends a USB reset. */
    USB_OTG_FS->GOTGCTL |= USB_OTG_GOTGCTL_BVALOEN |
                           USB_OTG_GOTGCTL_BVALOVAL;
    LAB28_DCTL = 0u;
    HAL_Delay(50u);
    BSP_UART_Printf("[Lab28] GOTGCTL=0x%08lX DCTL=0x%08lX GINTSTS=0x%08lX\r\n",
                    (unsigned long)USB_OTG_FS->GOTGCTL,
                    (unsigned long)LAB28_DCTL,
                    (unsigned long)USB_OTG_FS->GINTSTS);

    BSP_UART_SendString("[Lab28] waiting for enumeration (plug USB into PC)\r\n");

    for (;;) {
        if (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) {
            if (configured == 0u) {
                configured = 1u;
                BSP_UART_SendString("[Lab28] enumerated: CDC configured "
                                    "(COM port should appear on the PC)\r\n");
                BSP_LED_On(1);
            }
        } else if (configured != 0u) {
            configured = 0u;
            BSP_UART_SendString("[Lab28] USB disconnected/reset\r\n");
            BSP_LED_Off(1);
        }

        if ((HAL_GetTick() - last_tick) >= 3000u) {
            last_tick = HAL_GetTick();
            BSP_UART_Printf("[Lab28] state=%u pcd=%u rst=%lu setup=%lu "
                            "req=%02X/%02X DCTL=%08lX GINTSTS=%08lX "
                            "DSTS=%08lX GUSBCFG=%08lX GRSTCTL=%08lX "
                            "GCCFG=%08lX GAHBCFG=%08lX\r\n",
                            (unsigned)hUsbDeviceFS.dev_state,
                            (unsigned)hpcd_USB_OTG_FS.State,
                            (unsigned long)g_usb_reset_cnt,
                            (unsigned long)g_usb_setup_cnt,
                            (unsigned)g_usb_last_type,
                            (unsigned)g_usb_last_req,
                            (unsigned long)LAB28_DCTL,
                            (unsigned long)USB_OTG_FS->GINTSTS,
                            (unsigned long)LAB28_DSTS,
                            (unsigned long)USB_OTG_FS->GUSBCFG,
                            (unsigned long)USB_OTG_FS->GRSTCTL,
                            (unsigned long)USB_OTG_FS->GCCFG,
                            (unsigned long)USB_OTG_FS->GAHBCFG);
        }
        HAL_Delay(10u);
    }
}
