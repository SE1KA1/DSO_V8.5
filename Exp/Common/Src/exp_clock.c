/**
 * @file exp_clock.c
 * @brief HSE 25 MHz bypass -> PLL1 -> SYSCLK 400 MHz.
 *
 * This mirrors the validated DSO clock tree (VOS1, FLASH_LATENCY_4).
 * 480 MHz requires VOS0 and is left as an optional Lab05 exercise.
 */
#include "exp_clock.h"
#include "stm32h7xx_hal.h"

void EXP_SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();

    /* Keep the internal LDO enabled (SCUEN=0) and select VOS1. */
    MODIFY_REG(PWR->CR3, PWR_CR3_SCUEN, 0u);
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);
    while (__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY) == 0u) {
    }

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState       = RCC_HSE_BYPASS;      /* X3 25 MHz oscillator */
    osc.HSIState       = RCC_HSI_OFF;
    osc.CSIState       = RCC_CSI_OFF;
    osc.PLL.PLLState   = RCC_PLL_ON;
    osc.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM       = 5u;                  /* 25 / 5 = 5 MHz */
    osc.PLL.PLLN       = 160u;                /* 5 * 160 = 800 MHz VCO */
    osc.PLL.PLLP       = 2u;                  /* 400 MHz SYSCLK */
    osc.PLL.PLLQ       = 4u;
    osc.PLL.PLLR       = 2u;
    osc.PLL.PLLRGE     = RCC_PLL1VCIRANGE_2;
    osc.PLL.PLLVCOSEL  = RCC_PLL1VCOWIDE;
    osc.PLL.PLLFRACN   = 0u;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        while (1) {
        }
    }

    clk.ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                         RCC_CLOCKTYPE_D1PCLK1 | RCC_CLOCKTYPE_PCLK1 |
                         RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_D3PCLK1;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.SYSCLKDivider  = RCC_SYSCLK_DIV1;
    clk.AHBCLKDivider  = RCC_HCLK_DIV2;        /* HCLK = 200 MHz */
    clk.APB3CLKDivider = RCC_APB3_DIV2;
    clk.APB1CLKDivider = RCC_APB1_DIV2;        /* 100 MHz */
    clk.APB2CLKDivider = RCC_APB2_DIV2;
    clk.APB4CLKDivider = RCC_APB4_DIV2;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_4) != HAL_OK) {
        while (1) {
        }
    }

    SystemCoreClockUpdate();
}
