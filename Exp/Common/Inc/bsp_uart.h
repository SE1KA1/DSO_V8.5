/**
 * @file bsp_uart.h
 * @brief USART1 (PA9/PA10) blocking driver for teaching labs.
 */
#ifndef BSP_UART_H
#define BSP_UART_H

#include <stddef.h>
#include <stdint.h>

#include "stm32h7xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

extern UART_HandleTypeDef huart1;

void BSP_UART_Init(uint32_t baud);
void BSP_UART_Send(const uint8_t *data, size_t len);
void BSP_UART_SendString(const char *text);
int  BSP_UART_ReadByte(uint8_t *byte, uint32_t timeout_ms);
void BSP_UART_Printf(const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* BSP_UART_H */
