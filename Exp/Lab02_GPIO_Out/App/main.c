/**
 * @file main.c
 * @brief Lab02: BG_LED1..BG_LED3 chase pattern + UART pattern log.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

static const uint8_t k_pattern[] = {
    0x01u, 0x02u, 0x04u, 0x02u,          /* 1 -> 2 -> 3 -> 2 */
    0x03u, 0x06u, 0x05u, 0x07u,          /* pairs + all on */
};

int main(void)
{
    uint32_t i = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab02] LED pattern start\r\n");

    for (;;) {
        uint8_t mask = k_pattern[i % (sizeof(k_pattern) / sizeof(k_pattern[0]))];
        BSP_LED_WriteMask(mask);
        BSP_UART_Printf("[Lab02] mask=0x%02X\r\n", (unsigned)mask);
        i++;
        HAL_Delay(250u);
    }
}
