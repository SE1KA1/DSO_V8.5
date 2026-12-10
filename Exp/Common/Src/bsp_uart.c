/**
 * @file bsp_uart.c
 * @brief USART1 (PA9/PA10) blocking driver + printf retarget.
 */
#include "bsp_uart.h"
#include "exp_board.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

UART_HandleTypeDef huart1;

void BSP_UART_Init(uint32_t baud)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();

    gpio.Pin       = EXP_UART_TX_PIN | EXP_UART_RX_PIN;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLUP;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = EXP_UART_AF;
    HAL_GPIO_Init(GPIOA, &gpio);

    huart1.Instance          = EXP_UART_PORT;
    huart1.Init.BaudRate     = baud;
    huart1.Init.WordLength   = UART_WORDLENGTH_8B;
    huart1.Init.StopBits     = UART_STOPBITS_1;
    huart1.Init.Parity       = UART_PARITY_NONE;
    huart1.Init.Mode         = UART_MODE_TX_RX;
    huart1.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    huart1.Init.OneBitSampling = UART_ONE_BIT_SAMPLE_DISABLE;
    huart1.AdvancedInit.AdvFeatureInit = UART_ADVFEATURE_NO_INIT;

    (void)HAL_UART_Init(&huart1);
}

void BSP_UART_Send(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0u) return;
    (void)HAL_UART_Transmit(&huart1, (uint8_t *)data, (uint16_t)len, 1000u);
}

void BSP_UART_SendString(const char *text)
{
    if (text == NULL) return;
    BSP_UART_Send((const uint8_t *)text, strlen(text));
}

int BSP_UART_ReadByte(uint8_t *byte, uint32_t timeout_ms)
{
    if (byte == NULL) return -1;
    return (HAL_UART_Receive(&huart1, byte, 1u, timeout_ms) == HAL_OK) ? 0 : -1;
}

void BSP_UART_Printf(const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    int n;

    if (fmt == NULL) return;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        if (n > (int)sizeof(buf) - 1) n = (int)sizeof(buf) - 1;
        BSP_UART_Send((const uint8_t *)buf, (size_t)n);
    }
}

#if defined(__GNUC__)
/* newlib printf retarget (GCC / STM32CubeIDE). */
int _write(int fd, char *ptr, int len)
{
    (void)fd;
    BSP_UART_Send((const uint8_t *)ptr, (size_t)len);
    return len;
}
#else
/* Keil MDK retarget. */
int fputc(int ch, FILE *f)
{
    uint8_t c = (uint8_t)ch;
    (void)f;
    BSP_UART_Send(&c, 1u);
    return ch;
}
#endif
