/**
 * @file main.c
 * @brief Lab00 template: clock + board BSP + UART banner + LED heartbeat.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

int main(void)
{
    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab00] template ready\r\n");

    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
