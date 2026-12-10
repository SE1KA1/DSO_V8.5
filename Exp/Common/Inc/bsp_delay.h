/**
 * @file bsp_delay.h
 * @brief DWT-based microsecond delay plus HAL millisecond delay.
 */
#ifndef BSP_DELAY_H
#define BSP_DELAY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void BSP_Delay_Init(void);
void BSP_DelayUs(uint32_t us);
void BSP_DelayMs(uint32_t ms);

#ifdef __cplusplus
}
#endif

#endif /* BSP_DELAY_H */
