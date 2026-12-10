/**
 * @file mcp23017.c
 * @brief MCP23017 driver used by the teaching labs (U6, address 0x26).
 */
#include "mcp23017.h"
#include "bsp_i2c_soft.h"

static int mcp_write(uint8_t reg, uint8_t value)
{
    return BSP_I2C_Soft_WriteReg(MCP23017_ADDR7, reg, value);
}

static int mcp_read(uint8_t reg, uint8_t *value)
{
    return BSP_I2C_Soft_ReadReg(MCP23017_ADDR7, reg, value);
}

int MCP23017_Init(void)
{
    uint8_t value;

    BSP_I2C_Soft_Init();

    if (BSP_I2C_Soft_Probe(MCP23017_ADDR7) != 0) {
        return -1;
    }

    /* Safe state first: both ports inputs, no polarity inversion, no interrupts.
     * Preload the A-port latch HIGH so the active-low LEDs stay off when the
     * pins are switched to outputs. */
    if (mcp_write(MCP23017_REG_IODIRA, 0xFFu) != 0 ||
        mcp_write(MCP23017_REG_IODIRB, 0xFFu) != 0 ||
        mcp_write(MCP23017_REG_IPOLA, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_IPOLB, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_GPINTENA, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_GPINTENB, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_IOCON, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_OLATA, 0xFFu) != 0 ||
        mcp_write(MCP23017_REG_OLATB, 0xFFu) != 0) {
        return -1;
    }

    /* GPA0..GPA7 -> BG_LED1..BG_LED8 outputs. */
    if (mcp_write(MCP23017_REG_IODIRA, 0x00u) != 0) {
        return -1;
    }

    /* Read back the direction and output latch as a self-test. */
    if (mcp_read(MCP23017_REG_IODIRA, &value) != 0 || value != 0x00u) {
        return -1;
    }
    if (mcp_read(MCP23017_REG_OLATA, &value) != 0 || value != 0xFFu) {
        return -1;
    }

    return 0;
}

int MCP23017_WritePortA(uint8_t value)
{
    return mcp_write(MCP23017_REG_OLATA, value);
}

int MCP23017_ReadPortA(uint8_t *value)
{
    return mcp_read(MCP23017_REG_GPIOA, value);
}

int MCP23017_WritePortB(uint8_t value)
{
    return mcp_write(MCP23017_REG_OLATB, value);
}

int MCP23017_ReadPortB(uint8_t *value)
{
    return mcp_read(MCP23017_REG_GPIOB, value);
}

int MCP23017_ConfigPortBInput(uint8_t pullup_mask, uint8_t int_mask)
{
    /* BANK=0, MIRROR=1, ODR=1: both INT pins mirror, open-drain active low.
     * GPINTENB selects the pins that generate an interrupt; INTCONB=0 means
     * "any change" (not compare-to-DEFVAL). */
    if (mcp_write(MCP23017_REG_IODIRB, 0xFFu) != 0 ||
        mcp_write(MCP23017_REG_GPPUB, pullup_mask) != 0 ||
        mcp_write(MCP23017_REG_IPOLB, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_GPINTENB, int_mask) != 0 ||
        mcp_write(MCP23017_REG_INTCONB, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_DEFVALB, 0x00u) != 0 ||
        mcp_write(MCP23017_REG_IOCON, 0x44u) != 0) {
        return -1;
    }
    return 0;
}

int MCP23017_ReadIntCapB(uint8_t *value)
{
    return mcp_read(MCP23017_REG_INTCAPB, value);
}

int MCP23017_ReadIntFB(uint8_t *value)
{
    return mcp_read(MCP23017_REG_INTFB, value);
}

int MCP23017_WriteReg(uint8_t reg, uint8_t value)
{
    return mcp_write(reg, value);
}

int MCP23017_ReadReg(uint8_t reg, uint8_t *value)
{
    return mcp_read(reg, value);
}
