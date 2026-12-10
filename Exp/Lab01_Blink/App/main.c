/**
 * @file main.c
 * @brief Lab01: BG_LED1 (MCP23017 U6 GPA0 / DS1) 1 Hz blink + UART banner.
 *
 * Wiring: none. BG_LED1 is on the expansion board and is controlled by the
 * MCP23017 at I2C address 0x26 (PB8=SCL, PB7=SDA). The LED is active low:
 * the driver writes the inverted mask to the MCP23017 OLATA register.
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

    BSP_UART_SendString("\r\n[Lab01] BG_LED1 blink via MCP23017, 500 ms\r\n");
    BSP_UART_SendString("[Lab01] MCP23017 @0x26: ");
    BSP_UART_SendString((BSP_LED_IsReady() != 0) ? "OK\r\n" : "FAIL\r\n");

    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
