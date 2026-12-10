/**
 * @file xo2_modea.c
 * @brief Minimal XO2 ModeA FMC16 client (keys / 7-seg / LEDs).
 *
 * Ported from the XO2 colleague's handoff:
 *   XO2交接/STM32_ModeA/Core/Src/Tasks/platform/fmc_link.c
 *   XO2交接/STM32_ModeA/Core/Src/Tasks/common/experiment_data.c
 * The packet layout, CRC16/CRC32 and FMC timing are unchanged.
 */
#include "xo2_modea.h"
#include "stm32h7xx_hal.h"

#include <stddef.h>
#include <string.h>

#define XO2_FMC_BASE              0x60000000UL
#define XO2_SOF0                  0xA55AU
#define XO2_SOF1                  0x5AA5U
#define XO2_VERSION_HEADER        0x100DU
#define XO2_TYPE_COMMAND          0x30U
#define XO2_TYPE_RESPONSE         0x31U
#define XO2_CHANNEL_COMMAND       0x0002U
#define XO2_OP_GET_STATUS         0x0003U
#define XO2_OP_SET_DISPLAY        0x0006U
#define XO2_OP_SET_LED            0x0007U
#define XO2_OP_SET_SEG_RAW        0x0008U
#define XO2_SCHEMA_V1_0           0x0100U
#define XO2_STATUS_OK             0x0000U
#define XO2_COMMAND_WORDS         19U
#define XO2_STATUS_WORDS          29U
#define XO2_GENERIC_WORDS         25U
#define XO2_MIN_PACKET_WORDS      15U
#define XO2_MAX_PACKET_WORDS      64U
#define XO2_MAX_EMPTY_READS       4096U
#define XO2_MAX_PACKETS           8U
#define XO2_BRIDGE_SETTLE_US      5U
#define XO2_VALID_MINIMUM         0x0006U
#define XO2_VALID_KNOWN_MASK      0x0307U

static SRAM_HandleTypeDef s_sram;
static uint32_t s_sequence = 1U;
static uint32_t s_transaction = 1U;

static uint16_t xo2_read_word(void)
{
    return *(volatile uint16_t *)XO2_FMC_BASE;
}

static void xo2_write_word(uint16_t word)
{
    *(volatile uint16_t *)XO2_FMC_BASE = word;
}

static void xo2_delay_cycles(uint32_t cycles)
{
    uint32_t start = DWT->CYCCNT;
    while ((uint32_t)(DWT->CYCCNT - start) < cycles) {
        __NOP();
    }
}

static void xo2_bridge_enable(void)
{
    HAL_GPIO_WritePin(GPIOH, GPIO_PIN_8, GPIO_PIN_RESET);
    __DSB();
    xo2_delay_cycles((SystemCoreClock / 1000000U) * XO2_BRIDGE_SETTLE_US);
}

static void xo2_bridge_disable(void)
{
    __DSB();
    HAL_GPIO_WritePin(GPIOH, GPIO_PIN_8, GPIO_PIN_SET);
    __DSB();
}

static void xo2_fmc_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    RCC_PeriphCLKInitTypeDef periph = {0};

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_FMC_CLK_ENABLE();

    /* FMC kernel clock from PLL2, same as the XO2 handoff project. */
    periph.PeriphClockSelection = RCC_PERIPHCLK_FMC;
    periph.PLL2.PLL2M = 5U;
    periph.PLL2.PLL2N = 60U;
    periph.PLL2.PLL2P = 2U;
    periph.PLL2.PLL2Q = 2U;
    periph.PLL2.PLL2R = 2U;
    periph.PLL2.PLL2RGE = RCC_PLL2VCIRANGE_2;
    periph.PLL2.PLL2VCOSEL = RCC_PLL2VCOWIDE;
    periph.PLL2.PLL2FRACN = 0U;
    periph.FmcClockSelection = RCC_FMCCLKSOURCE_PLL2;
    (void)HAL_RCCEx_PeriphCLKConfig(&periph);

    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF12_FMC;

    /* Address / SDRAM control pins (only the bank1 pins are actually used;
     * the rest are configured as in the XO2 handoff to keep the board state
     * identical to the reference project). */
    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 |
               GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_11 | GPIO_PIN_12 |
               GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOF, &gpio);

    gpio.Pin = GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_5;
    HAL_GPIO_Init(GPIOH, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_4 |
               GPIO_PIN_5 | GPIO_PIN_8 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOG, &gpio);

    gpio.Pin = GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 |
               GPIO_PIN_11 | GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_14 |
               GPIO_PIN_15 | GPIO_PIN_0 | GPIO_PIN_1;
    HAL_GPIO_Init(GPIOE, &gpio);

    gpio.Pin = GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_14 |
               GPIO_PIN_15 | GPIO_PIN_0 | GPIO_PIN_1;
    HAL_GPIO_Init(GPIOD, &gpio);

    /* NE1 is PC7 on the ModeA board (AF9). */
    gpio.Pin = GPIO_PIN_7;
    gpio.Pull = GPIO_NOPULL;
    gpio.Alternate = GPIO_AF9_FMC;
    HAL_GPIO_Init(GPIOC, &gpio);

    /* NOE / NWE. */
    gpio.Pin = GPIO_PIN_4 | GPIO_PIN_5;
    gpio.Pull = GPIO_NOPULL;
    gpio.Alternate = GPIO_AF12_FMC;
    HAL_GPIO_Init(GPIOD, &gpio);

    /* PH7 = BSW bus-switch enable, PH8 = FMC bridge enable (both active low
     * in the XO2 ModeA reference).  PH7 must stay HIGH while PH8 is pulsed
     * LOW for each FMC transaction. */
    gpio.Pin = GPIO_PIN_7 | GPIO_PIN_8;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(GPIOH, &gpio);
    HAL_GPIO_WritePin(GPIOH, GPIO_PIN_7 | GPIO_PIN_8, GPIO_PIN_SET);
}

static void xo2_mpu_config(void)
{
    MPU_Region_InitTypeDef mpu = {0};

    /* XO2 handoff: FMC Bank1 (0x60000000, 64 KB) must be non-cacheable and
     * non-bufferable, otherwise D-Cache can return stale FMC words. */
    HAL_MPU_Disable();
    mpu.Enable = MPU_REGION_ENABLE;
    mpu.Number = MPU_REGION_NUMBER2;
    mpu.BaseAddress = 0x60000000UL;
    mpu.Size = MPU_REGION_SIZE_64KB;
    mpu.SubRegionDisable = 0x0U;
    mpu.TypeExtField = MPU_TEX_LEVEL0;
    mpu.AccessPermission = MPU_REGION_FULL_ACCESS;
    mpu.DisableExec = MPU_INSTRUCTION_ACCESS_DISABLE;
    mpu.IsShareable = MPU_ACCESS_NOT_SHAREABLE;
    mpu.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
    mpu.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;
    HAL_MPU_ConfigRegion(&mpu);
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

static int xo2_fmc_init(void)
{
    FMC_NORSRAM_TimingTypeDef timing = {0};

    xo2_fmc_gpio_init();

    timing.AddressSetupTime = 4U;
    timing.AddressHoldTime = 6U;
    timing.DataSetupTime = 31U;
    timing.BusTurnAroundDuration = 10U;
    timing.CLKDivision = 2U;
    timing.DataLatency = 2U;
    timing.AccessMode = FMC_ACCESS_MODE_A;

    s_sram.Instance = FMC_NORSRAM_DEVICE;
    s_sram.Extended = FMC_NORSRAM_EXTENDED_DEVICE;

    s_sram.Init.NSBank = FMC_NORSRAM_BANK1;
    s_sram.Init.DataAddressMux = FMC_DATA_ADDRESS_MUX_DISABLE;
    s_sram.Init.MemoryType = FMC_MEMORY_TYPE_SRAM;
    s_sram.Init.MemoryDataWidth = FMC_NORSRAM_MEM_BUS_WIDTH_16;
    s_sram.Init.BurstAccessMode = FMC_BURST_ACCESS_MODE_DISABLE;
    s_sram.Init.WaitSignalPolarity = FMC_WAIT_SIGNAL_POLARITY_LOW;
    s_sram.Init.WaitSignalActive = FMC_WAIT_TIMING_BEFORE_WS;
    s_sram.Init.WriteOperation = FMC_WRITE_OPERATION_ENABLE;
    s_sram.Init.WaitSignal = FMC_WAIT_SIGNAL_DISABLE;
    s_sram.Init.ExtendedMode = FMC_EXTENDED_MODE_ENABLE;
    s_sram.Init.AsynchronousWait = FMC_ASYNCHRONOUS_WAIT_DISABLE;
    s_sram.Init.WriteBurst = FMC_WRITE_BURST_DISABLE;
    s_sram.Init.ContinuousClock = FMC_CONTINUOUS_CLOCK_SYNC_ONLY;
    s_sram.Init.WriteFifo = FMC_WRITE_FIFO_DISABLE;
    s_sram.Init.PageSize = FMC_PAGE_SIZE_NONE;

    return (HAL_SRAM_Init(&s_sram, &timing, &timing) == HAL_OK) ? 0 : -1;
}

static uint16_t xo2_crc16(const uint16_t *words, size_t count)
{
    uint16_t crc = 0xFFFFU;
    size_t i;
    int bit;

    for (i = 0U; i < count; ++i) {
        crc ^= words[i];
        for (bit = 0; bit < 16; ++bit) {
            crc = (uint16_t)(((crc & 0x8000U) != 0U)
                                 ? ((uint16_t)(crc << 1) ^ 0x1021U)
                                 : (uint16_t)(crc << 1));
        }
    }
    return crc;
}

static uint32_t xo2_crc32(const uint16_t *words, size_t count)
{
    uint32_t crc = 0xFFFFFFFFUL;
    size_t i;
    int bit;

    for (i = 0U; i < count; ++i) {
        for (bit = 15; bit >= 0; --bit) {
            uint32_t feedback = ((crc >> 31) ^
                                 ((uint32_t)words[i] >> (uint32_t)bit)) & 1UL;
            crc = (feedback != 0UL) ? ((crc << 1) ^ 0x04C11DB7UL)
                                    : (crc << 1);
        }
    }
    return crc;
}

static void xo2_build_command(uint16_t *packet, uint32_t sequence,
                              uint32_t transaction, uint16_t opcode,
                              uint16_t arg0, uint16_t arg1)
{
    uint32_t crc32;

    packet[0] = XO2_SOF0;
    packet[1] = XO2_SOF1;
    packet[2] = XO2_VERSION_HEADER;
    packet[3] = XO2_COMMAND_WORDS;
    packet[4] = (uint16_t)(XO2_TYPE_COMMAND << 8);
    packet[5] = 0x0001U;
    packet[6] = XO2_CHANNEL_COMMAND;
    packet[7] = 4U;
    packet[8] = (uint16_t)(sequence >> 16);
    packet[9] = (uint16_t)sequence;
    packet[10] = (uint16_t)(transaction >> 16);
    packet[11] = (uint16_t)transaction;
    packet[12] = xo2_crc16(&packet[2], 10U);
    packet[13] = opcode;
    packet[14] = XO2_SCHEMA_V1_0;
    packet[15] = arg0;
    packet[16] = arg1;
    crc32 = xo2_crc32(&packet[2], 15U);
    packet[17] = (uint16_t)(crc32 >> 16);
    packet[18] = (uint16_t)crc32;
}

static int xo2_validate_packet(const uint16_t *packet, size_t words)
{
    uint32_t expected;
    uint32_t received;

    if (packet == NULL || words < XO2_MIN_PACKET_WORDS ||
        packet[3] != words || words != (size_t)(XO2_MIN_PACKET_WORDS + packet[7])) {
        return -1;
    }
    if (packet[0] != XO2_SOF0 || packet[1] != XO2_SOF1) {
        return -1;
    }
    if (packet[2] != XO2_VERSION_HEADER) {
        return -1;
    }
    if (xo2_crc16(&packet[2], 10U) != packet[12]) {
        return -1;
    }
    expected = xo2_crc32(&packet[2], words - 4U);
    received = ((uint32_t)packet[words - 2U] << 16) | packet[words - 1U];
    return (expected == received) ? 0 : -1;
}

static int xo2_capture_packet(uint16_t *packet, size_t *packet_words)
{
    uint32_t empty_reads = 0U;
    uint16_t word;
    size_t total;
    size_t i;

    *packet_words = 0U;
    while (empty_reads < XO2_MAX_EMPTY_READS) {
        word = xo2_read_word();
        if (word != XO2_SOF0) {
            empty_reads++;
            continue;
        }
        packet[0] = word;
        word = xo2_read_word();
        if (word == XO2_SOF0) {
            packet[0] = word;
            word = xo2_read_word();
        }
        if (word != XO2_SOF1) {
            empty_reads++;
            continue;
        }
        packet[1] = word;
        packet[2] = xo2_read_word();
        packet[3] = xo2_read_word();
        total = packet[3];
        if (total < XO2_MIN_PACKET_WORDS || total > XO2_MAX_PACKET_WORDS) {
            return -1;
        }
        for (i = 4U; i < total; ++i) {
            packet[i] = xo2_read_word();
        }
        *packet_words = total;
        return xo2_validate_packet(packet, total);
    }
    return -1;
}

static int xo2_parse_status(const uint16_t *packet, size_t words,
                            uint32_t transaction, XO2_Status *status)
{
    uint16_t validity;
    uint32_t packet_transaction;

    if (packet == NULL || status == NULL) {
        return -1;
    }
    if (xo2_validate_packet(packet, words) != 0) {
        return -1;
    }
    if (words != XO2_STATUS_WORDS ||
        (uint8_t)(packet[4] >> 8) != XO2_TYPE_RESPONSE ||
        packet[5] != 0x0100U || packet[6] != XO2_CHANNEL_COMMAND ||
        packet[7] != 14U) {
        return -1;
    }
    packet_transaction = ((uint32_t)packet[10] << 16) | packet[11];
    if (packet_transaction != transaction ||
        packet[13] != XO2_OP_GET_STATUS || packet[14] != XO2_STATUS_OK ||
        packet[16] != 10U || packet[17] != XO2_SCHEMA_V1_0) {
        return -1;
    }
    validity = packet[18];
    if ((validity & XO2_VALID_MINIMUM) != XO2_VALID_MINIMUM ||
        (validity & (uint16_t)~XO2_VALID_KNOWN_MASK) != 0U) {
        return -1;
    }

    status->keys = packet[20];
    status->key_events = (uint16_t)(packet[21] & 0x0FFFU);
    status->mode = (uint8_t)(packet[21] >> 12U);
    status->pi = packet[19];
    status->po = ((uint32_t)packet[22] << 16) | packet[23];
    status->pio = packet[24];
    status->timestamp_ms = ((uint32_t)packet[25] << 16) | packet[26];
    status->valid = 1U;
    return 0;
}

static int xo2_parse_generic(const uint16_t *packet, size_t words,
                             uint32_t transaction, uint16_t opcode)
{
    uint32_t packet_transaction;

    if (packet == NULL || xo2_validate_packet(packet, words) != 0) {
        return -1;
    }
    if (words != XO2_GENERIC_WORDS ||
        (uint8_t)(packet[4] >> 8) != XO2_TYPE_RESPONSE ||
        packet[5] != 0x0100U || packet[6] != XO2_CHANNEL_COMMAND ||
        packet[7] != 10U) {
        return -1;
    }
    packet_transaction = ((uint32_t)packet[10] << 16) | packet[11];
    if (packet_transaction != transaction || packet[13] != opcode ||
        packet[14] != XO2_STATUS_OK) {
        return -1;
    }
    return 0;
}

static int xo2_send_command(uint16_t opcode, uint16_t arg0, uint16_t arg1)
{
    uint16_t tx[XO2_COMMAND_WORDS];
    uint16_t rx[XO2_MAX_PACKET_WORDS];
    size_t rx_words;
    uint32_t transaction = s_transaction++;
    uint32_t sequence = s_sequence++;
    uint32_t packet_index;
    uint32_t i;
    int rc = -1;

    xo2_build_command(tx, sequence, transaction, opcode, arg0, arg1);

    xo2_bridge_enable();
    for (i = 0U; i < XO2_COMMAND_WORDS; ++i) {
        xo2_write_word(tx[i]);
    }
    __DSB();

    for (packet_index = 0U; packet_index < XO2_MAX_PACKETS; ++packet_index) {
        rx_words = 0U;
        if (xo2_capture_packet(rx, &rx_words) != 0) {
            continue;
        }
        if (xo2_parse_generic(rx, rx_words, transaction, opcode) == 0) {
            rc = 0;
            break;
        }
    }
    xo2_bridge_disable();
    return rc;
}

int XO2_Init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    xo2_mpu_config();
    if (xo2_fmc_init() != 0) {
        return -1;
    }
    xo2_bridge_disable();

    /* The XO2 handoff project switches to ModeA (12) after FMC init, with
     * retries.  Do the same here; an already-ModeA bitstream simply accepts
     * the command again. */
    {
        uint8_t attempt;
        for (attempt = 0U; attempt < 5U; attempt++) {
            if (XO2_SetMode(12U) == 0) {
                break;
            }
            HAL_Delay(50U);
        }
    }
    return 0;
}

uint16_t XO2_ProbeBus(void)
{
    uint16_t word;

    xo2_bridge_enable();
    word = xo2_read_word();
    xo2_bridge_disable();
    return word;
}

int XO2_SetMode(uint8_t mode)
{
    return xo2_send_command(0x0004U, (uint16_t)mode, 0U);
}

int XO2_ReadStatus(XO2_Status *status)
{
    uint16_t tx[XO2_COMMAND_WORDS];
    uint16_t rx[XO2_MAX_PACKET_WORDS];
    size_t rx_words;
    uint32_t transaction;
    uint32_t sequence;
    uint32_t packet_index;
    uint32_t i;
    int rc = -1;

    if (status == NULL) {
        return -1;
    }
    memset(status, 0, sizeof(*status));
    transaction = s_transaction++;
    sequence = s_sequence++;
    xo2_build_command(tx, sequence, transaction, XO2_OP_GET_STATUS, 0U, 0U);

    xo2_bridge_enable();
    for (i = 0U; i < XO2_COMMAND_WORDS; ++i) {
        xo2_write_word(tx[i]);
    }
    __DSB();

    for (packet_index = 0U; packet_index < XO2_MAX_PACKETS; ++packet_index) {
        rx_words = 0U;
        if (xo2_capture_packet(rx, &rx_words) != 0) {
            continue;
        }
        if (xo2_parse_status(rx, rx_words, transaction, status) == 0) {
            rc = 0;
            break;
        }
    }
    xo2_bridge_disable();
    return rc;
}

int XO2_SetDisplayHex(uint32_t value)
{
    return xo2_send_command(XO2_OP_SET_DISPLAY,
                            (uint16_t)(value >> 16U),
                            (uint16_t)(value & 0xFFFFU));
}

int XO2_SetLedMask(uint16_t mask)
{
    return xo2_send_command(XO2_OP_SET_LED, (uint16_t)(mask & 0x0FFFU), 0U);
}

int XO2_SetSegRaw(uint8_t digit_index, uint8_t seg_pattern, uint8_t raw_enable)
{
    uint16_t options = (uint16_t)((digit_index & 0x07U) |
                                  ((raw_enable != 0U) ? 0x0100U : 0U));
    return xo2_send_command(XO2_OP_SET_SEG_RAW, options, seg_pattern);
}
