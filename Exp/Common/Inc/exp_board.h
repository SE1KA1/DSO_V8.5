/**
 * @file exp_board.h
 * @brief BIDT-GREP-CORE-BOARD teaching board pin map (STM32H743II).
 *
 * Only the pins used by the M1 labs are defined here. Add new pins with a
 * comment that names the schematic net and the lab that owns them.
 */
#ifndef EXP_BOARD_H
#define EXP_BOARD_H

#include "stm32h7xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* BG_LED1..BG_LED8: driven by MCP23017 U6 (7-bit I2C address 0x26).
 *
 * Control board schematic:
 *     VCC3V3 -> DS1..DS8 -> 1k -> GPA0..GPA7
 * so a GPA pin driven LOW turns the corresponding BG LED ON (active low).
 *
 * Do NOT drive PA0/PB4/PB9 as LEDs:
 *   - PA0_LED1 is the FM frequency-input net on the control board;
 *   - PB4_LED2 / PB9_LED3 are the MCP23017 INTA / other functions and are
 *     not the physical BG LEDs.
 */
#define EXP_BG_LED_COUNT        8u
#define EXP_BG_LED_ACTIVE_LOW   1
#define EXP_MCP23017_ADDR7      0x26u

/* Software I2C1 bus to the MCP23017 (shared with the AT24C128C EEPROM).
 * PB8 = SCL, PB7 = SDA; external 4.7 kOhm pull-ups are fitted on the board. */
#define EXP_I2C_PORT            GPIOB
#define EXP_I2C_SCL_PIN         GPIO_PIN_8
#define EXP_I2C_SDA_PIN         GPIO_PIN_7

/* USART1 <-> CH340E USB-UART. 115200 8N1 by default. */
#define EXP_UART_PORT           USART1
#define EXP_UART_TX_PORT        GPIOA
#define EXP_UART_TX_PIN         GPIO_PIN_9
#define EXP_UART_RX_PORT        GPIOA
#define EXP_UART_RX_PIN         GPIO_PIN_10
#define EXP_UART_AF             GPIO_AF7_USART1
#define EXP_UART_BAUD           115200u

/* DAC1 channel 1 analog output (Lab11).  On the control board PA4 is also
 * the AD9833 FSYNC net, so the on-board DDS module must be unplugged while
 * the DAC drives this pin. */
#define EXP_DAC1_OUT1_PORT      GPIOA
#define EXP_DAC1_OUT1_PIN       GPIO_PIN_4

/* Board-level init: clocks are configured by EXP_SystemClock_Config(),
 * then this starts the DWT time base and initializes the BG LED expander. */
void EXP_Board_Init(void);

/* Hold the extension-board FPGA in reset and isolate it from the shared
 * FMC data bus (PC6=nCONFIG low, PE3/PH6/PH7 low, PH8=Cloud_EN high,
 * PC10..PC12 inputs).  Call before any FMC access when the on-board SDRAM
 * is used and the extension board may be plugged in; otherwise the FPGA
 * drives FMC_DB[15:0] and every SDRAM read is corrupted. */
void EXP_FpgaBusIsolate(void);

#ifdef __cplusplus
}
#endif

#endif /* EXP_BOARD_H */
