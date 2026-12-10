/**
 * @file main.c
 * @brief Lab17: AT24C128C I2C EEPROM (128 Kbit = 16 KB) on the shared
 *        software I2C bus (PB8 SCL / PB7 SDA, address 0x50).
 *
 * Besides MCP23017 #1/#2 this bus also carries the EEPROM, so the lab
 * starts by scanning for all three devices.
 *
 * Checks:
 *   1. device scan (0x26 / 0x27 / 0x50);
 *   2. 64-byte page write at 0x0000, ACK-poll the 5 ms write cycle,
 *      read back and verify;
 *   3. byte write + random read at 0x0100;
 *   4. page wrap: writing across a 64-byte boundary wraps inside the
 *      page (the classic AT24Cxx pitfall) -- demonstrated and verified;
 *   5. power-on counter at 0x0200: increment on every reset, so the
 *      value survives power cycles.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "bsp_i2c_soft.h"

#include <string.h>

#define EE_ADDR7      0x50u
#define EE_PAGE_SIZE  64u
#define EE_SIZE       16384u
#define EE_WRITE_MS   10u

#define EE_PAGE_ADDR   0x0000u
#define EE_BYTE_ADDR   0x0100u
#define EE_WRAP_ADDR   0x0080u      /* page base for the wrap test */
#define EE_COUNTER     0x0200u

#define MCP1_ADDR7     0x26u
#define MCP2_ADDR7     0x27u

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

/* ACK polling: the device NACKs while the internal write cycle runs. */
static int ee_wait_ready(uint32_t timeout_ms)
{
    uint32_t i;

    for (i = 0u; i < timeout_ms; i++) {
        if (BSP_I2C_Soft_Probe(EE_ADDR7) == 0) {
            return 0;
        }
        HAL_Delay(1u);
    }
    return -1;
}

static int ee_write(uint16_t addr, const uint8_t *buf, uint16_t len)
{
    uint16_t i;

    if (len == 0u) {
        return 0;
    }

    BSP_I2C_Soft_Start();
    if (BSP_I2C_Soft_WriteByte((uint8_t)(EE_ADDR7 << 1)) != 0) {
        BSP_I2C_Soft_Stop();
        return -1;
    }
    if (BSP_I2C_Soft_WriteByte((uint8_t)(addr >> 8)) != 0 ||
        BSP_I2C_Soft_WriteByte((uint8_t)(addr & 0xFFu)) != 0) {
        BSP_I2C_Soft_Stop();
        return -1;
    }
    for (i = 0u; i < len; i++) {
        if (BSP_I2C_Soft_WriteByte(buf[i]) != 0) {
            BSP_I2C_Soft_Stop();
            return -1;
        }
    }
    BSP_I2C_Soft_Stop();

    return ee_wait_ready(EE_WRITE_MS);
}

static int ee_read(uint16_t addr, uint8_t *buf, uint16_t len)
{
    uint16_t i;

    if (len == 0u) {
        return 0;
    }

    BSP_I2C_Soft_Start();
    if (BSP_I2C_Soft_WriteByte((uint8_t)(EE_ADDR7 << 1)) != 0) {
        BSP_I2C_Soft_Stop();
        return -1;
    }
    if (BSP_I2C_Soft_WriteByte((uint8_t)(addr >> 8)) != 0 ||
        BSP_I2C_Soft_WriteByte((uint8_t)(addr & 0xFFu)) != 0) {
        BSP_I2C_Soft_Stop();
        return -1;
    }

    /* Repeated START switches to the read direction. */
    BSP_I2C_Soft_Start();
    if (BSP_I2C_Soft_WriteByte((uint8_t)((EE_ADDR7 << 1) | 1u)) != 0) {
        BSP_I2C_Soft_Stop();
        return -1;
    }
    for (i = 0u; i < len; i++) {
        buf[i] = BSP_I2C_Soft_ReadByte((i + 1u < len) ? 1 : 0);
    }
    BSP_I2C_Soft_Stop();
    return 0;
}

static uint32_t verify_u8(const uint8_t *buf, uint16_t len, uint8_t seed)
{
    uint16_t i;
    uint32_t err = 0u;

    for (i = 0u; i < len; i++) {
        if (buf[i] != (uint8_t)(seed + i)) {
            err++;
        }
    }
    return err;
}

static void dump(const uint8_t *buf, uint16_t len)
{
    uint16_t i;

    for (i = 0u; i < len; i++) {
        BSP_UART_Printf("%02X ", buf[i]);
    }
    BSP_UART_SendString("\r\n");
}

int main(void)
{
    uint8_t buf[EE_PAGE_SIZE];
    uint8_t val;
    uint16_t i;
    uint32_t err;
    uint16_t counter;
    uint32_t t0;
    uint32_t cycles;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);
    BSP_I2C_Soft_Init();

    BSP_UART_SendString("\r\n[Lab17] AT24C128C EEPROM on PB8/PB7 (0x50)\r\n");
    BSP_UART_Printf("[Lab17] size %lu bytes, page %lu bytes, 16-bit word address\r\n",
                    (unsigned long)EE_SIZE, (unsigned long)EE_PAGE_SIZE);

    /* ---- 1. bus scan ---- */
    BSP_UART_Printf("[Lab17] scan: 0x26 %s, 0x27 %s, 0x50 %s\r\n",
                    (BSP_I2C_Soft_Probe(MCP1_ADDR7) == 0) ? "ACK" : "--",
                    (BSP_I2C_Soft_Probe(MCP2_ADDR7) == 0) ? "ACK" : "--",
                    (BSP_I2C_Soft_Probe(EE_ADDR7) == 0) ? "ACK" : "--");
    if (BSP_I2C_Soft_Probe(EE_ADDR7) != 0) {
        fail_loop("[Lab17] EEPROM not found on 0x50\r\n");
    }

    /* ---- 2. page write + verify ---- */
    for (i = 0u; i < EE_PAGE_SIZE; i++) {
        buf[i] = (uint8_t)(0x30u + i);
    }
    BSP_UART_Printf("[Lab17] page write %lu B @0x%04X\r\n",
                    (unsigned long)EE_PAGE_SIZE, (unsigned)EE_PAGE_ADDR);
    t0 = HAL_GetTick();
    if (ee_write(EE_PAGE_ADDR, buf, EE_PAGE_SIZE) != 0) {
        fail_loop("[Lab17] page write FAILED\r\n");
    }
    cycles = HAL_GetTick() - t0;

    (void)memset(buf, 0, sizeof(buf));
    if (ee_read(EE_PAGE_ADDR, buf, EE_PAGE_SIZE) != 0) {
        fail_loop("[Lab17] page read FAILED\r\n");
    }
    err = verify_u8(buf, EE_PAGE_SIZE, 0x30u);
    BSP_UART_Printf("[Lab17] page check: %s (%lu/%lu wrong, write cycle ~%lu ms)\r\n",
                    (err == 0u) ? "PASS" : "FAIL",
                    (unsigned long)err, (unsigned long)EE_PAGE_SIZE,
                    (unsigned long)cycles);

    /* ---- 3. byte write + random read ---- */
    val = 0xA5u;
    if (ee_write(EE_BYTE_ADDR, &val, 1u) != 0) {
        fail_loop("[Lab17] byte write FAILED\r\n");
    }
    val = 0u;
    if (ee_read(EE_BYTE_ADDR, &val, 1u) != 0) {
        fail_loop("[Lab17] byte read FAILED\r\n");
    }
    BSP_UART_Printf("[Lab17] byte @0x%04X = 0x%02X (%s)\r\n",
                    (unsigned)EE_BYTE_ADDR, val,
                    (val == 0xA5u) ? "PASS" : "FAIL");

    /* ---- 4. page wrap ---- */
    {
        uint8_t four[4] = {0xAAu, 0xBBu, 0xCCu, 0xDDu};
        uint8_t back[4] = {0u, 0u, 0u, 0u};

        BSP_UART_Printf("[Lab17] page wrap: write 4 B @0x%04X (2 bytes before the page end)\r\n",
                        (unsigned)(EE_WRAP_ADDR + EE_PAGE_SIZE - 2u));
        if (ee_write((uint16_t)(EE_WRAP_ADDR + EE_PAGE_SIZE - 2u), four, 4u) != 0) {
            fail_loop("[Lab17] wrap write FAILED\r\n");
        }
        (void)ee_read((uint16_t)(EE_WRAP_ADDR + EE_PAGE_SIZE - 2u), back, 2u);
        (void)ee_read(EE_WRAP_ADDR, back + 2, 2u);
        BSP_UART_SendString("[Lab17] read back: ");
        dump(back, 4u);
        BSP_UART_Printf("[Lab17] wrap check: %s (expect AA BB CC DD)\r\n",
                        (back[0] == 0xAAu && back[1] == 0xBBu &&
                         back[2] == 0xCCu && back[3] == 0xDDu) ? "PASS" : "FAIL");
    }

    /* ---- 5. power-on counter (survives power cycles) ---- */
    counter = 0u;
    if (ee_read(EE_COUNTER, (uint8_t *)&counter, 2u) != 0) {
        fail_loop("[Lab17] counter read FAILED\r\n");
    }
    if (counter == 0xFFFFu) {
        counter = 0u;
    }
    counter++;
    if (ee_write(EE_COUNTER, (uint8_t *)&counter, 2u) != 0) {
        fail_loop("[Lab17] counter write FAILED\r\n");
    }
    {
        uint16_t check = 0u;

        if (ee_read(EE_COUNTER, (uint8_t *)&check, 2u) != 0) {
            fail_loop("[Lab17] counter verify FAILED\r\n");
        }
        BSP_UART_Printf("[Lab17] power-on counter = %u (%s)\r\n",
                        (unsigned)check,
                        (check == counter) ? "PASS" : "FAIL");
    }

    BSP_UART_SendString("[Lab17] done, LED heartbeat\r\n");
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
