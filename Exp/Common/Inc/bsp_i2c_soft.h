/**
 * @file bsp_i2c_soft.h
 * @brief Minimal software I2C master on PB8 (SCL) / PB7 (SDA).
 *
 * The control board wires PB8/PB7 to I2C1 with external 4.7 kOhm pull-ups.
 * The bus is shared by the AT24C128C EEPROM (0x50), MCP23017 #1 (0x26) and
 * MCP23017 #2 (0x27).  The teaching labs use this bit-banged master so the
 * LED experiment does not depend on the HAL I2C driver or CubeMX setup.
 */
#ifndef BSP_I2C_SOFT_H
#define BSP_I2C_SOFT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void BSP_I2C_Soft_Init(void);
void BSP_I2C_Soft_BusRecover(void);
int  BSP_I2C_Soft_Probe(uint8_t addr7);
int  BSP_I2C_Soft_WriteReg(uint8_t addr7, uint8_t reg, uint8_t value);
int  BSP_I2C_Soft_ReadReg(uint8_t addr7, uint8_t reg, uint8_t *value);

/* Byte-level primitives for devices that need more than an 8-bit register
 * (e.g. the AT24C128C EEPROM with its 16-bit word address). */
void    BSP_I2C_Soft_Start(void);
void    BSP_I2C_Soft_Stop(void);
int     BSP_I2C_Soft_WriteByte(uint8_t value);   /* 0 = ACK, -1 = NACK */
uint8_t BSP_I2C_Soft_ReadByte(int ack);          /* ack != 0: master ACKs */

#ifdef __cplusplus
}
#endif

#endif /* BSP_I2C_SOFT_H */
