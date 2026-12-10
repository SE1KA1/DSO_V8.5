/**
 * @file bsp_i2c_soft.c
 * @brief Minimal software I2C master on PB8 (SCL) / PB7 (SDA).
 *
 * Timing: a 2 us half-bit delay gives roughly 200 kHz on a 400 MHz core.
 * The bus uses open-drain drivers plus the board's external 4.7 kOhm
 * pull-ups; no internal pull-up is required.
 */
#include "bsp_i2c_soft.h"
#include "bsp_delay.h"
#include "exp_board.h"

#include <stddef.h>

#define I2C_SOFT_HALF_BIT_US   2u

#define SCL_HIGH()  (EXP_I2C_PORT->BSRRL = (uint16_t)EXP_I2C_SCL_PIN)
#define SCL_LOW()   (EXP_I2C_PORT->BSRRH = (uint16_t)EXP_I2C_SCL_PIN)
#define SDA_HIGH()  (EXP_I2C_PORT->BSRRL = (uint16_t)EXP_I2C_SDA_PIN)
#define SDA_LOW()   (EXP_I2C_PORT->BSRRH = (uint16_t)EXP_I2C_SDA_PIN)
#define SDA_READ()  (((EXP_I2C_PORT->IDR & EXP_I2C_SDA_PIN) != 0U) ? 1u : 0u)

static void i2c_delay(void)
{
    BSP_DelayUs(I2C_SOFT_HALF_BIT_US);
}

static void i2c_stop(void)
{
    SDA_LOW();
    i2c_delay();
    SCL_HIGH();
    i2c_delay();
    SDA_HIGH();
    i2c_delay();
}

static void i2c_start(void)
{
    SDA_HIGH();
    SCL_HIGH();
    i2c_delay();
    SDA_LOW();
    i2c_delay();
    SCL_LOW();
    i2c_delay();
}

static void i2c_send_byte(uint8_t value)
{
    uint8_t i;

    for (i = 0u; i < 8u; i++) {
        if ((value & 0x80u) != 0u) {
            SDA_HIGH();
        } else {
            SDA_LOW();
        }
        i2c_delay();
        SCL_HIGH();
        i2c_delay();
        SCL_LOW();
        i2c_delay();          /* tHD;DAT: keep SDA stable after SCL falls */
        if (i == 7u) {
            SDA_HIGH();       /* release SDA for the ACK bit */
        }
        value <<= 1;
    }
}

static uint8_t i2c_read_byte(void)
{
    uint8_t i;
    uint8_t value = 0u;

    for (i = 0u; i < 8u; i++) {
        value <<= 1;
        SCL_HIGH();
        i2c_delay();
        if (SDA_READ() != 0u) {
            value++;
        }
        SCL_LOW();
        i2c_delay();
    }
    return value;
}

/* @return 0 = ACK, 1 = NACK */
static uint8_t i2c_wait_ack(void)
{
    uint8_t nack;

    SDA_HIGH();
    i2c_delay();
    SCL_HIGH();
    i2c_delay();
    nack = (SDA_READ() == 0u) ? 0u : 1u;
    SCL_LOW();
    i2c_delay();
    return nack;
}

static void i2c_master_nack(void)
{
    SDA_HIGH();
    i2c_delay();
    SCL_HIGH();
    i2c_delay();
    SCL_LOW();
    i2c_delay();
}

static void i2c_master_ack(void)
{
    SDA_LOW();
    i2c_delay();
    SCL_HIGH();
    i2c_delay();
    SCL_LOW();
    i2c_delay();
    SDA_HIGH();
}

void BSP_I2C_Soft_Start(void)
{
    i2c_start();
}

void BSP_I2C_Soft_Stop(void)
{
    i2c_stop();
}

int BSP_I2C_Soft_WriteByte(uint8_t value)
{
    i2c_send_byte(value);
    return (i2c_wait_ack() == 0u) ? 0 : -1;
}

uint8_t BSP_I2C_Soft_ReadByte(int ack)
{
    uint8_t value = i2c_read_byte();

    if (ack != 0) {
        i2c_master_ack();
    } else {
        i2c_master_nack();
    }
    return value;
}

void BSP_I2C_Soft_Init(void)
{
    GPIO_InitTypeDef gpio = {0};

    /* The bit-bang timing uses DWT; make the delay service ready first. */
    BSP_Delay_Init();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    gpio.Pin  = EXP_I2C_SCL_PIN | EXP_I2C_SDA_PIN;
    gpio.Mode = GPIO_MODE_OUTPUT_OD;
    gpio.Pull = GPIO_NOPULL;              /* external 4.7 kOhm pull-ups */
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Alternate = 0u;
    HAL_GPIO_Init(EXP_I2C_PORT, &gpio);

    SCL_HIGH();
    SDA_HIGH();
    BSP_I2C_Soft_BusRecover();
}

void BSP_I2C_Soft_BusRecover(void)
{
    uint8_t i;

    /* If a slave is holding SDA low, clock it out and issue a STOP. */
    SDA_HIGH();
    for (i = 0u; i < 9u; i++) {
        SCL_LOW();
        i2c_delay();
        SCL_HIGH();
        i2c_delay();
    }
    i2c_stop();
}

int BSP_I2C_Soft_Probe(uint8_t addr7)
{
    int result = 0;

    i2c_start();
    i2c_send_byte((uint8_t)((addr7 << 1) | 0u));
    if (i2c_wait_ack() != 0u) {
        result = -1;
    }
    i2c_stop();
    return result;
}

int BSP_I2C_Soft_WriteReg(uint8_t addr7, uint8_t reg, uint8_t value)
{
    int result = 0;

    i2c_start();
    i2c_send_byte((uint8_t)((addr7 << 1) | 0u));
    if (i2c_wait_ack() != 0u) {
        result = -1;
    } else {
        i2c_send_byte(reg);
        if (i2c_wait_ack() != 0u) {
            result = -1;
        } else {
            i2c_send_byte(value);
            if (i2c_wait_ack() != 0u) {
                result = -1;
            }
        }
    }
    i2c_stop();
    return result;
}

int BSP_I2C_Soft_ReadReg(uint8_t addr7, uint8_t reg, uint8_t *value)
{
    int result = 0;

    if (value == NULL) {
        return -1;
    }

    i2c_start();
    i2c_send_byte((uint8_t)((addr7 << 1) | 0u));
    if (i2c_wait_ack() != 0u) {
        result = -1;
    } else {
        i2c_send_byte(reg);
        if (i2c_wait_ack() != 0u) {
            result = -1;
        } else {
            i2c_start();      /* repeated START */
            i2c_send_byte((uint8_t)((addr7 << 1) | 1u));
            if (i2c_wait_ack() != 0u) {
                result = -1;
            } else {
                *value = i2c_read_byte();
                i2c_master_nack();
            }
        }
    }
    i2c_stop();
    return result;
}
