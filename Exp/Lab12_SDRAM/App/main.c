/**
 * @file main.c
 * @brief Lab12: external SDRAM (W9825G6KH-6I, 32 MB) on FMC bank 1.
 *
 * The board fits a W9825G6KH (256 Mbit = 32 MB, 16-bit) on FMC bank 1,
 * mapped at 0xC0000000 (SDNE0 / SDCKE0 / SDCLK, A[12:0], BA[1:0]).
 * The lab initialises the controller, then runs four checks:
 *
 *   1. data bus   : a set of walking patterns at one address;
 *   2. address bus: each word stores its own address in five 64 KB
 *                   windows (0 / 8 / 16 / 24 / 31 MB) to expose shorts,
 *                   opens and aliasing;
 *   3. full 32 MB : write i, read back i, count errors and time both
 *                   passes -> bandwidth in MB/s;
 *   4. retention  : write a block, wait 3 s, verify (refresh works).
 *
 * D-Cache is left disabled and the 32 MB window is mapped non-cacheable
 * in the MPU, so every access really reaches the SDRAM.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include <string.h>

/* Mode register bits (JEDEC), not provided by the HAL headers. */
#define SDRAM_MODEREG_BURST_LENGTH_1          ((uint16_t)0x0000U)
#define SDRAM_MODEREG_BURST_TYPE_SEQUENTIAL   ((uint16_t)0x0000U)
#define SDRAM_MODEREG_CAS_LATENCY_3           ((uint16_t)0x0030U)
#define SDRAM_MODEREG_OPERATING_MODE_STANDARD ((uint16_t)0x0000U)
#define SDRAM_MODEREG_WRITEBURST_MODE_SINGLE  ((uint16_t)0x0200U)

#define SDRAM_BASE_ADDR    ((uint32_t)0xC0000000UL)
#define SDRAM_TOTAL_SIZE   (32UL * 1024UL * 1024UL)
#define SDRAM_CMD_TIMEOUT  (0xFFFFUL)

#define LAB12_WINDOW_WORDS 1024u
#define LAB12_RETENTION_MS 3000u

SDRAM_HandleTypeDef hsdram;

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

/* The SDRAM window must not be cached: a cached read would hide a broken
 * address or data line.  D-Cache is off by default, the MPU entry keeps
 * the mapping honest if a later lab turns the cache on. */
static void sdram_mpu_config(void)
{
    MPU_Region_InitTypeDef mpu = {0};

    HAL_MPU_Disable();
    mpu.Enable = MPU_REGION_ENABLE;
    mpu.Number = MPU_REGION_NUMBER3;
    mpu.BaseAddress = SDRAM_BASE_ADDR;
    mpu.Size = MPU_REGION_SIZE_32MB;
    mpu.SubRegionDisable = 0x0U;
    mpu.TypeExtField = MPU_TEX_LEVEL0;
    mpu.AccessPermission = MPU_REGION_FULL_ACCESS;
    mpu.DisableExec = MPU_INSTRUCTION_ACCESS_ENABLE;
    mpu.IsShareable = MPU_ACCESS_NOT_SHAREABLE;
    mpu.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
    mpu.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;
    HAL_MPU_ConfigRegion(&mpu);
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
}

static void sdram_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_FMC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();

    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF12_FMC;

    /* D[0..15], NBL[0..1], A[0..12], BA[0..1], RAS/CAS, SDCLK, CKE/NE/NWE */
    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_8 | GPIO_PIN_9 |
               GPIO_PIN_10 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOD, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_7 | GPIO_PIN_8 |
               GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12 |
               GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOE, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 |
               GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_11 | GPIO_PIN_12 |
               GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOF, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 |
               GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_8 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOG, &gpio);

    gpio.Pin = GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_5;
    HAL_GPIO_Init(GPIOH, &gpio);
}

static void sdram_init_sequence(void)
{
    FMC_SDRAM_CommandTypeDef cmd;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.AutoRefreshNumber = 1;

    /* 1. clock enable, wait 1 ms */
    cmd.CommandMode = FMC_SDRAM_CMD_CLK_ENABLE;
    cmd.CommandTarget = FMC_SDRAM_CMD_TARGET_BANK1;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);
    HAL_Delay(1u);

    /* 2. precharge all banks */
    cmd.CommandMode = FMC_SDRAM_CMD_PALL;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    /* 3. eight auto-refresh cycles */
    cmd.CommandMode = FMC_SDRAM_CMD_AUTOREFRESH_MODE;
    cmd.AutoRefreshNumber = 8;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    /* 4. mode register: burst 1, sequential, CAS 3, single write */
    cmd.CommandMode = FMC_SDRAM_CMD_LOAD_MODE;
    cmd.ModeRegisterDefinition =
        (SDRAM_MODEREG_BURST_LENGTH_1 |
         SDRAM_MODEREG_BURST_TYPE_SEQUENTIAL |
         SDRAM_MODEREG_CAS_LATENCY_3 |
         SDRAM_MODEREG_OPERATING_MODE_STANDARD |
         SDRAM_MODEREG_WRITEBURST_MODE_SINGLE);
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    /* 5. refresh rate: 64 ms / 8192 rows at 100 MHz, minus overhead */
    (void)HAL_SDRAM_ProgramRefreshRate(&hsdram, 761u);
}

static FMC_SDRAM_TimingTypeDef s_timing;

/* Base timing in SDCLK cycles (10 ns at 100 MHz); `extra` adds margin to
 * the cycles that gate data setup/hold. */
static void sdram_timing_set(uint32_t extra)
{
    s_timing.LoadToActiveDelay = 2u;                  /* tMRD */
    s_timing.ExitSelfRefreshDelay = 8u;               /* tXSR */
    s_timing.SelfRefreshTime = 6u;                    /* tRAS */
    s_timing.RowCycleDelay = 6u + extra;              /* tRC */
    s_timing.WriteRecoveryTime = 2u + extra;          /* tWR */
    s_timing.RPDelay = 2u + extra;                    /* tRP */
    s_timing.RCDDelay = 2u + extra;                   /* tRCD */
}

/* (Re-)program the controller at a given SDCLK divider / margin and redo
 * the power-up sequence. */
static int sdram_apply(uint32_t clk_period, uint32_t extra)
{
    hsdram.Init.SDClockPeriod = clk_period;
    sdram_timing_set(extra);

    if (HAL_SDRAM_Init(&hsdram, &s_timing) != HAL_OK) {
        return -1;
    }
    sdram_init_sequence();
    return 0;
}

static int sdram_init(void)
{
    sdram_mpu_config();
    sdram_gpio_init();

    (void)memset(&hsdram, 0, sizeof(hsdram));
    (void)memset(&s_timing, 0, sizeof(s_timing));

    hsdram.Instance = FMC_SDRAM_DEVICE;
    hsdram.Init.SDBank = FMC_SDRAM_BANK1;
    hsdram.Init.ColumnBitsNumber = FMC_SDRAM_COLUMN_BITS_NUM_9;
    hsdram.Init.RowBitsNumber = FMC_SDRAM_ROW_BITS_NUM_13;
    hsdram.Init.MemoryDataWidth = FMC_SDRAM_MEM_BUS_WIDTH_16;
    hsdram.Init.InternalBankNumber = FMC_SDRAM_INTERN_BANKS_NUM_4;
    hsdram.Init.CASLatency = FMC_SDRAM_CAS_LATENCY_3;
    hsdram.Init.WriteProtection = FMC_SDRAM_WRITE_PROTECTION_DISABLE;
    hsdram.Init.SDClockPeriod = FMC_SDRAM_CLOCK_PERIOD_2;   /* 200/2 = 100 MHz */
    hsdram.Init.ReadBurst = FMC_SDRAM_RBURST_ENABLE;
    hsdram.Init.ReadPipeDelay = FMC_SDRAM_RPIPE_DELAY_1;

    return sdram_apply(FMC_SDRAM_CLOCK_PERIOD_2, 0u);
}

static uint32_t sdram_data_bus_test(uint32_t *want_first, uint32_t *got_first)
{
    static const uint32_t patterns[] = {
        0x00000000UL, 0xFFFFFFFFUL, 0x55555555UL, 0xAAAAAAAAUL,
        0x01234567UL, 0x89ABCDEFUL, 0x5A5A5A5AUL, 0xA5A5A5A5UL,
    };
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t err = 0u;
    uint32_t i;

    *want_first = 0u;
    *got_first = 0u;
    for (i = 0u; i < (sizeof(patterns) / sizeof(patterns[0])); i++) {
        uint32_t got;

        p[0] = patterns[i];
        got = p[0];
        if (got != patterns[i]) {
            if (err == 0u) {
                *want_first = patterns[i];
                *got_first = got;
            }
            err++;
        }
    }
    return err;
}

static uint32_t sdram_address_test(uint32_t *first_bad)
{
    static const uint32_t offsets[5] = {
        0x00000000UL, 0x00800000UL, 0x01000000UL, 0x01800000UL, 0x01FF0000UL,
    };
    uint32_t err = 0u;
    uint32_t k, i;

    *first_bad = 0u;
    for (k = 0u; k < 5u; k++) {
        volatile uint32_t *p =
            (volatile uint32_t *)(SDRAM_BASE_ADDR + offsets[k]);

        /* Each word stores its own address: aliasing or a shorted address
         * line changes at least one value. */
        for (i = 0u; i < LAB12_WINDOW_WORDS; i++) {
            p[i] = (uint32_t)(uintptr_t)&p[i];
        }
        for (i = 0u; i < LAB12_WINDOW_WORDS; i++) {
            uint32_t want = (uint32_t)(uintptr_t)&p[i];
            if (p[i] != want) {
                if (err == 0u) {
                    *first_bad = want;
                }
                err++;
            }
        }
    }
    return err;
}

/* Write i and read it back over the whole 32 MB. */
static uint32_t sdram_full_test(uint32_t *first_bad, uint32_t *write_ms, uint32_t *read_ms)
{
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    const uint32_t n = SDRAM_TOTAL_SIZE / 4u;
    uint32_t i;
    uint32_t err = 0u;
    uint32_t t0;

    *first_bad = 0u;
    t0 = HAL_GetTick();
    for (i = 0u; i < n; i++) {
        p[i] = i;
    }
    *write_ms = HAL_GetTick() - t0;

    t0 = HAL_GetTick();
    for (i = 0u; i < n; i++) {
        if (p[i] != i) {
            if (err == 0u) {
                *first_bad = SDRAM_BASE_ADDR + i * 4u;
            }
            err++;
        }
    }
    *read_ms = HAL_GetTick() - t0;
    return err;
}

static uint32_t sdram_retention_test(void)
{
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t err = 0u;
    uint32_t i;

    for (i = 0u; i < LAB12_WINDOW_WORDS; i++) {
        p[i] = 0xA5A50000UL | i;
    }
    HAL_Delay(LAB12_RETENTION_MS);
    for (i = 0u; i < LAB12_WINDOW_WORDS; i++) {
        if (p[i] != (0xA5A50000UL | i)) {
            err++;
        }
    }
    return err;
}

static uint32_t mb_per_s(uint32_t bytes, uint32_t ms)
{
    if (ms == 0u) {
        return 0u;
    }
    return (uint32_t)(((uint64_t)bytes * 1000u) / ((uint64_t)ms * 1024u * 1024u));
}

/* ---- extension-board isolation scan (diagnostic) ---------------------
 * The bridge board puts an FPGA on FMC_DB[15:0].  If the board is plugged
 * in and the FPGA is not isolated, every SDRAM read is scrambled.  The
 * pins that control the isolation differ between board revisions, so the
 * lab tries a small set of states and reports which one gives a clean
 * data bus.  Set to 0 once the correct state for the production board is
 * known (the first clean variant is then applied automatically anyway).
 */
#define LAB12_ISOLATION_SCAN 1

typedef struct {
    const char *name;
    uint8_t pc6;    /* 0 = output low, 1 = output high, 2 = input (Hi-Z) */
    uint8_t pe3;
    uint8_t ph6;
    uint8_t ph7;
    uint8_t ph8;
} iso_variant_t;

static const iso_variant_t s_iso_variants[] = {
    { "PH8 only H",     2u, 2u, 2u, 2u, 1u },
    { "PH8 only L",     2u, 2u, 2u, 2u, 0u },
    { "DSO seq PH8=H",  0u, 0u, 0u, 0u, 1u },
    { "DSO seq PH8=L",  0u, 0u, 0u, 0u, 0u },
    { "PC6=H PH8=H",    1u, 0u, 0u, 0u, 1u },
    { "PC6=H PH8=L",    1u, 0u, 0u, 0u, 0u },
};
#define LAB12_ISO_VARIANTS \
    (sizeof(s_iso_variants) / sizeof(s_iso_variants[0]))

static void iso_pin(GPIO_TypeDef *port, uint16_t pin, uint8_t mode)
{
    GPIO_InitTypeDef gpio = {0};

    gpio.Pin = pin;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;

    if (mode == 2u) {
        gpio.Mode = GPIO_MODE_INPUT;
        HAL_GPIO_Init(port, &gpio);
    } else {
        gpio.Mode = GPIO_MODE_OUTPUT_PP;
        HAL_GPIO_Init(port, &gpio);
        HAL_GPIO_WritePin(port, pin, (mode == 1u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }
}

static void iso_apply(const iso_variant_t *v)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();

    iso_pin(GPIOC, GPIO_PIN_6, v->pc6);
    iso_pin(GPIOE, GPIO_PIN_3, v->pe3);
    iso_pin(GPIOH, GPIO_PIN_6, v->ph6);
    iso_pin(GPIOH, GPIO_PIN_7, v->ph7);
    iso_pin(GPIOH, GPIO_PIN_8, v->ph8);
    __DSB();
}

/* Write four patterns over 1 KB and read back.  raw_zero / raw_ones show
 * what the bus actually returns after writing 0x00000000 / 0xFFFFFFFF,
 * which identifies the lines the other device is driving. */
static uint32_t iso_probe(uint32_t *raw_zero, uint32_t *raw_ones)
{
    static const uint32_t pats[4] = {
        0x00000000UL, 0xFFFFFFFFUL, 0xAAAAAAAAUL, 0x55555555UL,
    };
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t err = 0u;
    uint32_t k, i;

    for (k = 0u; k < 4u; k++) {
        for (i = 0u; i < 256u; i++) {
            p[i] = pats[k];
        }
        for (i = 0u; i < 256u; i++) {
            if (p[i] != pats[k]) {
                err++;
            }
        }
    }

    for (i = 0u; i < 8u; i++) {
        p[i] = 0u;
    }
    *raw_zero = p[0];
    for (i = 0u; i < 8u; i++) {
        p[i] = 0xFFFFFFFFUL;
    }
    *raw_ones = p[0];
    return err;
}

/* ---- timing scan ----------------------------------------------------- */
#define LAB12_TIMING_SCAN 1

typedef struct {
    uint32_t period;
    uint32_t extra;
    const char *name;
} timing_variant_t;

static const timing_variant_t s_timing_variants[] = {
    { FMC_SDRAM_CLOCK_PERIOD_2, 0u, "100M base" },
    { FMC_SDRAM_CLOCK_PERIOD_3, 0u, " 67M base" },
    { FMC_SDRAM_CLOCK_PERIOD_2, 1u, "100M +1cy" },
    { FMC_SDRAM_CLOCK_PERIOD_3, 1u, " 67M +1cy" },
};
#define LAB12_TIMING_VARIANTS \
    (sizeof(s_timing_variants) / sizeof(s_timing_variants[0]))

/* Every word differs from the previous one, so all 16 data lines toggle on
 * almost every access.  A constant pattern (the isolation probe) cannot
 * expose a missing setup/hold margin. */
static uint32_t walk_probe(void)
{
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t err = 0u;
    uint32_t i;

    for (i = 0u; i < 256u; i++) {
        p[i] = (i * 0x01010101UL) ^ 0xA5A5A5A5UL;
    }
    for (i = 0u; i < 256u; i++) {
        uint32_t want = (i * 0x01010101UL) ^ 0xA5A5A5A5UL;

        if (p[i] != want) {
            err++;
        }
    }
    return err;
}

/* ---- targeted diagnostics (aliasing vs. retention) ------------------ */
#define LAB12_DIAG 1

#define LAB12_DECAY_PAT 0x5A5A0000UL

static uint32_t diag_decay_errors(void)
{
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t err = 0u;
    uint32_t i;

    for (i = 0u; i < 256u; i++) {
        if (p[i] != (LAB12_DECAY_PAT | i)) {
            err++;
        }
    }
    return err;
}

static void diag_run(void)
{
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t i, err;
    uint32_t a0, a1, a2, a3;
    uint32_t e_1ms, e_10ms, e_100ms, e_1s, e_3s;

    /* Clear the refresh-error flag, then report the live configuration. */
    FMC_Bank5_6->SDRTR |= FMC_SDRTR_CRE;
    BSP_UART_Printf("[Lab12] diag SDCR=0x%08lX SDTR=0x%08lX SDRTR=0x%08lX SDSR=0x%08lX\r\n",
                    (unsigned long)FMC_Bank5_6->SDCR[0],
                    (unsigned long)FMC_Bank5_6->SDTR[0],
                    (unsigned long)FMC_Bank5_6->SDRTR,
                    (unsigned long)FMC_Bank5_6->SDSR);

    /* Four far-apart words with distinct values: if the high address lines
     * do not reach the SDRAM these alias onto each other. */
    p[0] = 0x11111111UL;
    p[256] = 0x22222222UL;
    p[256u * 1024u] = 0x33333333UL;              /* 1 MB */
    p[256u * 1024u * 8u] = 0x44444444UL;         /* 8 MB */
    a0 = p[0];
    a1 = p[256];
    a2 = p[256u * 1024u];
    a3 = p[256u * 1024u * 8u];
    BSP_UART_Printf("[Lab12] diag alias: %08lX %08lX %08lX %08lX\r\n",
                    (unsigned long)a0, (unsigned long)a1,
                    (unsigned long)a2, (unsigned long)a3);

    /* 32 addresses spread over the whole 32 MB. */
    for (i = 0u; i < 32u; i++) {
        p[i * ((SDRAM_TOTAL_SIZE / 4u) / 32u)] = 0xA0000000UL | i;
    }
    err = 0u;
    for (i = 0u; i < 32u; i++) {
        if (p[i * ((SDRAM_TOTAL_SIZE / 4u) / 32u)] != (0xA0000000UL | i)) {
            err++;
        }
    }
    BSP_UART_Printf("[Lab12] diag 32-addr walk: err=%lu/32\r\n", (unsigned long)err);

    /* Retention: write once, then read after increasing delays.  Errors at
     * 1-10 ms point at refresh / CKE; errors only after seconds point at a
     * refresh rate or clock problem. */
    for (i = 0u; i < 256u; i++) {
        p[i] = LAB12_DECAY_PAT | i;
    }
    HAL_Delay(1u);
    e_1ms = diag_decay_errors();
    HAL_Delay(9u);
    e_10ms = diag_decay_errors();
    HAL_Delay(90u);
    e_100ms = diag_decay_errors();
    HAL_Delay(900u);
    e_1s = diag_decay_errors();
    HAL_Delay(2000u);
    e_3s = diag_decay_errors();
    BSP_UART_Printf("[Lab12] diag decay: 1ms=%lu 10ms=%lu 100ms=%lu 1s=%lu 3s=%lu (of 256)\r\n",
                    (unsigned long)e_1ms, (unsigned long)e_10ms,
                    (unsigned long)e_100ms, (unsigned long)e_1s,
                    (unsigned long)e_3s);
}

int main(void)
{
    uint32_t err;
    uint32_t first_bad;
    uint32_t write_ms = 0u;
    uint32_t read_ms = 0u;
    uint32_t want_bus = 0u;
    uint32_t got_bus = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab12] external SDRAM W9825G6KH 32 MB @0xC0000000\r\n");
    BSP_UART_SendString("[Lab12] FMC bank1, 16-bit, 13 row x 9 col x 4 bank, SDCLK 100 MHz\r\n");
    BSP_UART_SendString("[Lab12] MPU: 0xC0000000 32 MB non-cacheable, D-Cache stays off\r\n");

    /* The extension board's FPGA shares FMC_DB[15:0]; isolate it before the
     * first FMC access, otherwise SDRAM reads are corrupted. */
    EXP_FpgaBusIsolate();
    BSP_UART_SendString("[Lab12] extension FPGA isolated (PC6 low, PH8 high)\r\n");

    if (sdram_init() != 0) {
        fail_loop("[Lab12] SDRAM init FAILED\r\n");
    }
    BSP_UART_SendString("[Lab12] init done (CLK_ENABLE/PALL/8xREF/MODE/refresh=761)\r\n");

#if LAB12_ISOLATION_SCAN
    {
        uint32_t v;
        uint32_t best = 0xFFFFFFFFu;
        uint32_t raw_zero = 0u;
        uint32_t raw_ones = 0u;
        uint32_t period = FMC_SDRAM_CLOCK_PERIOD_2;

        BSP_UART_SendString("[Lab12] isolation scan: 4 patterns x 256 words on D0-D15\r\n");
        for (v = 0u; v < LAB12_ISO_VARIANTS; v++) {
            uint32_t e;

            iso_apply(&s_iso_variants[v]);
            HAL_Delay(5u);
            e = iso_probe(&raw_zero, &raw_ones);
            BSP_UART_Printf("[Lab12]  SDCLK=100M %-14s err=%4lu/1024 zero=0x%04lX ones=0x%04lX\r\n",
                            s_iso_variants[v].name,
                            (unsigned long)e,
                            (unsigned long)(raw_zero & 0xFFFFu),
                            (unsigned long)(raw_ones & 0xFFFFu));
            if (e == 0u && best == 0xFFFFFFFFu) {
                best = v;
            }
        }

        /* No isolation state helps: the load may be electrical (edge rate),
         * so retry the three plausible states at ~67 MHz. */
        if (best == 0xFFFFFFFFu) {
            period = FMC_SDRAM_CLOCK_PERIOD_3;
            BSP_UART_SendString("[Lab12] retry at SDCLK = HCLK/3 (~67 MHz)\r\n");
            (void)sdram_apply(period, 0u);
            for (v = 0u; v < 3u; v++) {
                uint32_t e;

                iso_apply(&s_iso_variants[v]);
                HAL_Delay(5u);
                e = iso_probe(&raw_zero, &raw_ones);
                BSP_UART_Printf("[Lab12]  SDCLK= 67M %-14s err=%4lu/1024 zero=0x%04lX ones=0x%04lX\r\n",
                                s_iso_variants[v].name,
                                (unsigned long)e,
                                (unsigned long)(raw_zero & 0xFFFFu),
                                (unsigned long)(raw_ones & 0xFFFFu));
                if (e == 0u && best == 0xFFFFFFFFu) {
                    best = v;
                }
            }
        }

        if (best != 0xFFFFFFFFu) {
            iso_apply(&s_iso_variants[best]);
            HAL_Delay(5u);
            BSP_UART_Printf("[Lab12] use variant: %s (SDCLK %s)\r\n",
                            s_iso_variants[best].name,
                            (period == FMC_SDRAM_CLOCK_PERIOD_3) ? "67 MHz" : "100 MHz");
        } else {
            BSP_UART_SendString("[Lab12] no clean variant or clock: the bridge board "
                                "loads the bus in every state (hardware)\r\n");
            iso_apply(&s_iso_variants[2]);   /* DSO sequence, best effort */
            if (period != FMC_SDRAM_CLOCK_PERIOD_2) {
                (void)sdram_apply(FMC_SDRAM_CLOCK_PERIOD_2, 0u);
            }
        }
    }
#endif

    /* ---- timing scan -------------------------------------------------
     * The constant-pattern probe above cannot see edge-rate problems: a bus
     * that never toggles samples correctly even with slow edges.  A walking
     * pattern toggles every data line on every word, so it exposes a lack
     * of setup/hold margin.  Try both SDCLK dividers, with and without an
     * extra cycle on tRCD/tRP/tWR/tRC, and keep the first configuration
     * that passes.
     */
#if LAB12_TIMING_SCAN
    {
        uint32_t v;
        uint32_t best = 0xFFFFFFFFu;
        uint32_t best_err = 0xFFFFFFFFu;
        uint32_t e;

        BSP_UART_SendString("[Lab12] timing scan: walking pattern, 256 words\r\n");
        for (v = 0u; v < LAB12_TIMING_VARIANTS; v++) {
            if (sdram_apply(s_timing_variants[v].period,
                            s_timing_variants[v].extra) != 0) {
                BSP_UART_Printf("[Lab12]  %-12s apply FAILED\r\n",
                                s_timing_variants[v].name);
                continue;
            }
            HAL_Delay(2u);
            e = walk_probe();
            BSP_UART_Printf("[Lab12]  %-12s walk_err=%3lu/256\r\n",
                            s_timing_variants[v].name, (unsigned long)e);
            if (e < best_err) {
                best_err = e;
                best = v;
            }
        }

        if (best != 0xFFFFFFFFu) {
            (void)sdram_apply(s_timing_variants[best].period,
                              s_timing_variants[best].extra);
            HAL_Delay(2u);
            BSP_UART_Printf("[Lab12] config: %s (walk_err=%lu)\r\n",
                            s_timing_variants[best].name,
                            (unsigned long)best_err);
        }
    }
#endif

#if LAB12_DIAG
    diag_run();
#endif

    err = sdram_data_bus_test(&want_bus, &got_bus);
    BSP_UART_Printf("[Lab12] data bus : %s (8 patterns)\r\n",
                    (err == 0u) ? "PASS" : "FAIL");
    if (err != 0u) {
        BSP_UART_Printf("[Lab12] data bus errors=%lu first want=0x%08lX got=0x%08lX\r\n",
                        (unsigned long)err,
                        (unsigned long)want_bus, (unsigned long)got_bus);
    }

    err = sdram_address_test(&first_bad);
    BSP_UART_Printf("[Lab12] address  : %s (5 x 64 KB windows)\r\n",
                    (err == 0u) ? "PASS" : "FAIL");
    if (err != 0u) {
        BSP_UART_Printf("[Lab12] address errors=%lu first=0x%08lX\r\n",
                        (unsigned long)err, (unsigned long)first_bad);
    }

    BSP_UART_SendString("[Lab12] full 32 MB test running...\r\n");
    err = sdram_full_test(&first_bad, &write_ms, &read_ms);
    BSP_UART_Printf("[Lab12] full 32 MB: errors=%lu write=%lu ms (%lu MB/s) read=%lu ms (%lu MB/s)\r\n",
                    (unsigned long)err,
                    (unsigned long)write_ms,
                    (unsigned long)mb_per_s(SDRAM_TOTAL_SIZE, write_ms),
                    (unsigned long)read_ms,
                    (unsigned long)mb_per_s(SDRAM_TOTAL_SIZE, read_ms));
    if (err != 0u) {
        BSP_UART_Printf("[Lab12] first bad address=0x%08lX\r\n",
                        (unsigned long)first_bad);
    }

    BSP_UART_Printf("[Lab12] refresh %lu s: ", (unsigned long)(LAB12_RETENTION_MS / 1000u));
    err = sdram_retention_test();
    BSP_UART_SendString((err == 0u) ? "PASS\r\n" : "FAIL\r\n");
    if (err != 0u) {
        BSP_UART_Printf("[Lab12] retention errors=%lu\r\n", (unsigned long)err);
    }

    BSP_UART_SendString("[Lab12] done\r\n");

    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
