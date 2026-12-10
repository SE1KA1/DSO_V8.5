/**
 * @file mcp23017.h
 * @brief MCP23017 16-bit I2C GPIO expander (U6, 7-bit address 0x26).
 *
 * BG_LED1..BG_LED8 are wired to GPA0..GPA7 on U6:
 *
 *     VCC3V3 ---> DS1..DS8 ---> 1k ---> GPA0..GPA7
 *
 * Therefore a GPA pin driven LOW turns the corresponding BG LED ON.
 */
#ifndef MCP23017_H
#define MCP23017_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCP23017_ADDR7          0x26u

/* Bank 0 register addresses (IOCON.BANK = 0). */
#define MCP23017_REG_IODIRA     0x00u
#define MCP23017_REG_IODIRB     0x01u
#define MCP23017_REG_IPOLA      0x02u
#define MCP23017_REG_IPOLB      0x03u
#define MCP23017_REG_GPINTENA   0x04u
#define MCP23017_REG_GPINTENB   0x05u
#define MCP23017_REG_DEFVALA    0x06u
#define MCP23017_REG_DEFVALB    0x07u
#define MCP23017_REG_INTCONA    0x08u
#define MCP23017_REG_INTCONB    0x09u
#define MCP23017_REG_IOCON      0x0Au
#define MCP23017_REG_GPPUA      0x0Cu
#define MCP23017_REG_GPPUB      0x0Du
#define MCP23017_REG_INTFA      0x0Eu
#define MCP23017_REG_INTFB      0x0Fu
#define MCP23017_REG_INTCAPA    0x10u
#define MCP23017_REG_INTCAPB    0x11u
#define MCP23017_REG_GPIOA      0x12u
#define MCP23017_REG_GPIOB      0x13u
#define MCP23017_REG_OLATA      0x14u
#define MCP23017_REG_OLATB      0x15u

/** Configure GPA0..GPA7 as outputs and switch all BG LEDs off.
 *  @return 0 on success, -1 if the expander did not respond. */
int MCP23017_Init(void);

/** Write the GPA output latch (bit0 = GPA0/BG_LED1 ... bit7 = GPA7/BG_LED8). */
int MCP23017_WritePortA(uint8_t value);

/** Read the GPA pin state. */
int MCP23017_ReadPortA(uint8_t *value);

/** Write the GPB output latch (unused by the LED labs). */
int MCP23017_WritePortB(uint8_t value);

/** Read the GPB pin state (keys/encoders on the expansion board). */
int MCP23017_ReadPortB(uint8_t *value);

/** Configure GPB0..GPB7 as inputs with optional pull-ups and interrupt-on-change.
 *  @param pullup_mask  bit=1 enables the internal 100 kOhm pull-up
 *  @param int_mask     bit=1 enables interrupt-on-change for that pin
 *  @return 0 on success. */
int MCP23017_ConfigPortBInput(uint8_t pullup_mask, uint8_t int_mask);

/** Read INTCAPB (reading clears the GPB interrupt). */
int MCP23017_ReadIntCapB(uint8_t *value);

/** Read INTFB (interrupt flag register for GPB). */
int MCP23017_ReadIntFB(uint8_t *value);

/** Raw register access (for teaching/debug). */
int MCP23017_WriteReg(uint8_t reg, uint8_t value);
int MCP23017_ReadReg(uint8_t reg, uint8_t *value);

#ifdef __cplusplus
}
#endif

#endif /* MCP23017_H */
