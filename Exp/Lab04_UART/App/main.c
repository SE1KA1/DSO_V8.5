/**
 * @file main.c
 * @brief Lab04: USART1 (115200 8N1) banner + echo + LED activity.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

int main(void)
{
    uint32_t chars = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab04] USART1 115200 8N1\r\n");
    BSP_UART_SendString("[Lab04] type characters, they are echoed; 'R' resets the counter\r\n");

    for (;;) {
        uint8_t ch;
        if (BSP_UART_ReadByte(&ch, 100u) == 0) {
            BSP_LED_Toggle(1);
            if (ch == 'R' || ch == 'r') {
                chars = 0u;
                BSP_UART_SendString("\r\n[Lab04] counter reset\r\n");
            } else {
                chars++;
                BSP_UART_Send(&ch, 1u);
                BSP_UART_Printf(" (count=%lu)\r\n", (unsigned long)chars);
            }
        }
    }
}
