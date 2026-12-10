/**
 * @file bsp_led.h
 * @brief BG_LED1..BG_LED8 via MCP23017 U6 (GPA0..GPA7), active low.
 *
 * There is no direct MCU GPIO for these LEDs: BSP_LED_Init() configures the
 * MCP23017 at 0x26 and every On/Off/Toggle call updates its OLATA register.
 */
#ifndef BSP_LED_H
#define BSP_LED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BSP_LED_COUNT   8u

void BSP_LED_Init(void);
int  BSP_LED_IsReady(void);           /* 1 = MCP23017 0x26 answered */
void BSP_LED_On(uint8_t index);       /* index 1..8 */
void BSP_LED_Off(uint8_t index);
void BSP_LED_Toggle(uint8_t index);
void BSP_LED_WriteMask(uint8_t mask); /* bit0=BG_LED1 ... bit7=BG_LED8 */
uint8_t BSP_LED_GetMask(void);

#ifdef __cplusplus
}
#endif

#endif /* BSP_LED_H */
