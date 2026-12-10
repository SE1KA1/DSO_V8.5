/**
 * @file main.c
 * @brief Lab25: USB Host (FS) + HID keyboard / mouse.
 *
 * PA11/PA12 = USB_OTG_FS DM/DP (embedded PHY).  The FS kernel clock is
 * PLL3Q = 25 MHz / 5 * 96 / 10 = 48 MHz.
 *
 * Plug a USB keyboard or mouse into the core-board USB_FS port through an
 * OTG adapter.  The USB_FS and USB_UART connectors share the same 5 V VBUS
 * rail, which the PC feeds through USB_UART, so VBUS is already present
 * while the serial cable is connected (no extra injection needed).
 *
 * The HID class is polled from the main loop:
 *   - keyboard: key codes, modifiers, ASCII of the first key, Caps state;
 *   - mouse: dx / dy / buttons, printed only on change.
 * BG LEDs: LED1 any key, LED2 Caps, LED3 Shift, LED4 mouse button,
 *          LED5..7 last key low 3 bits, LED8 1 Hz heartbeat.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include "usbh_core.h"
#include "usbh_hid.h"
#include "usbh_conf.h"
#include "stm32h7xx_ll_usb.h"

#include <string.h>

/* Set to 1 only while debugging the USB core/HID transport: it enables the
 * per-2 s register dumps and channel-state logs, which are far too chatty
 * for a normal lab run. */
#ifndef LAB25_VERBOSE
#define LAB25_VERBOSE 0
#endif

/* Keep a compact mouse diagnostic on (state/FIFO/raw GET_REPORT) while the
 * mouse path is being brought up; set to 0 once mouse acceptance passes. */
#ifndef LAB25_MOUSE_DIAG
#define LAB25_MOUSE_DIAG 0
#endif

USBH_HandleTypeDef hUsbHostFS;

extern HCD_HandleTypeDef hhcd;
extern volatile uint32_t g_sof_cnt;

/* Strong override of the library's __weak HID report callback: counts
 * completed interrupt-IN reports, i.e. reports the keyboard/mouse actually
 * sent (independent of our decoding). */
volatile uint32_t g_hid_evt;

void USBH_HID_EventCallback(USBH_HandleTypeDef *phost)
{
    (void)phost;
    g_hid_evt++;
}

/* HPRT0 is not a struct field in the trimmed CMSIS header; it sits at
 * offset 0x440 in the OTG global register block for both FS and HS. */
#define LAB25_HPRT0 \
    (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + USB_OTG_HOST_PORT_BASE))
#define LAB25_PCGCCTL \
    (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + 0xE00u))
#define LAB25_HCFG   (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + 0x400u))
#define LAB25_HFIR   (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + 0x404u))
#define LAB25_HAINT  (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + 0x414u))
#define LAB25_GINTMSK (*(volatile uint32_t *)((uint32_t)USB_OTG_FS + 0x18u))

#define KEY_CAPS_LOCK_CODE  0x39u   /* HID usage; the library header's macro
                                     * for this key is malformed, so use the
                                     * raw code instead. */

/* Print the host-side state that decides whether a device can be seen:
 * CMOD (0=host), A-session valid, VBUS detect, port connect/enable. */
static void hcd_dump(const char *tag)
{
    uint32_t hprt = LAB25_HPRT0;
    uint32_t gint = USB_OTG_FS->GINTSTS;
    uint32_t gusb = USB_OTG_FS->GUSBCFG;
    uint32_t gotg = USB_OTG_FS->GOTGCTL;
    uint32_t gccf = USB_OTG_FS->GCCFG;
    uint32_t grst = USB_OTG_FS->GRSTCTL;

    BSP_UART_Printf("[Lab25] %s hcd=%u cmod=%u fhmod=%u fdmod=%u "
                    "GUSBCFG=%08lX GINTSTS=%08lX GRSTCTL=%08lX CSRST=%u "
                    "AHBIDL=%u GOTGCTL=%08lX ASVLD=%u BSVLD=%u "
                    "GCCFG=%08lX VBDEN=%u PWRDWN=%u\r\n",
                    tag,
                    (unsigned)hhcd.State,
                    (unsigned)((gint & USB_OTG_GINTSTS_CMOD) ? 1u : 0u),
                    (unsigned)((gusb & USB_OTG_GUSBCFG_FHMOD) ? 1u : 0u),
                    (unsigned)((gusb & USB_OTG_GUSBCFG_FDMOD) ? 1u : 0u),
                    (unsigned long)gusb,
                    (unsigned long)gint,
                    (unsigned long)grst,
                    (unsigned)((grst & USB_OTG_GRSTCTL_CSRST) ? 1u : 0u),
                    (unsigned)((grst & USB_OTG_GRSTCTL_AHBIDL) ? 1u : 0u),
                    (unsigned long)gotg,
                    (unsigned)((gotg & USB_OTG_GOTGCTL_ASVLD) ? 1u : 0u),
                    (unsigned)((gotg & USB_OTG_GOTGCTL_BSESVLD) ? 1u : 0u),
                    (unsigned long)gccf,
                    (unsigned)((gccf & USB_OTG_GCCFG_VBDEN) ? 1u : 0u),
                    (unsigned)((gccf & USB_OTG_GCCFG_PWRDWN) ? 1u : 0u));

    BSP_UART_Printf("[Lab25] %s PWR_CR3=0x%08lX USBREGEN=%u USB33RDY=%u "
                    "USB33DEN=%u PCGCCTL=0x%08lX\r\n",
                    tag,
                    (unsigned long)PWR->CR3,
                    (unsigned)((PWR->CR3 & PWR_CR3_USBREGEN) ? 1u : 0u),
                    (unsigned)((PWR->CR3 & PWR_CR3_USB33RDY) ? 1u : 0u),
                    (unsigned)((PWR->CR3 & PWR_CR3_USB33DEN) ? 1u : 0u),
                    (unsigned long)LAB25_PCGCCTL);

    BSP_UART_Printf("[Lab25] %s HPRT0=%08lX PCSTS=%u PCDET=%u PENA=%u "
                    "PENCHNG=%u PRES=%u PLSTS=%lu PPWR=%u PSPD=%lu\r\n",
                    tag,
                    (unsigned long)hprt,
                    (unsigned)((hprt & USB_OTG_HPRT_PCSTS) ? 1u : 0u),
                    (unsigned)((hprt & USB_OTG_HPRT_PCDET) ? 1u : 0u),
                    (unsigned)((hprt & USB_OTG_HPRT_PENA) ? 1u : 0u),
                    (unsigned)((hprt & USB_OTG_HPRT_PENCHNG) ? 1u : 0u),
                    (unsigned)((hprt & USB_OTG_HPRT_PRST) ? 1u : 0u),
                    (unsigned long)((hprt & USB_OTG_HPRT_PLSTS) >>
                                    USB_OTG_HPRT_PLSTS_Pos),
                    (unsigned)((hprt & USB_OTG_HPRT_PPWR) ? 1u : 0u),
                    (unsigned long)((hprt & USB_OTG_HPRT_PSPD) >>
                                    USB_OTG_HPRT_PSPD_Pos));
}

/* USB FS kernel clock: HSI48.  PLL3Q was tried first and the FS core stayed
 * in soft reset (same symptom as the Lab28 PLL3Q experiment), so HSI48 is
 * used to prove whether the 48 MHz source is the blocker.  For a production
 * build, switch back to PLL3Q after this is understood. */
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

/* ---- keyboard -------------------------------------------------------- */
static HID_KEYBD_Info_TypeDef s_prev_kbd;
static uint8_t  s_kbd_valid;
static uint8_t  s_caps;
static uint32_t s_key_events;
static uint8_t  s_last_key;

static uint8_t kbd_any_key(const HID_KEYBD_Info_TypeDef *k)
{
    if (k->keys[0] != 0u || k->keys[1] != 0u || k->keys[2] != 0u ||
        k->keys[3] != 0u || k->keys[4] != 0u || k->keys[5] != 0u) {
        return 1u;
    }
    return 0u;
}

static uint8_t kbd_has_key(const HID_KEYBD_Info_TypeDef *k, uint8_t code)
{
    uint8_t i;

    for (i = 0u; i < 6u; i++) {
        if (k->keys[i] == code) {
            return 1u;
        }
    }
    return 0u;
}

static uint8_t kbd_shift(const HID_KEYBD_Info_TypeDef *k)
{
    return (uint8_t)(k->lshift || k->rshift);
}

static void kbd_print(const HID_KEYBD_Info_TypeDef *k)
{
    uint8_t asc = 0u;
    uint8_t mods = (uint8_t)((k->lctrl  ? 0x01u : 0u) |
                             (k->lshift ? 0x02u : 0u) |
                             (k->lalt   ? 0x04u : 0u) |
                             (k->lgui   ? 0x08u : 0u) |
                             (k->rctrl  ? 0x10u : 0u) |
                             (k->rshift ? 0x20u : 0u) |
                             (k->ralt   ? 0x40u : 0u) |
                             (k->rgui   ? 0x80u : 0u));

    if (k->keys[0] >= 0x04u && k->keys[0] <= 0xE7u) {
        asc = USBH_HID_GetASCIICode((HID_KEYBD_Info_TypeDef *)k);
    }

    BSP_UART_Printf("[Lab25] kbd mod=%02X keys=%02X %02X %02X %02X %02X %02X "
                    "ascii=0x%02X %c\r\n",
                    (unsigned)mods,
                    (unsigned)k->keys[0], (unsigned)k->keys[1],
                    (unsigned)k->keys[2], (unsigned)k->keys[3],
                    (unsigned)k->keys[4], (unsigned)k->keys[5],
                    (unsigned)asc,
                    (asc >= 0x20u && asc < 0x7Fu) ? (char)asc : '.');
}

static void kbd_poll(void)
{
    HID_KEYBD_Info_TypeDef *info = USBH_HID_GetKeybdInfo(&hUsbHostFS);

    if (info == NULL) {
        return;
    }

    if (s_kbd_valid != 0u && kbd_has_key(info, KEY_CAPS_LOCK_CODE) != 0u &&
        kbd_has_key(&s_prev_kbd, KEY_CAPS_LOCK_CODE) == 0u) {
        s_caps ^= 1u;
        BSP_UART_Printf("[Lab25] Caps Lock -> %s\r\n",
                        (s_caps != 0u) ? "ON" : "OFF");
    }

    if (info->keys[0] != 0u) {
        s_last_key = info->keys[0];
    }

    if (s_kbd_valid == 0u ||
        memcmp(info->keys, s_prev_kbd.keys, sizeof(info->keys)) != 0 ||
        info->lctrl != s_prev_kbd.lctrl ||
        info->lshift != s_prev_kbd.lshift ||
        info->lalt != s_prev_kbd.lalt ||
        info->lgui != s_prev_kbd.lgui ||
        info->rctrl != s_prev_kbd.rctrl ||
        info->rshift != s_prev_kbd.rshift ||
        info->ralt != s_prev_kbd.ralt ||
        info->rgui != s_prev_kbd.rgui) {
        s_kbd_valid = 1u;
        s_key_events++;
        memcpy(&s_prev_kbd, info, sizeof(s_prev_kbd));
        kbd_print(info);
    }
}

/* ---- mouse ----------------------------------------------------------- */
static uint32_t s_mouse_events;
static uint8_t  s_mouse_btn_last;
static uint8_t  s_mouse_pressed;

static void mouse_poll(void)
{
    HID_MOUSE_Info_TypeDef *m = USBH_HID_GetMouseInfo(&hUsbHostFS);
    int dx;
    int dy;
    uint8_t buttons;

    if (m == NULL) {
        return;
    }

    dx = (int)(int8_t)m->x;
    dy = (int)(int8_t)m->y;
    buttons = (uint8_t)((m->buttons[0] ? 0x01u : 0u) |
                        (m->buttons[1] ? 0x02u : 0u) |
                        (m->buttons[2] ? 0x04u : 0u));

    s_mouse_pressed = (buttons != 0u) ? 1u : 0u;

    if (dx != 0 || dy != 0 || buttons != s_mouse_btn_last) {
        s_mouse_btn_last = buttons;
        s_mouse_events++;
        BSP_UART_Printf("[Lab25] mouse dx=%d dy=%d buttons=0x%02X\r\n",
                        dx, dy, (unsigned)buttons);
    }
}

/* ---- USB host user callback ------------------------------------------ */
static void USBH_UserProcess(USBH_HandleTypeDef *phost, uint8_t id)
{
    (void)phost;
    switch (id) {
    case HOST_USER_CONNECTION:
        BSP_UART_SendString("[Lab25] USB device connected\r\n");
        break;
    case HOST_USER_DISCONNECTION:
        BSP_UART_SendString("[Lab25] USB device disconnected\r\n");
        s_kbd_valid = 0u;
        s_mouse_pressed = 0u;
        s_mouse_btn_last = 0u;
        break;
    case HOST_USER_CLASS_ACTIVE:
    {
        /* USBH_HID_GetDeviceType() only works once gState == HOST_CLASS;
         * this notification fires just before that, so read the interface
         * protocol from the configuration descriptor instead. */
        uint8_t proto = phost->device.CfgDesc.Itf_Desc
                            [phost->device.current_interface]
                            .bInterfaceProtocol;

        BSP_UART_Printf("[Lab25] HID class active: %s, poll=%u ms\r\n",
                        (proto == HID_KEYBRD_BOOT_CODE) ? "KEYBOARD" :
                        (proto == HID_MOUSE_BOOT_CODE)  ? "MOUSE"
                                                        : "UNKNOWN",
                        (unsigned)USBH_HID_GetPollInterval(phost));
        break;
    }
    case HOST_USER_UNRECOVERED_ERROR:
        BSP_UART_SendString("[Lab25] USB unrecovered error\r\n");
        break;
    default:
        break;
    }
}

int main(void)
{
    uint8_t last_mask = 0xFFu;
    uint32_t last_tick = 0u;
    uint32_t last_dump = 0u;
    uint32_t last_hb = 0u;
    uint8_t hb = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab25] USB Host FS + HID keyboard/mouse\r\n");
    BSP_UART_SendString("[Lab25] PA11/PA12 embedded PHY, 12 Mbps; "
                        "VBUS is shared with USB_UART\r\n");

    if (usb_clock_48m() != 0) {
        BSP_UART_SendString("[Lab25] USB 48 MHz clock FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }
    __HAL_RCC_USB2_OTG_FS_CLK_ENABLE();
    BSP_UART_Printf("[Lab25] GSNPSID=0x%08lX (OTG core id)\r\n",
                    (unsigned long)USB_OTG_FS->GSNPSID);
    BSP_UART_Printf("[Lab25] RCC_CR=0x%08lX PLL3RDY=%u D2CCIP2R=0x%08lX "
                    "USBSEL=%lu\r\n",
                    (unsigned long)RCC->CR,
                    (unsigned)((RCC->CR & RCC_CR_PLL3RDY) ? 1u : 0u),
                    (unsigned long)RCC->D2CCIP2R,
                    (unsigned long)((RCC->D2CCIP2R & RCC_D2CCIP2R_USBSEL) >>
                                    RCC_D2CCIP2R_USBSEL_Pos));

    /* The HAL FS init performs USB_CoreReset() before it sets
     * GCCFG.PWRDWN, i.e. the reset runs while the transceiver is still
     * powered down and CSRST never clears on this board.  Pre-select host
     * mode and power the PHY up before USBH_Init, so the HAL's reset runs
     * with the transceiver awake. */
    USB_OTG_FS->GUSBCFG |= USB_OTG_GUSBCFG_FHMOD;
    USB_OTG_FS->GCCFG |= USB_OTG_GCCFG_PWRDWN;
    BSP_UART_Printf("[Lab25] pre-init: GUSBCFG=0x%08lX GCCFG=0x%08lX "
                    "GRSTCTL=0x%08lX PCGCCTL=0x%08lX\r\n",
                    (unsigned long)USB_OTG_FS->GUSBCFG,
                    (unsigned long)USB_OTG_FS->GCCFG,
                    (unsigned long)USB_OTG_FS->GRSTCTL,
                    (unsigned long)LAB25_PCGCCTL);
    HAL_Delay(5u);

    /* Reset test before any HAL init: PHY clock domain restarted, PHY
     * powered, host mode selected.  If this also never clears, the core
     * is not getting its PHY clock at all. */
    LAB25_PCGCCTL = 0u;
    USB_OTG_FS->GCCFG = USB_OTG_GCCFG_PWRDWN;
    USB_OTG_FS->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
    {
        uint32_t t0 = HAL_GetTick();

        while (((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) &&
               ((HAL_GetTick() - t0) < 100u)) {
        }
    }
    BSP_UART_Printf("[Lab25] pre-HAL reset test: GRSTCTL=0x%08lX CSRST=%u "
                    "PCGCCTL=0x%08lX\r\n",
                    (unsigned long)USB_OTG_FS->GRSTCTL,
                    (unsigned)((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST)
                                   ? 1u : 0u),
                    (unsigned long)LAB25_PCGCCTL);

    if (USBH_Init(&hUsbHostFS, USBH_UserProcess, 0u) != USBH_OK) {
        BSP_UART_SendString("[Lab25] USBH_Init FAILED\r\n");
        for (;;) {
        }
    }
    if (USBH_RegisterClass(&hUsbHostFS, USBH_HID_CLASS) != USBH_OK) {
        BSP_UART_SendString("[Lab25] HID class register FAILED\r\n");
        for (;;) {
        }
    }
    if (USBH_Start(&hUsbHostFS) != USBH_OK) {
        BSP_UART_SendString("[Lab25] USBH_Start FAILED\r\n");
        for (;;) {
        }
    }

    hcd_dump("after start");

    /* The FS core can stay in soft reset after the HAL's first reset pulse
     * (the PHY is still powered down at that moment).  Lab28 escaped it with
     * a second CSRST pulse; do the same, then re-run the host init. */
    if ((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) {
        uint32_t t0;

        BSP_UART_SendString("[Lab25] CSRST still set -> manual reset pulse\r\n");
        USB_OTG_FS->GUSBCFG |= USB_OTG_GUSBCFG_FHMOD;
        USB_OTG_FS->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
        t0 = HAL_GetTick();
        while (((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) &&
               ((HAL_GetTick() - t0) < 100u)) {
        }
        hcd_dump("after manual reset");

        if ((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) == 0u) {
            (void)HAL_HCD_DeInit(&hhcd);
            HAL_Delay(5u);
            if (HAL_HCD_Init(&hhcd) == HAL_OK) {
                (void)HAL_HCD_Start(&hhcd);
                HAL_Delay(10u);
            }
            hcd_dump("after reinit");
        } else {
            /* Still stuck in host mode: pulse the reset in device mode once.
             * If this clears it, the host-mode PHY path (session/CC) is the
             * blocker; if not, the core clock/reset itself is broken. */
            BSP_UART_SendString("[Lab25] host pulse failed; device-mode "
                                "pulse (diagnostic)\r\n");
            USB_OTG_FS->GUSBCFG &= ~USB_OTG_GUSBCFG_FHMOD;
            USB_OTG_FS->GUSBCFG |= USB_OTG_GUSBCFG_FDMOD;
            LAB25_PCGCCTL = 0u;
            USB_OTG_FS->GCCFG = USB_OTG_GCCFG_PWRDWN;
            USB_OTG_FS->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
            t0 = HAL_GetTick();
            while (((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) &&
                   ((HAL_GetTick() - t0) < 100u)) {
            }
            hcd_dump("device-mode pulse");

            if ((USB_OTG_FS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) == 0u) {
                BSP_UART_SendString("[Lab25] device-mode reset OK -> "
                                    "host-mode hardware path is the blocker\r\n");
                USB_OTG_FS->GUSBCFG &= ~USB_OTG_GUSBCFG_FDMOD;
                USB_OTG_FS->GUSBCFG |= USB_OTG_GUSBCFG_FHMOD;
                (void)HAL_HCD_DeInit(&hhcd);
                HAL_Delay(5u);
                if (HAL_HCD_Init(&hhcd) == HAL_OK) {
                    (void)HAL_HCD_Start(&hhcd);
                    HAL_Delay(10u);
                }
                hcd_dump("host reinit after device pulse");
            } else {
                /* Last control: run the real device init (same call Lab28
                 * uses) and see whether the core can reset at all. */
                USB_OTG_CfgTypeDef cfg = {0};

                BSP_UART_SendString("[Lab25] device init control "
                                    "(USB_DevInit)\r\n");
                cfg.dev_endpoints = 9u;
                cfg.speed = USB_OTG_SPEED_FULL;
                cfg.dma_enable = DISABLE;
                cfg.phy_itface = USB_OTG_EMBEDDED_PHY;
                cfg.Sof_enable = DISABLE;
                cfg.low_power_enable = DISABLE;
                cfg.lpm_enable = DISABLE;
                cfg.battery_charging_enable = DISABLE;
                cfg.vbus_sensing_enable = DISABLE;
                cfg.use_dedicated_ep1 = DISABLE;
                (void)USB_DevInit(USB_OTG_FS, cfg);
                hcd_dump("after USB_DevInit control");
            }
        }
    }

    /* Host needs an A-session.  If VBUS sensing does not report one (the
     * board's Type-C CC may be device-side), force the A-session override
     * and see whether the port starts detecting a device. */
    BSP_UART_Printf("[Lab25] force A-session: ASVLD was %u\r\n",
                    (unsigned)((USB_OTG_FS->GOTGCTL & USB_OTG_GOTGCTL_ASVLD)
                                   ? 1u : 0u));
    USB_OTG_FS->GOTGCTL |= USB_OTG_GOTGCTL_AVALOEN |
                           USB_OTG_GOTGCTL_AVALOVAL;
    HAL_Delay(10u);
    hcd_dump("A-session forced");

    BSP_UART_SendString("[Lab25] waiting for a keyboard/mouse "
                        "(plug into the USB_FS port)\r\n");

    for (;;) {
        uint8_t mask = 0u;

        (void)USBH_Process(&hUsbHostFS);

        if (hUsbHostFS.gState == HOST_CLASS) {
            HID_TypeTypeDef type = USBH_HID_GetDeviceType(&hUsbHostFS);

            if (type == HID_KEYBOARD) {
                kbd_poll();
            } else if (type == HID_MOUSE) {
                mouse_poll();
            } else {
                (void)USBH_HID_GetKeybdInfo(&hUsbHostFS);
                (void)USBH_HID_GetMouseInfo(&hUsbHostFS);
            }
        }

#if LAB25_VERBOSE
        /* Log HID host-channel state transitions (NAK -> XFRC when a key
         * report actually completes). */
        {
            static uint8_t last_hc_state = 0xFFu;
            static uint8_t last_hc_urb = 0xFFu;
            uint8_t hc_state = hhcd.hc[2].state;
            uint8_t hc_urb = hhcd.hc[2].urb_state;

            if ((hUsbHostFS.gState == HOST_CLASS) &&
                (hc_state != last_hc_state || hc_urb != last_hc_urb)) {
                last_hc_state = hc_state;
                last_hc_urb = hc_urb;
                BSP_UART_Printf("[Lab25] hc2chg st=%u urb=%u cnt=%lu "
                                "evt=%lu\r\n",
                                (unsigned)hc_state, (unsigned)hc_urb,
                                (unsigned long)hhcd.hc[2].xfer_count,
                                (unsigned long)g_hid_evt);
            }
        }

        /* Fallback probe: ask the keyboard for its current report over the
         * control endpoint every 500 ms.  This is independent of the
         * interrupt-IN path, so it shows whether the device has key data at
         * all. */
        if ((hUsbHostFS.gState == HOST_CLASS) &&
            (hUsbHostFS.pActiveClass != NULL) &&
            (USBH_HID_GetDeviceType(&hUsbHostFS) == HID_KEYBOARD)) {
            static uint32_t last_probe;

            if ((HAL_GetTick() - last_probe) >= 500u) {
                uint8_t rep[8];
                USBH_StatusTypeDef ps;

                (void)memset(rep, 0, sizeof(rep));
                ps = USBH_HID_GetReport(&hUsbHostFS, 0x01, 0, rep,
                                        sizeof(rep));
                if (ps != USBH_BUSY) {
                    last_probe = HAL_GetTick();
                    BSP_UART_Printf("[Lab25] probe st=%u rep=%02X %02X %02X "
                                    "%02X %02X %02X %02X %02X\r\n",
                                    (unsigned)ps,
                                    (unsigned)rep[0], (unsigned)rep[1],
                                    (unsigned)rep[2], (unsigned)rep[3],
                                    (unsigned)rep[4], (unsigned)rep[5],
                                    (unsigned)rep[6], (unsigned)rep[7]);
                }
            }
        }
#endif /* LAB25_VERBOSE */

#if LAB25_MOUSE_DIAG
        /* Mouse-focused diagnostics: HID handle state plus a control
         * GET_REPORT probe, independent of the interrupt-IN path. */
        if ((hUsbHostFS.gState == HOST_CLASS) &&
            (hUsbHostFS.pActiveClass != NULL) &&
            (hUsbHostFS.pActiveClass->pData != NULL) &&
            (USBH_HID_GetDeviceType(&hUsbHostFS) == HID_MOUSE)) {
            static uint32_t last_mouse_diag;
            HID_HandleTypeDef *hid =
                (HID_HandleTypeDef *)hUsbHostFS.pActiveClass->pData;

            if ((HAL_GetTick() - last_mouse_diag) >= 2000u) {
                last_mouse_diag = HAL_GetTick();
                BSP_UART_Printf("[Lab25] mouse st=%u len=%u ready=%u "
                                "fifo=%u/%u inpipe=%u urb=%u evt=%lu\r\n",
                                (unsigned)hid->state,
                                (unsigned)hid->length,
                                (unsigned)hid->DataReady,
                                (unsigned)hid->fifo.head,
                                (unsigned)hid->fifo.tail,
                                (unsigned)hid->InPipe,
                                (unsigned)USBH_LL_GetURBState(
                                    &hUsbHostFS, hid->InPipe),
                                (unsigned long)g_hid_evt);
            }
        }
#endif /* LAB25_MOUSE_DIAG */

        /* Heartbeat: 1 Hz on LED8. */
        if ((HAL_GetTick() - last_hb) >= 500u) {
            last_hb = HAL_GetTick();
            hb ^= 1u;
        }

        /* LED1 any key, LED2 Caps, LED3 Shift, LED4 mouse button,
         * LED5..7 last key low 3 bits, LED8 heartbeat. */
        if (s_kbd_valid != 0u && kbd_any_key(&s_prev_kbd) != 0u) {
            mask |= 0x01u;
        }
        if (s_caps != 0u) {
            mask |= 0x02u;
        }
        if (s_kbd_valid != 0u && kbd_shift(&s_prev_kbd) != 0u) {
            mask |= 0x04u;
        }
        if (s_mouse_pressed != 0u) {
            mask |= 0x08u;
        }
        mask |= (uint8_t)((s_last_key & 0x07u) << 4);
        if (hb != 0u) {
            mask |= 0x80u;
        }
        if (mask != last_mask) {
            last_mask = mask;
            BSP_LED_WriteMask(mask);
        }

#if LAB25_VERBOSE
        if ((HAL_GetTick() - last_dump) >= 2000u) {
            last_dump = HAL_GetTick();
            hcd_dump("mon");
            BSP_UART_Printf("[Lab25] st gstate=%u enum=%u class=%s data=%u "
                            "speed=%u ctl=%u ctl_err=%u\r\n",
                            (unsigned)hUsbHostFS.gState,
                            (unsigned)hUsbHostFS.EnumState,
                            (hUsbHostFS.pActiveClass != NULL)
                                ? (const char *)hUsbHostFS.pActiveClass->Name
                                : "-",
                            (unsigned)((hUsbHostFS.pActiveClass != NULL &&
                                        hUsbHostFS.pActiveClass->pData != NULL)
                                           ? 1u : 0u),
                            (unsigned)hUsbHostFS.device.speed,
                            (unsigned)hUsbHostFS.Control.state,
                            (unsigned)hUsbHostFS.Control.errorcount);

            if ((hUsbHostFS.gState == HOST_CLASS) &&
                (hUsbHostFS.pActiveClass != NULL) &&
                (hUsbHostFS.pActiveClass->pData != NULL)) {
                HID_HandleTypeDef *hid =
                    (HID_HandleTypeDef *)hUsbHostFS.pActiveClass->pData;

                BSP_UART_Printf("[Lab25] hid type=%u state=%u len=%u "
                                "ready=%u fifo=%u/%u inpipe=%u poll=%u "
                                "urb=%u timer=%lu sof=%lu evt=%lu\r\n",
                                (unsigned)USBH_HID_GetDeviceType(&hUsbHostFS),
                                (unsigned)hid->state,
                                (unsigned)hid->length,
                                (unsigned)hid->DataReady,
                                (unsigned)hid->fifo.head,
                                (unsigned)hid->fifo.tail,
                                (unsigned)hid->InPipe,
                                (unsigned)hid->poll,
                                (unsigned)USBH_LL_GetURBState(
                                    &hUsbHostFS, hid->InPipe),
                                (unsigned long)hUsbHostFS.Timer,
                                (unsigned long)g_sof_cnt,
                                (unsigned long)g_hid_evt);

                BSP_UART_Printf("[Lab25] ctl state=%u err=%u pin=%u pout=%u "
                                "setup=%02X/%02X/%u inurb=%u outurb=%u\r\n",
                                (unsigned)hUsbHostFS.Control.state,
                                (unsigned)hUsbHostFS.Control.errorcount,
                                (unsigned)hUsbHostFS.Control.pipe_in,
                                (unsigned)hUsbHostFS.Control.pipe_out,
                                (unsigned)hUsbHostFS.Control.setup.b
                                    .bmRequestType,
                                (unsigned)hUsbHostFS.Control.setup.b.bRequest,
                                (unsigned)hUsbHostFS.Control.setup.b
                                    .wLength.w,
                                (unsigned)USBH_LL_GetURBState(
                                    &hUsbHostFS, hUsbHostFS.Control.pipe_in),
                                (unsigned)USBH_LL_GetURBState(
                                    &hUsbHostFS, hUsbHostFS.Control.pipe_out));

                BSP_UART_Printf("[Lab25] hc2 speed=%u ep=%u in=%u state=%u "
                                "urb=%u len=%u cnt=%u tog=%u HCFG=%08lX "
                                "HFIR=%lu HAINT=%08lX GINTMSK=%08lX\r\n",
                                (unsigned)hhcd.hc[2].speed,
                                (unsigned)hhcd.hc[2].ep_num,
                                (unsigned)hhcd.hc[2].ep_is_in,
                                (unsigned)hhcd.hc[2].state,
                                (unsigned)hhcd.hc[2].urb_state,
                                (unsigned)hhcd.hc[2].xfer_len,
                                (unsigned)hhcd.hc[2].xfer_count,
                                (unsigned)hhcd.hc[2].toggle_in,
                                (unsigned long)LAB25_HCFG,
                                (unsigned long)LAB25_HFIR,
                                (unsigned long)LAB25_HAINT,
                                (unsigned long)LAB25_GINTMSK);

                BSP_UART_Printf("[Lab25] ep0=%02X attr=%02X mps=%u int=%u "
                                "ep1=%02X attr=%02X mps=%u int=%u\r\n",
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[0].bEndpointAddress,
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[0].bmAttributes,
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[0].wMaxPacketSize,
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[0].bInterval,
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[1].bEndpointAddress,
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[1].bmAttributes,
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[1].wMaxPacketSize,
                    (unsigned)hUsbHostFS.device.CfgDesc.Itf_Desc
                        [hUsbHostFS.device.current_interface]
                        .Ep_Desc[1].bInterval);
            }
        }
#endif /* LAB25_VERBOSE */

        if ((HAL_GetTick() - last_tick) >= 5000u) {
            last_tick = HAL_GetTick();
            BSP_UART_Printf("[Lab25] host=%s class=%s keys=%lu mouse=%lu "
                            "mask=0x%02X\r\n",
                            (hUsbHostFS.gState == HOST_CLASS) ? "CLASS" : "enum",
                            (hUsbHostFS.pActiveClass != NULL)
                                ? (const char *)hUsbHostFS.pActiveClass->Name
                                : "none",
                            (unsigned long)s_key_events,
                            (unsigned long)s_mouse_events,
                            (unsigned)mask);
        }

        HAL_Delay(5u);
    }
}
