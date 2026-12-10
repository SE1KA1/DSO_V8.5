/**
 * @file main.c
 * @brief Lab07: TIM1_CH1 PWM on PA8 (1 kHz) + BG_LED1 breathing.
 *
 * PA8 is the board's PWM/buzzer branch in the reference BSP.  If the buzzer
 * is fitted on PA8 it will sound at 1 kHz; otherwise use an oscilloscope or
 * connect PA8 to an external LED (series resistor) / Lab08 PA15 loopback.
 *
 * BG_LED1 is behind MCP23017 0x26, so it cannot use TIM hardware PWM.
 * A 50 Hz, 20-step software PWM (1 ms/step) drives it with the same duty
 * value, making the duty-to-brightness relationship visible on-board.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "bsp_delay.h"

TIM_HandleTypeDef htim1;

static int tim1_pwm_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    TIM_OC_InitTypeDef oc = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_TIM1_CLK_ENABLE();

    /* PA8 = TIM1_CH1, AF1. */
    gpio.Pin = GPIO_PIN_8;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    gpio.Alternate = GPIO_AF1_TIM1;
    HAL_GPIO_Init(GPIOA, &gpio);

    /* APB2 timer clock = 200 MHz.  PSC=199 -> 1 MHz, ARR=999 -> 1 kHz. */
    htim1.Instance = TIM1;
    htim1.Init.Prescaler = 199u;
    htim1.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim1.Init.Period = 999u;
    htim1.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim1.Init.RepetitionCounter = 0u;
    htim1.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_PWM_Init(&htim1) != HAL_OK) {
        return -1;
    }

    oc.OCMode = TIM_OCMODE_PWM1;
    oc.Pulse = 500u;                 /* 50% */
    oc.OCPolarity = TIM_OCPOLARITY_HIGH;
    oc.OCNPolarity = TIM_OCNPOLARITY_HIGH;
    oc.OCFastMode = TIM_OCFAST_DISABLE;
    oc.OCIdleState = TIM_OCIDLESTATE_RESET;
    oc.OCNIdleState = TIM_OCNIDLESTATE_RESET;
    if (HAL_TIM_PWM_ConfigChannel(&htim1, &oc, TIM_CHANNEL_1) != HAL_OK) {
        return -1;
    }
    return (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) == HAL_OK) ? 0 : -1;
}

/* 50 Hz software PWM on BG_LED1: 20 steps x 1 ms = 20 ms period.
 * duty=0..100%; 1 = LED on (the BSP driver inverts for active-low hardware). */
static void bg_led1_soft_pwm(uint32_t duty_percent)
{
    uint32_t step;

    for (step = 0u; step < 20u; step++) {
        if ((step * 5u) < duty_percent) {
            BSP_LED_On(1);
        } else {
            BSP_LED_Off(1);
        }
        BSP_DelayUs(1000u);
    }
}

int main(void)
{
    uint32_t duty = 0u;
    int32_t direction = 10;
    uint32_t last_update = 0u;
    uint32_t last_print = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab07] TIM1_CH1 PWM on PA8, 1 kHz\r\n");
    BSP_UART_SendString("[Lab07] BG_LED1 breathing via 50 Hz software PWM\r\n");
    if (tim1_pwm_init() != 0) {
        BSP_UART_SendString("[Lab07] TIM1 PWM init FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }

    for (;;) {
        uint32_t now = HAL_GetTick();

        /* Duty 0 -> 100 -> 0, 10% per 200 ms. */
        if ((now - last_update) >= 200u) {
            last_update = now;
            if (direction > 0 && duty >= 100u) {
                direction = -10;
            } else if (direction < 0 && duty == 0u) {
                direction = 10;
            }
            if (direction > 0) {
                duty = (duty + 10u > 100u) ? 100u : duty + 10u;
            } else {
                duty = (duty < 10u) ? 0u : duty - 10u;
            }
            __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, duty * 10u);
        }

        /* Same duty on BG_LED1, 20 ms software-PWM frame. */
        bg_led1_soft_pwm(duty);

        if ((now - last_print) >= 500u) {
            last_print = now;
            BSP_UART_Printf("[Lab07] PA8 duty=%lu%% CCR=%lu  BG_LED1 duty=%lu%%\r\n",
                            (unsigned long)duty,
                            (unsigned long)__HAL_TIM_GET_COMPARE(&htim1, TIM_CHANNEL_1),
                            (unsigned long)duty);
        }
    }
}
