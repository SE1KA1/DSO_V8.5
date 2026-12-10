/**
 * @file main.c
 * @brief Lab05: SysTick/HAL time base + TIM6 1 ms interrupt.
 *
 * TIM6 generates a 1 kHz interrupt. The main loop derives 500 ms (LED) and
 * 1000 ms (UART) events from the interrupt counter, independent of HAL_Delay.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

TIM_HandleTypeDef htim6;

static volatile uint32_t s_ms;

void TIM6_DAC_IRQHandler(void)
{
    HAL_TIM_IRQHandler(&htim6);
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if (htim->Instance == TIM6) {
        s_ms++;
    }
}

static int tim6_init_1ms(void)
{
    uint32_t tim_clk;
    uint32_t psc;

    __HAL_RCC_TIM6_CLK_ENABLE();

    tim_clk = HAL_RCC_GetPCLK1Freq() * 2u;   /* APB1 timer clock */
    psc = (tim_clk / 1000000u);
    if (psc == 0u) return -1;
    psc -= 1u;

    htim6.Instance               = TIM6;
    htim6.Init.Prescaler         = psc;
    htim6.Init.CounterMode       = TIM_COUNTERMODE_UP;
    htim6.Init.Period            = 1000u - 1u;  /* 1 ms */
    htim6.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
    htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim6) != HAL_OK) return -1;

    HAL_NVIC_SetPriority(TIM6_DAC_IRQn, 5u, 0u);
    HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);
    return (HAL_TIM_Base_Start_IT(&htim6) == HAL_OK) ? 0 : -1;
}

int main(void)
{
    uint32_t led_ms = 0u;
    uint32_t log_ms = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab05] TIM6 1 ms tick\r\n");
    BSP_UART_Printf("[Lab05] SYSCLK=%lu Hz, PCLK1=%lu Hz\r\n",
                    (unsigned long)HAL_RCC_GetSysClockFreq(),
                    (unsigned long)HAL_RCC_GetPCLK1Freq());

    if (tim6_init_1ms() != 0) {
        BSP_UART_SendString("[Lab05] TIM6 init FAILED\r\n");
        for (;;) {
            BSP_LED_On(1);
            BSP_LED_On(3);
        }
    }

    for (;;) {
        uint32_t now = s_ms;
        if ((now - led_ms) >= 500u) {
            led_ms = now;
            BSP_LED_Toggle(1);
        }
        if ((now - log_ms) >= 1000u) {
            log_ms = now;
            BSP_UART_Printf("[Lab05] t=%lu ms\r\n", (unsigned long)now);
        }
    }
}
