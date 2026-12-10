/**
 * @file main.c
 * @brief Lab08: no-wire frequency measurement of the on-board LAN8720A REF_CLK.
 *
 * PA1 is RMII_REF_CLK from the Ethernet PHY (50 MHz or 25 MHz) and TIM2_CH2
 * (AF1).  A 50 MHz edge rate is far too high for per-edge capture interrupts,
 * so TIM2 is used in external-clock mode: TI2FP2 clocks the 32-bit counter,
 * and firmware reads the count over a 1 s gate.
 *
 * The failed single-pin capture (TIM3 CH1 output + CH2 indirect TI1) cannot
 * work because CC1S=00 disconnects TI1 from the input filter.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

TIM_HandleTypeDef htim2;

static int tim2_refclk_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    TIM_IC_InitTypeDef ic = {0};
    TIM_SlaveConfigTypeDef slave = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_TIM2_CLK_ENABLE();

    /* PA1 = RMII_REF_CLK = TIM2_CH2, AF1. */
    gpio.Pin = GPIO_PIN_1;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF1_TIM2;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* 32-bit free-running counter clocked by TI2 edges. */
    htim2.Instance = TIM2;
    htim2.Init.Prescaler = 0u;
    htim2.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim2.Init.Period = 0xFFFFFFFFu;
    htim2.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_IC_Init(&htim2) != HAL_OK) {
        return -1;
    }

    ic.ICPolarity = TIM_ICPOLARITY_RISING;
    ic.ICSelection = TIM_ICSELECTION_DIRECTTI;
    ic.ICPrescaler = TIM_ICPSC_DIV1;
    ic.ICFilter = 0u;
    if (HAL_TIM_IC_ConfigChannel(&htim2, &ic, TIM_CHANNEL_2) != HAL_OK) {
        return -1;
    }

    /* External clock mode 1: every TI2FP2 rising edge increments CNT. */
    slave.SlaveMode = TIM_SLAVEMODE_EXTERNAL1;
    slave.InputTrigger = TIM_TS_TI2FP2;
    slave.TriggerPolarity = TIM_TRIGGERPOLARITY_RISING;
    slave.TriggerPrescaler = TIM_TRIGGERPRESCALER_DIV1;
    slave.TriggerFilter = 0u;
    if (HAL_TIM_SlaveConfigSynchronization(&htim2, &slave) != HAL_OK) {
        return -1;
    }

    return (HAL_TIM_Base_Start(&htim2) == HAL_OK) ? 0 : -1;
}

int main(void)
{
    uint32_t last_tick;
    uint32_t last_count;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab08] no-wire REF_CLK measurement on PA1/TIM2_CH2\r\n");
    BSP_UART_SendString("[Lab08] TIM2 external clock (TI2FP2), 1 s gate\r\n");

    if (tim2_refclk_init() != 0) {
        BSP_UART_SendString("[Lab08] TIM2 init FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }

    last_tick = HAL_GetTick();
    last_count = __HAL_TIM_GET_COUNTER(&htim2);

    for (;;) {
        uint32_t now = HAL_GetTick();
        if ((now - last_tick) >= 1000u) {
            uint32_t count = __HAL_TIM_GET_COUNTER(&htim2);
            uint32_t elapsed = now - last_tick;
            uint32_t delta = count - last_count;
            uint32_t freq_hz = (uint32_t)(((uint64_t)delta * 1000u) / elapsed);

            last_tick = now;
            last_count = count;

            if (delta == 0u) {
                BSP_UART_SendString("[Lab08] no REF_CLK (PHY not powered?)\r\n");
            } else {
                BSP_UART_Printf("[Lab08] REFCLK counts=%lu/s f=%lu Hz (duty fixed by PHY ~50%%)\r\n",
                                (unsigned long)delta,
                                (unsigned long)freq_hz);
                BSP_LED_Toggle(1);
            }
        }
    }
}
