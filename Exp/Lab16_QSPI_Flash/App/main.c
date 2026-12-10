/**
 * @file main.c
 * @brief Lab16: W25Q256JVEIQ 32 MB QSPI NOR flash on QUADSPI_BK1.
 *
 * The board documentation names the part (W25Q256JVEIQ, QSPI_BK1) but not
 * the pin mapping, and the two plausible mappings conflict with each
 * other, so the lab probes both:
 *
 *   map B  PB2 CLK, PB6 NCS, PD11/PD12/PE2/PD13 IO0..IO3   (H743 typical)
 *   map A  PF10 CLK, PG6 NCS, PF8/PF9/PF7/PF6 IO0..IO3     (vendor demo)
 *
 * A JEDEC ID that is neither 0x00 nor 0xFF means the mapping is right.
 * Note that map A shares PF10/PG6 with the RGB panel (DE / R7), so with
 * that mapping the panel must not be used at the same time.
 *
 * Checks:
 *   1. JEDEC ID (expect EF 40 19 for W25Q256) and status registers;
 *   2. erase one 4 KB sector, confirm it reads 0xFF;
 *   3. page program 256 bytes, read back and verify;
 *   4. set the QE bit and repeat the read with the 0x6B quad command.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "bsp_delay.h"

#include <string.h>

#define FLASH_SECTOR_ADDR   ((uint32_t)0x00FFF000UL)   /* last 4 KB below 16 MB */
#define FLASH_PAGE_BYTES    256u
#define QSPI_TIMEOUT_MS     1000u

#define CMD_WRITE_ENABLE    0x06u
#define CMD_READ_STATUS1    0x05u
#define CMD_READ_STATUS2    0x35u
#define CMD_WRITE_STATUS2   0x31u
#define CMD_READ_DATA       0x03u
#define CMD_FAST_READ       0x0Bu
#define CMD_QUAD_READ       0x6Bu
#define CMD_PAGE_PROGRAM    0x02u
#define CMD_SECTOR_ERASE    0x20u
#define CMD_JEDEC_ID        0x9Fu
#define CMD_ENTER_4BYTE     0xB7u

QSPI_HandleTypeDef hqspi;

typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
    uint32_t af;
} qspi_pin_t;

typedef struct {
    const char *name;
    qspi_pin_t clk;
    qspi_pin_t ncs;
    qspi_pin_t io[4];
    uint8_t usable;
} qspi_map_t;

static qspi_map_t s_maps[] = {
    {
        /* Schematic: CS# PB6, CLK PB2, IO0..IO3 = PF8/PF9/PF7/PF6 */
        "PB2/PB6/PF6-9 (schematic)",
        { GPIOB, GPIO_PIN_2, GPIO_AF9_QUADSPI },
        { GPIOB, GPIO_PIN_6, GPIO_AF10_QUADSPI },
        {
            { GPIOF, GPIO_PIN_8, GPIO_AF10_QUADSPI },
            { GPIOF, GPIO_PIN_9, GPIO_AF10_QUADSPI },
            { GPIOF, GPIO_PIN_7, GPIO_AF9_QUADSPI },
            { GPIOF, GPIO_PIN_6, GPIO_AF9_QUADSPI },
        },
        0u,
    },
    {
        "PB2/PB6/PD11-13/PE2",
        { GPIOB, GPIO_PIN_2, GPIO_AF9_QUADSPI },
        { GPIOB, GPIO_PIN_6, GPIO_AF10_QUADSPI },
        {
            { GPIOD, GPIO_PIN_11, GPIO_AF9_QUADSPI },
            { GPIOD, GPIO_PIN_12, GPIO_AF9_QUADSPI },
            { GPIOE, GPIO_PIN_2,  GPIO_AF9_QUADSPI },
            { GPIOD, GPIO_PIN_13, GPIO_AF9_QUADSPI },
        },
        0u,
    },
    {
        "PF10/PG6/PF6-9 (vendor)",
        { GPIOF, GPIO_PIN_10, GPIO_AF9_QUADSPI },
        { GPIOG, GPIO_PIN_6,  GPIO_AF10_QUADSPI },
        {
            { GPIOF, GPIO_PIN_8, GPIO_AF10_QUADSPI },
            { GPIOF, GPIO_PIN_9, GPIO_AF10_QUADSPI },
            { GPIOF, GPIO_PIN_7, GPIO_AF9_QUADSPI },
            { GPIOF, GPIO_PIN_6, GPIO_AF9_QUADSPI },
        },
        0u,
    },
};
#define MAP_COUNT (sizeof(s_maps) / sizeof(s_maps[0]))

static const qspi_map_t *s_map;

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

static void qspi_set_pin(const qspi_pin_t *p)
{
    GPIO_InitTypeDef gpio = {0};

    if (p->port == GPIOB) {
        __HAL_RCC_GPIOB_CLK_ENABLE();
    } else if (p->port == GPIOD) {
        __HAL_RCC_GPIOD_CLK_ENABLE();
    } else if (p->port == GPIOE) {
        __HAL_RCC_GPIOE_CLK_ENABLE();
    } else if (p->port == GPIOF) {
        __HAL_RCC_GPIOF_CLK_ENABLE();
    } else if (p->port == GPIOG) {
        __HAL_RCC_GPIOG_CLK_ENABLE();
    }

    gpio.Pin = p->pin;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = p->af;
    HAL_GPIO_Init(p->port, &gpio);
}

static void qspi_apply_map(const qspi_map_t *map)
{
    uint32_t i;

    s_map = map;
    qspi_set_pin(&map->clk);
    qspi_set_pin(&map->ncs);
    for (i = 0u; i < 4u; i++) {
        qspi_set_pin(&map->io[i]);
    }
}

static int qspi_core_init(void)
{
    __HAL_RCC_QSPI_CLK_ENABLE();

    (void)memset(&hqspi, 0, sizeof(hqspi));
    hqspi.Instance = QUADSPI;
    hqspi.Init.ClockPrescaler = 3u;            /* HCLK 200 / 4 = 50 MHz */
    hqspi.Init.FifoThreshold = 4u;
    hqspi.Init.SampleShifting = QSPI_SAMPLE_SHIFTING_NONE;
    hqspi.Init.FlashSize = 24u;                /* 2^(24+1) = 32 MB */
    hqspi.Init.ChipSelectHighTime = QSPI_CS_HIGH_TIME_4_CYCLE;
    hqspi.Init.ClockMode = QSPI_CLOCK_MODE_0;
    hqspi.Init.FlashID = QSPI_FLASH_ID_1;
    hqspi.Init.DualFlash = QSPI_DUALFLASH_DISABLE;

    return (HAL_QSPI_Init(&hqspi) == HAL_OK) ? 0 : -1;
}

static int qspi_cmd_read(uint8_t instruction, uint32_t address, uint8_t *buf,
                         uint32_t len, uint32_t address_mode, uint32_t data_mode,
                         uint32_t dummy)
{
    QSPI_CommandTypeDef cmd;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = instruction;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.Address = address;
    cmd.AddressSize = QSPI_ADDRESS_24_BITS;
    cmd.AddressMode = address_mode;
    cmd.DataMode = data_mode;
    cmd.NbData = len;
    cmd.DummyCycles = dummy;
    cmd.SIOOMode = QSPI_SIOO_INST_EVERY_CMD;
    cmd.AlternateByteMode = QSPI_ALTERNATE_BYTES_NONE;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return (HAL_QSPI_Receive(&hqspi, buf, QSPI_TIMEOUT_MS) == HAL_OK) ? 0 : -1;
}

static int qspi_read_status(uint8_t instruction, uint8_t *value)
{
    uint8_t buf[1] = {0u};

    if (qspi_cmd_read(instruction, 0u, buf, 1u, QSPI_ADDRESS_NONE,
                      QSPI_DATA_1_LINE, 0u) != 0) {
        return -1;
    }
    *value = buf[0];
    return 0;
}

static int qspi_read_jedec(uint8_t id[3])
{
    return qspi_cmd_read(CMD_JEDEC_ID, 0u, id, 3u, QSPI_ADDRESS_NONE,
                         QSPI_DATA_1_LINE, 0u);
}

static int qspi_write_enable(void)
{
    QSPI_CommandTypeDef cmd;
    uint8_t status = 0u;
    uint32_t guard = 0u;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_WRITE_ENABLE;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.AddressMode = QSPI_ADDRESS_NONE;
    cmd.DataMode = QSPI_DATA_NONE;
    cmd.NbData = 0u;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }

    /* Wait for WEL (bit 1) in status register 1. */
    do {
        if (qspi_read_status(CMD_READ_STATUS1, &status) != 0) {
            return -1;
        }
        if ((status & 0x02u) != 0u) {
            return 0;
        }
        HAL_Delay(1u);
    } while (++guard < 100u);

    return -1;
}

static int qspi_wait_busy(void)
{
    uint8_t status = 0u;
    uint32_t guard = 0u;

    do {
        if (qspi_read_status(CMD_READ_STATUS1, &status) != 0) {
            return -1;
        }
        if ((status & 0x01u) == 0u) {
            return 0;
        }
        HAL_Delay(1u);
    } while (++guard < 2000u);

    return -1;
}

static int qspi_sector_erase(uint32_t address)
{
    QSPI_CommandTypeDef cmd;

    if (qspi_write_enable() != 0) {
        return -1;
    }

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_SECTOR_ERASE;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.Address = address;
    cmd.AddressSize = QSPI_ADDRESS_24_BITS;
    cmd.AddressMode = QSPI_ADDRESS_1_LINE;
    cmd.DataMode = QSPI_DATA_NONE;
    cmd.NbData = 0u;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return qspi_wait_busy();
}

static int qspi_page_program(uint32_t address, const uint8_t *data, uint32_t len)
{
    QSPI_CommandTypeDef cmd;

    if (qspi_write_enable() != 0) {
        return -1;
    }

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_PAGE_PROGRAM;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.Address = address;
    cmd.AddressSize = QSPI_ADDRESS_24_BITS;
    cmd.AddressMode = QSPI_ADDRESS_1_LINE;
    cmd.DataMode = QSPI_DATA_1_LINE;
    cmd.NbData = len;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    if (HAL_QSPI_Transmit(&hqspi, (uint8_t *)data, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return qspi_wait_busy();
}

/* Probe both pin mappings; a plausible JEDEC ID selects the right one. */
static const qspi_map_t *qspi_find_map(uint8_t id[3])
{
    uint32_t i;

    for (i = 0u; i < MAP_COUNT; i++) {
        BSP_UART_Printf("[Lab16] trying map %s\r\n", s_maps[i].name);
        qspi_apply_map(&s_maps[i]);
        if (qspi_core_init() != 0) {
            BSP_UART_SendString("[Lab16]   HAL_QSPI_Init FAILED\r\n");
            continue;
        }
        (void)memset(id, 0, 3);
        if (qspi_read_jedec(id) != 0) {
            BSP_UART_SendString("[Lab16]   JEDEC read FAILED\r\n");
            continue;
        }
        BSP_UART_Printf("[Lab16]   ID = %02X %02X %02X\r\n",
                        id[0], id[1], id[2]);
        if (id[0] != 0x00u && id[0] != 0xFFu) {
            return &s_maps[i];
        }
    }
    return 0;
}

static uint32_t verify_pattern(const uint8_t *buf, uint32_t len, uint8_t seed)
{
    uint32_t i;
    uint32_t err = 0u;

    for (i = 0u; i < len; i++) {
        if (buf[i] != (uint8_t)(seed + i)) {
            err++;
        }
    }
    return err;
}

int main(void)
{
    uint8_t id[3] = {0u, 0u, 0u};
    uint8_t status1 = 0u;
    uint8_t status2 = 0u;
    uint8_t buf[FLASH_PAGE_BYTES];
    uint32_t i;
    uint32_t err;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab16] W25Q256JVEIQ 32 MB QSPI NOR flash\r\n");

    if (qspi_find_map(id) == 0) {
        fail_loop("[Lab16] no usable QSPI mapping (check the board)\r\n");
    }
    BSP_UART_Printf("[Lab16] mapping : %s\r\n", s_map->name);
    BSP_UART_Printf("[Lab16] JEDEC ID: %02X %02X %02X (%s)\r\n",
                    id[0], id[1], id[2],
                    (id[0] == 0xEFu) ? "Winbond" : "unknown vendor");

    if (qspi_read_status(CMD_READ_STATUS1, &status1) == 0 &&
        qspi_read_status(CMD_READ_STATUS2, &status2) == 0) {
        BSP_UART_Printf("[Lab16] SR1=0x%02X SR2=0x%02X (QE=%u)\r\n",
                        status1, status2, (unsigned)((status2 >> 1) & 1u));
    }

    /* ---- 1. erase one sector ---- */
    BSP_UART_Printf("[Lab16] erase sector @0x%06lX\r\n",
                    (unsigned long)FLASH_SECTOR_ADDR);
    if (qspi_sector_erase(FLASH_SECTOR_ADDR) != 0) {
        fail_loop("[Lab16] sector erase FAILED\r\n");
    }
    if (qspi_cmd_read(CMD_READ_DATA, FLASH_SECTOR_ADDR, buf, 32u,
                      QSPI_ADDRESS_1_LINE, QSPI_DATA_1_LINE, 0u) != 0) {
        fail_loop("[Lab16] read after erase FAILED\r\n");
    }
    err = 0u;
    for (i = 0u; i < 32u; i++) {
        if (buf[i] != 0xFFu) {
            err++;
        }
    }
    BSP_UART_Printf("[Lab16] erased check: %s (%lu/32 not 0xFF)\r\n",
                    (err == 0u) ? "PASS" : "FAIL", (unsigned long)err);

    /* ---- 2. page program + verify ---- */
    for (i = 0u; i < FLASH_PAGE_BYTES; i++) {
        buf[i] = (uint8_t)(0x5Au + i);
    }
    BSP_UART_Printf("[Lab16] program %lu bytes @0x%06lX\r\n",
                    (unsigned long)FLASH_PAGE_BYTES,
                    (unsigned long)FLASH_SECTOR_ADDR);
    if (qspi_page_program(FLASH_SECTOR_ADDR, buf, FLASH_PAGE_BYTES) != 0) {
        fail_loop("[Lab16] page program FAILED\r\n");
    }

    (void)memset(buf, 0, sizeof(buf));
    if (qspi_cmd_read(CMD_READ_DATA, FLASH_SECTOR_ADDR, buf, FLASH_PAGE_BYTES,
                      QSPI_ADDRESS_1_LINE, QSPI_DATA_1_LINE, 0u) != 0) {
        fail_loop("[Lab16] read back FAILED\r\n");
    }
    err = verify_pattern(buf, FLASH_PAGE_BYTES, 0x5Au);
    BSP_UART_Printf("[Lab16] program check: %s (%lu/%lu wrong)\r\n",
                    (err == 0u) ? "PASS" : "FAIL",
                    (unsigned long)err, (unsigned long)FLASH_PAGE_BYTES);

    /* ---- 3. quad enable + 0x6B read ---- */
    if (status2 == 0u) {
        (void)qspi_read_status(CMD_READ_STATUS2, &status2);
    }
    if ((status2 & 0x02u) == 0u) {
        QSPI_CommandTypeDef cmd;

        if (qspi_write_enable() == 0) {
            (void)memset(&cmd, 0, sizeof(cmd));
            cmd.Instruction = CMD_WRITE_STATUS2;
            cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
            cmd.AddressMode = QSPI_ADDRESS_NONE;
            cmd.DataMode = QSPI_DATA_1_LINE;
            cmd.NbData = 1u;
            if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) == HAL_OK) {
                uint8_t sr2 = (uint8_t)(status2 | 0x02u);

                (void)HAL_QSPI_Transmit(&hqspi, &sr2, QSPI_TIMEOUT_MS);
            }
            (void)qspi_wait_busy();
            (void)qspi_read_status(CMD_READ_STATUS2, &status2);
        }
    }

    (void)memset(buf, 0, sizeof(buf));
    if (qspi_cmd_read(CMD_QUAD_READ, FLASH_SECTOR_ADDR, buf, FLASH_PAGE_BYTES,
                      QSPI_ADDRESS_1_LINE, QSPI_DATA_4_LINES, 8u) != 0) {
        BSP_UART_SendString("[Lab16] quad read FAILED\r\n");
    } else {
        err = verify_pattern(buf, FLASH_PAGE_BYTES, 0x5Au);
        BSP_UART_Printf("[Lab16] quad read : %s (SR2 QE=%u, %lu wrong)\r\n",
                        (err == 0u) ? "PASS" : "FAIL",
                        (unsigned)((status2 >> 1) & 1u),
                        (unsigned long)err);
    }

    BSP_UART_SendString("[Lab16] done, LED heartbeat\r\n");
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
