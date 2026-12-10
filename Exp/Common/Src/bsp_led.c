/**
 * @file bsp_led.c
 * @brief BG_LED1..BG_LED8 driver through MCP23017 U6 (GPA0..GPA7).
 *
 * Schematic: VCC3V3 -> DS1..DS8 -> 1k -> GPA0..GPA7 (active low).
 * The MCP23017 is on PB8/PB7 (software I2C, 7-bit address 0x26).
 */
#include "bsp_led.h"
#include "bsp_delay.h"
#include "exp_board.h"
#include "mcp23017.h"

static uint8_t s_mask;      /* logical state: 1 = LED on, bit0 = BG_LED1 */
static uint8_t s_ready;     /* 1 = MCP23017 responded during init */

static int led_index(uint8_t index)
{
    return (index >= 1u && index <= BSP_LED_COUNT) ? (int)(index - 1u) : -1;
}

static void led_flush(void)
{
    uint8_t value;

#if EXP_BG_LED_ACTIVE_LOW
    value = (uint8_t)~s_mask;
#else
    value = s_mask;
#endif

    if (s_ready != 0u) {
        (void)MCP23017_WritePortA(value);
    }
}

void BSP_LED_Init(void)
{
    uint8_t retry;

    s_mask = 0u;
    s_ready = 0u;

    /* The expander is on the same 3.3 V rail as the MCU; allow a few retries
     * in case it is still powering up when the first probe is sent. */
    for (retry = 0u; retry < 3u; retry++) {
        if (MCP23017_Init() == 0) {
            s_ready = 1u;
            break;
        }
        BSP_DelayUs(10000u);
    }

    /* MCP23017_Init() already leaves OLATA at 0xFF (all LEDs off); flush
     * again so the shadow and the hardware are explicitly synchronized. */
    led_flush();
}

int BSP_LED_IsReady(void)
{
    return (s_ready != 0u) ? 1 : 0;
}

void BSP_LED_On(uint8_t index)
{
    int i = led_index(index);
    if (i < 0) return;
    s_mask |= (uint8_t)(1u << i);
    led_flush();
}

void BSP_LED_Off(uint8_t index)
{
    int i = led_index(index);
    if (i < 0) return;
    s_mask &= (uint8_t)~(1u << i);
    led_flush();
}

void BSP_LED_Toggle(uint8_t index)
{
    int i = led_index(index);
    if (i < 0) return;
    s_mask ^= (uint8_t)(1u << i);
    led_flush();
}

void BSP_LED_WriteMask(uint8_t mask)
{
    s_mask = mask;
    led_flush();
}

uint8_t BSP_LED_GetMask(void)
{
    return s_mask;
}
