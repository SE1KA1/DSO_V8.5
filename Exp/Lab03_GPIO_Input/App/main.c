/**
 * @file main.c
 * @brief Lab03: read the XO2 ModeA 8 panel keys (F1..F8) over FMC16.
 *
 * - Keys are debounced by the XO2 firmware; bit0=F1 ... bit7=F8.
 * - DP8..DP1 show 1/0 for F1..F8 (one nibble per key).
 * - LED1..LED8 and BG_LED1..BG_LED8 mirror the key state.
 * - UART prints key changes and the XO2 event counter.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "xo2_modea.h"

static uint32_t keys_to_digits(uint8_t keys)
{
    uint32_t digits = 0u;
    uint8_t i;

    for (i = 0u; i < 8u; i++) {
        if ((keys & (uint8_t)(1u << i)) != 0u) {
            digits |= 1UL << ((7u - i) * 4u);
        }
    }
    return digits;
}

int main(void)
{
    XO2_Status st;
    uint8_t last_keys = 0u;
    uint32_t last_err_ms = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab03] XO2 ModeA keys F1..F8\r\n");
    if (XO2_Init() != 0) {
        BSP_UART_SendString("[Lab03] XO2 FMC16 init FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }
    BSP_UART_Printf("[Lab03] set mode12 rc=%d probe=0x%04X\r\n",
                    XO2_SetMode(12u), (unsigned)XO2_ProbeBus());

    for (;;) {
        if (XO2_ReadStatus(&st) == 0) {
            uint8_t keys = (uint8_t)(st.keys & 0x00FFu);
            uint32_t digits = keys_to_digits(keys);

            (void)XO2_SetDisplayHex(digits);
            (void)XO2_SetLedMask(keys);
            BSP_LED_WriteMask(keys);

            if (keys != last_keys) {
                last_keys = keys;
                BSP_UART_Printf("[Lab03] keys=0x%02X events=%u mode=%u\r\n",
                                (unsigned)keys,
                                (unsigned)st.key_events,
                                (unsigned)st.mode);
            }
        } else {
            uint32_t now = HAL_GetTick();
            if ((now - last_err_ms) >= 1000u) {
                last_err_ms = now;
                BSP_UART_SendString("[Lab03] XO2 status timeout\r\n");
            }
        }
        HAL_Delay(50u);
    }
}
