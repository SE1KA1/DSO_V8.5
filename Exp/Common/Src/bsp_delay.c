/**
 * @file bsp_delay.c
 * @brief DWT microsecond delay + HAL millisecond delay.
 */
#include "bsp_delay.h"
#include "stm32h7xx_hal.h"

void BSP_Delay_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void BSP_DelayUs(uint32_t us)
{
    uint32_t start;
    uint32_t ticks;

    if (us == 0u) return;
    ticks = us * (SystemCoreClock / 1000000u);
    start = DWT->CYCCNT;
    while ((DWT->CYCCNT - start) < ticks) {
        __NOP();
    }
}

void BSP_DelayMs(uint32_t ms)
{
    HAL_Delay(ms);
}
