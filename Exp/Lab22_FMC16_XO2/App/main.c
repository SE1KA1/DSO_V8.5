/**
 * @file main.c
 * @brief Lab22: FMC16 link to the XO2 ModeA panel (STM32 side).
 *
 * The XO2 exposes an 8-bit/16-bit FMC slave at 0x60000000 (NE1 = PC7) with
 * the handoff protocol implemented in Exp/Common/Src/xo2_modea.c:
 *   GET_STATUS  -> keys / key events / PI / PO / PIO / timestamp / mode
 *   SET_DISPLAY -> 32-bit hex on DP8..DP1
 *   SET_LED     -> LED1..LED12 mask
 *   SET_SEG_RAW -> one raw 7-segment digit
 *
 * This lab exercises the STM32 side only: FMC bus probe, protocol status,
 * transaction latency (DWT), hex counter, LED chaser, key mirror and a raw
 * 7-segment pattern.  It needs the XO2 ModeA bitstream already programmed;
 * no FPGA tools/bitstream are part of the lab.
 *
 * NOTE: PE2..PE6 belong to the FMC16 data bus here, so Lab21 (SPI4) and
 * Lab22 are mutually exclusive.
 */

#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "xo2_modea.h"

#include <stdio.h>

static uint32_t us_since(uint32_t t0)
{
    uint32_t cycles = DWT->CYCCNT - t0;
    return cycles / (SystemCoreClock / 1000000u);
}

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

static void raw_segment_demo(void)
{
    uint8_t i;
    /* All digits show segment G (middle bar) for one second. */
    for (i = 0u; i < 8u; i++) {
        (void)XO2_SetSegRaw(i, 0x40u, 1u);
    }
    BSP_UART_SendString("[Lab22] raw segment demo: all digits = 0x40 (G)\r\n");
    HAL_Delay(1000u);
    (void)XO2_SetDisplayHex(0u);   /* back to hex decode mode */
}

int main(void)
{
    XO2_Status st;
    uint32_t t0;
    uint32_t status_us = 0u;
    uint32_t display_us = 0u;
    uint32_t led_us = 0u;
    uint32_t now;
    uint32_t last_sec;
    uint32_t last_chase;
    uint32_t last_status_print;
    uint32_t counter = 0u;
    uint8_t chase = 0u;
    uint16_t last_keys = 0xFFFFu;
    uint16_t probe;
    int rc;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab22] FMC16 <-> XO2 ModeA (STM32 side)\r\n");
    BSP_UART_SendString("[Lab22] base 0x60000000, 16-bit, mode A, "
                        "NE1=PC7, bridge PH8\r\n");

    if (XO2_Init() != 0) {
        fail_loop("[Lab22] XO2 FMC16 init FAILED\r\n");
    }

    probe = XO2_ProbeBus();
    BSP_UART_Printf("[Lab22] probe=0x%04X (raw idle word) set-mode12 rc=%d\r\n",
                    (unsigned)probe, XO2_SetMode(12u));

    t0 = DWT->CYCCNT;
    rc = XO2_ReadStatus(&st);
    status_us = us_since(t0);

    t0 = DWT->CYCCNT;
    (void)XO2_SetDisplayHex(0u);
    display_us = us_since(t0);

    t0 = DWT->CYCCNT;
    (void)XO2_SetLedMask(0u);
    led_us = us_since(t0);

    BSP_UART_Printf("[Lab22] latency: status=%luus display=%luus led=%luus\r\n",
                    (unsigned long)status_us, (unsigned long)display_us,
                    (unsigned long)led_us);

    if (rc == 0) {
        if (probe == 0xFFFFu) {
            BSP_UART_SendString("[Lab22] note: probe 0xFFFF = idle/no pending "
                                "packet; status read is authoritative\r\n");
        }
        BSP_UART_Printf("[Lab22] status: mode=%u keys=0x%03X events=%u "
                        "ts=%lums\r\n",
                        (unsigned)st.mode, (unsigned)(st.keys & 0x03FFu),
                        (unsigned)st.key_events,
                        (unsigned long)st.timestamp_ms);
    } else {
        BSP_UART_SendString("[Lab22] status read FAILED (XO2 bitstream?)\r\n");
    }

    raw_segment_demo();

    last_sec = HAL_GetTick();
    last_chase = last_sec;
    last_status_print = last_sec;

    for (;;) {
        rc = XO2_ReadStatus(&st);
        if (rc == 0) {
            uint16_t keys = (uint16_t)(st.keys & 0x03FFu);

            if (keys != last_keys) {
                last_keys = keys;
                BSP_UART_Printf("[Lab22] keys=0x%03X events=%u mode=%u\r\n",
                                (unsigned)keys, (unsigned)st.key_events,
                                (unsigned)st.mode);
            }
            /* While a key is held, mirror F1..F10 on LED1..LED10. */
            if (keys != 0u) {
                (void)XO2_SetLedMask(keys);
            }
        }

        now = HAL_GetTick();

        /* 1 s: 32-bit hex counter on DP8..DP1. */
        if ((now - last_sec) >= 1000u) {
            last_sec = now;
            counter++;
            (void)XO2_SetDisplayHex(counter);
        }

        /* 200 ms: LED1..LED12 chaser (suspended while a key is held). */
        if ((now - last_chase) >= 200u) {
            last_chase = now;
            if (last_keys == 0u) {
                chase = (uint8_t)((chase + 1u) % 12u);
                (void)XO2_SetLedMask((uint16_t)(1u << chase));
            }
        }

        /* 5 s: status/latency summary. */
        if ((now - last_status_print) >= 5000u) {
            last_status_print = now;
            if (rc == 0) {
                BSP_UART_Printf("[Lab22] tick mode=%u keys=0x%03X "
                                "events=%u ts=%lums\r\n",
                                (unsigned)st.mode,
                                (unsigned)(st.keys & 0x03FFu),
                                (unsigned)st.key_events,
                                (unsigned long)st.timestamp_ms);
            } else {
                BSP_UART_SendString("[Lab22] status timeout (XO2 not "
                                    "responding)\r\n");
            }
        }

        HAL_Delay(20u);
    }
}
