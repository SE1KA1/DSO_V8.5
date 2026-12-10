/**
 * @file exp_it.c
 * @brief Minimal Cortex-M7 exception handlers for the teaching labs.
 *
 * Peripheral IRQ handlers are added by the lab that owns the peripheral.
 */
#include "stm32h7xx_hal.h"

#if defined(EXP_USE_FREERTOS)
#include "FreeRTOS.h"
#include "task.h"
#endif

void NMI_Handler(void)
{
}

void HardFault_Handler(void)
{
    __disable_irq();
    while (1) {
    }
}

void MemManage_Handler(void)
{
    __disable_irq();
    while (1) {
    }
}

void BusFault_Handler(void)
{
    __disable_irq();
    while (1) {
    }
}

void UsageFault_Handler(void)
{
    __disable_irq();
    while (1) {
    }
}

#if defined(EXP_USE_FREERTOS)
/* Lab23: SVC_Handler / PendSV_Handler are provided by the FreeRTOS port
 * itself (FreeRTOSConfig.h maps vPortSVCHandler / xPortPendSVHandler to the
 * vector names).  Only SysTick is wrapped here so HAL_GetTick() keeps
 * working alongside the kernel tick. */
extern void xPortSysTickHandler(void);

void DebugMon_Handler(void)
{
}

void SysTick_Handler(void)
{
    HAL_IncTick();
    /* HAL_Init() starts SysTick long before the scheduler exists; calling the
     * kernel tick handler then would touch uninitialised task lists. */
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
        xPortSysTickHandler();
    }
}
#else
void SVC_Handler(void)
{
}

void DebugMon_Handler(void)
{
}

void PendSV_Handler(void)
{
}

void SysTick_Handler(void)
{
    HAL_IncTick();
}
#endif /* EXP_USE_FREERTOS */
