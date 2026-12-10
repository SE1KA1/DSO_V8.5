/**
 * @file main.c
 * @brief Lab13: large-block SDRAM transfers -- CPU copy vs DMA copy, plus
 *        the cache clean/invalidate rules that come with DMA.
 *
 * Part A  SDRAM init.  SDCLK is 100 MHz by default; if the walking-pattern
 *          probe fails (the extension board loads the FMC bus), fall back
 *          to 67 MHz automatically -- same finding as Lab12.
 * Part B  CPU copies 1 MB inside the SDRAM, measured with DWT cycles.
 * Part C  DMA1 memory-to-memory copies the same 1 MB block.
 * Part D  D-Cache demo on an 8 KB block (fits in the 32 KB D-cache):
 *            - CPU fills SRC, DMA copies SRC->DST with no maintenance:
 *              the DMA reads the SDRAM, not the dirty cache lines, so DST
 *              is stale -> error;
 *            - clean SRC before the DMA reads it, invalidate DST before
 *              the CPU reads it -> correct.
 *
 * The SDRAM window is non-cacheable for parts A-C, so those numbers are
 * real memory bandwidth; part D switches the MPU region to write-back for
 * the duration of the demo and restores it afterwards.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include <string.h>

#define SDRAM_MODEREG_BURST_LENGTH_1          ((uint16_t)0x0000U)
#define SDRAM_MODEREG_BURST_TYPE_SEQUENTIAL   ((uint16_t)0x0000U)
#define SDRAM_MODEREG_CAS_LATENCY_3           ((uint16_t)0x0030U)
#define SDRAM_MODEREG_OPERATING_MODE_STANDARD ((uint16_t)0x0000U)
#define SDRAM_MODEREG_WRITEBURST_MODE_SINGLE  ((uint16_t)0x0200U)

#define SDRAM_BASE_ADDR    ((uint32_t)0xC0000000UL)
#define SDRAM_CMD_TIMEOUT  (0xFFFFUL)

#define LAB13_SRC_ADDR     (SDRAM_BASE_ADDR + 0x00100000UL)   /* 1 MB in  */
#define LAB13_DST_ADDR     (SDRAM_BASE_ADDR + 0x00500000UL)   /* 5 MB in  */
#define LAB13_XFER_BYTES   (1024UL * 1024UL)
#define LAB13_CACHE_BYTES  (8UL * 1024UL)

#define LAB13_CACHE_DEMO   1

SDRAM_HandleTypeDef hsdram;
DMA_HandleTypeDef hdma_mem;

static FMC_SDRAM_TimingTypeDef s_timing;

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

/* ---- SDRAM ---------------------------------------------------------- */
static void sdram_mpu_config(int cacheable)
{
    MPU_Region_InitTypeDef mpu = {0};

    HAL_MPU_Disable();
    mpu.Enable = MPU_REGION_ENABLE;
    mpu.Number = MPU_REGION_NUMBER3;
    mpu.BaseAddress = SDRAM_BASE_ADDR;
    mpu.Size = MPU_REGION_SIZE_32MB;
    mpu.SubRegionDisable = 0x0U;
    mpu.AccessPermission = MPU_REGION_FULL_ACCESS;
    mpu.DisableExec = MPU_INSTRUCTION_ACCESS_ENABLE;
    mpu.IsShareable = MPU_ACCESS_NOT_SHAREABLE;
    if (cacheable != 0) {
        mpu.TypeExtField = MPU_TEX_LEVEL1;          /* write-back */
        mpu.IsCacheable = MPU_ACCESS_CACHEABLE;
        mpu.IsBufferable = MPU_ACCESS_BUFFERABLE;
    } else {
        mpu.TypeExtField = MPU_TEX_LEVEL0;
        mpu.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
        mpu.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;
    }
    HAL_MPU_ConfigRegion(&mpu);
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
    __DSB();
    __ISB();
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

    cmd.CommandMode = FMC_SDRAM_CMD_CLK_ENABLE;
    cmd.CommandTarget = FMC_SDRAM_CMD_TARGET_BANK1;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);
    HAL_Delay(1u);

    cmd.CommandMode = FMC_SDRAM_CMD_PALL;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    cmd.CommandMode = FMC_SDRAM_CMD_AUTOREFRESH_MODE;
    cmd.AutoRefreshNumber = 8;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    cmd.CommandMode = FMC_SDRAM_CMD_LOAD_MODE;
    cmd.ModeRegisterDefinition =
        (SDRAM_MODEREG_BURST_LENGTH_1 |
         SDRAM_MODEREG_BURST_TYPE_SEQUENTIAL |
         SDRAM_MODEREG_CAS_LATENCY_3 |
         SDRAM_MODEREG_OPERATING_MODE_STANDARD |
         SDRAM_MODEREG_WRITEBURST_MODE_SINGLE);
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    (void)HAL_SDRAM_ProgramRefreshRate(&hsdram, 761u);
}

static int sdram_apply(uint32_t clk_period)
{
    hsdram.Init.SDClockPeriod = clk_period;

    /* Base timing: 10 ns per cycle at 100 MHz, 15 ns at 67 MHz. */
    s_timing.LoadToActiveDelay = 2u;
    s_timing.ExitSelfRefreshDelay = 8u;
    s_timing.SelfRefreshTime = 6u;
    s_timing.RowCycleDelay = 6u;
    s_timing.WriteRecoveryTime = 2u;
    s_timing.RPDelay = 2u;
    s_timing.RCDDelay = 2u;

    if (HAL_SDRAM_Init(&hsdram, &s_timing) != HAL_OK) {
        return -1;
    }
    sdram_init_sequence();
    return 0;
}

static int sdram_init(void)
{
    sdram_mpu_config(0);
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
    hsdram.Init.SDClockPeriod = FMC_SDRAM_CLOCK_PERIOD_2;
    hsdram.Init.ReadBurst = FMC_SDRAM_RBURST_ENABLE;
    hsdram.Init.ReadPipeDelay = FMC_SDRAM_RPIPE_DELAY_1;

    return sdram_apply(FMC_SDRAM_CLOCK_PERIOD_2);
}

/* Walking pattern: every word differs, so a bus without margin fails. */
static uint32_t walk_probe(void)
{
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t err = 0u;
    uint32_t i;

    for (i = 0u; i < 256u; i++) {
        p[i] = (i * 0x01010101UL) ^ 0xA5A5A5A5UL;
    }
    for (i = 0u; i < 256u; i++) {
        if (p[i] != ((i * 0x01010101UL) ^ 0xA5A5A5A5UL)) {
            err++;
        }
    }
    return err;
}

/* ---- helpers --------------------------------------------------------- */
static void dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static uint32_t us_from_cycles(uint32_t cycles)
{
    return (uint32_t)((uint64_t)cycles * 1000000u / SystemCoreClock);
}

static uint32_t mbps(uint32_t bytes, uint32_t cycles)
{
    if (cycles == 0u) {
        return 0u;
    }
    return (uint32_t)(((uint64_t)bytes * SystemCoreClock) /
                      ((uint64_t)cycles * 1024u * 1024u));
}

static void fill_words(volatile uint32_t *p, uint32_t words, uint32_t seed)
{
    uint32_t i;

    for (i = 0u; i < words; i++) {
        p[i] = seed ^ i;
    }
}

static uint32_t verify_words(volatile const uint32_t *p, uint32_t words, uint32_t seed)
{
    uint32_t err = 0u;
    uint32_t i;

    for (i = 0u; i < words; i++) {
        if (p[i] != (seed ^ i)) {
            err++;
        }
    }
    return err;
}

static void cpu_copy(volatile uint32_t *dst, volatile const uint32_t *src, uint32_t words)
{
    uint32_t i;

    for (i = 0u; i < words; i++) {
        dst[i] = src[i];
    }
}

static int dma_mem_init(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();

    hdma_mem.Instance = DMA1_Stream0;
    hdma_mem.Init.Request = DMA_REQUEST_MEM2MEM;
    hdma_mem.Init.Direction = DMA_MEMORY_TO_MEMORY;
    hdma_mem.Init.PeriphInc = DMA_PINC_ENABLE;
    hdma_mem.Init.MemInc = DMA_MINC_ENABLE;
    hdma_mem.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
    hdma_mem.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
    hdma_mem.Init.Mode = DMA_NORMAL;
    hdma_mem.Init.Priority = DMA_PRIORITY_VERY_HIGH;
    hdma_mem.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    hdma_mem.Init.MemBurst = DMA_MBURST_SINGLE;
    hdma_mem.Init.PeriphBurst = DMA_PBURST_SINGLE;

    return (HAL_DMA_Init(&hdma_mem) == HAL_OK) ? 0 : -1;
}

/* DMA_SxNDTR is 16 bits: one transfer is limited to 65535 items, so a
 * 1 MB block (262144 words) has to be split. */
static int dma_copy(volatile uint32_t *dst, volatile const uint32_t *src, uint32_t words)
{
    while (words > 0u) {
        uint32_t chunk = (words > 65535u) ? 65535u : words;

        if (HAL_DMA_Start(&hdma_mem, (uint32_t)src, (uint32_t)dst, chunk) != HAL_OK) {
            return -1;
        }
        if (HAL_DMA_PollForTransfer(&hdma_mem, HAL_DMA_FULL_TRANSFER, 1000u) != HAL_OK) {
            return -1;
        }
        src += chunk;
        dst += chunk;
        words -= chunk;
    }
    return 0;
}

/* ---- Part D: cache maintenance demonstration ------------------------ */
static void cache_demo(void)
{
    volatile uint32_t *src = (volatile uint32_t *)LAB13_SRC_ADDR;
    volatile uint32_t *dst = (volatile uint32_t *)LAB13_DST_ADDR;
    const uint32_t words = LAB13_CACHE_BYTES / 4u;
    const uint32_t seed = 0xC0FFEE00UL;
    uint32_t err;

    BSP_UART_SendString("[Lab13] part D: D-Cache ON, SDRAM region write-back\r\n");
    sdram_mpu_config(1);
    SCB_EnableDCache();

    /* 8 KB fits in the 32 KB D-cache, so the CPU writes stay dirty there. */
    fill_words(src, words, seed);

    /* DMA reads the SDRAM itself, not the dirty cache lines. */
    (void)dma_copy(dst, src, words);
    err = verify_words(dst, words, seed);
    BSP_UART_Printf("[Lab13]  no maintenance  dst_err=%lu/%lu  %s\r\n",
                    (unsigned long)err, (unsigned long)words,
                    (err == 0u) ? "(unexpected PASS)" : "(expected: stale)");

    /* Correct order: clean SRC so the DMA sees it, invalidate DST so the
     * CPU does not read a stale line the DMA has already overwritten. */
    SCB_CleanDCache_by_Addr((uint32_t *)src, (int32_t)LAB13_CACHE_BYTES);
    (void)dma_copy(dst, src, words);
    SCB_InvalidateDCache_by_Addr((uint32_t *)dst, (int32_t)LAB13_CACHE_BYTES);
    err = verify_words(dst, words, seed);
    BSP_UART_Printf("[Lab13]  clean+invalidate dst_err=%lu/%lu  %s\r\n",
                    (unsigned long)err, (unsigned long)words,
                    (err == 0u) ? "PASS" : "FAIL");

    /* Leave the system as the rest of the lab expects it. */
    SCB_DisableDCache();
    sdram_mpu_config(0);
}

int main(void)
{
    volatile uint32_t *src = (volatile uint32_t *)LAB13_SRC_ADDR;
    volatile uint32_t *dst = (volatile uint32_t *)LAB13_DST_ADDR;
    const uint32_t words = LAB13_XFER_BYTES / 4u;
    uint32_t t0, cycles;
    uint32_t err;
    uint32_t sdclk_mhz;
    uint32_t cpu_mbps, dma_mbps;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);
    dwt_init();

    BSP_UART_SendString("\r\n[Lab13] SDRAM block transfer: CPU vs DMA (1 MB)\r\n");

    EXP_FpgaBusIsolate();
    BSP_UART_SendString("[Lab13] extension FPGA isolated (PC6 low, PH8 high)\r\n");

    if (sdram_init() != 0) {
        fail_loop("[Lab13] SDRAM init FAILED\r\n");
    }

    /* Same auto-fallback as Lab12: the extension board loads the FMC bus,
     * so 100 MHz only works with the board unplugged. */
    sdclk_mhz = 100u;
    err = walk_probe();
    if (err != 0u) {
        BSP_UART_Printf("[Lab13] %lu/256 errors at 100 MHz, retry at 67 MHz\r\n",
                        (unsigned long)err);
        if (sdram_apply(FMC_SDRAM_CLOCK_PERIOD_3) != 0) {
            fail_loop("[Lab13] SDRAM re-init FAILED\r\n");
        }
        sdclk_mhz = 67u;
        err = walk_probe();
    }
    BSP_UART_Printf("[Lab13] SDRAM ready, SDCLK=%lu MHz, walk_err=%lu/256\r\n",
                    (unsigned long)sdclk_mhz, (unsigned long)err);
    if (err != 0u) {
        fail_loop("[Lab13] SDRAM data still unstable\r\n");
    }

    if (dma_mem_init() != 0) {
        fail_loop("[Lab13] DMA init FAILED\r\n");
    }

    /* ---- Part B: CPU copy ---- */
    BSP_UART_SendString("[Lab13] part B: CPU copy 1 MB (SDRAM -> SDRAM)\r\n");
    fill_words(src, words, 0x11110000UL);
    t0 = DWT->CYCCNT;
    cpu_copy(dst, src, words);
    cycles = DWT->CYCCNT - t0;
    err = verify_words(dst, words, 0x11110000UL);
    cpu_mbps = mbps(LAB13_XFER_BYTES, cycles);
    BSP_UART_Printf("[Lab13]  CPU: %lu us, %lu MB/s, err=%lu\r\n",
                    (unsigned long)us_from_cycles(cycles),
                    (unsigned long)cpu_mbps, (unsigned long)err);

    /* ---- Part C: DMA copy ---- */
    BSP_UART_SendString("[Lab13] part C: DMA copy 1 MB (DMA1 memory-to-memory)\r\n");
    fill_words(src, words, 0x22220000UL);
    t0 = DWT->CYCCNT;
    if (dma_copy(dst, src, words) != 0) {
        fail_loop("[Lab13] DMA copy FAILED\r\n");
    }
    cycles = DWT->CYCCNT - t0;
    err = verify_words(dst, words, 0x22220000UL);
    dma_mbps = mbps(LAB13_XFER_BYTES, cycles);
    BSP_UART_Printf("[Lab13]  DMA: %lu us, %lu MB/s, err=%lu\r\n",
                    (unsigned long)us_from_cycles(cycles),
                    (unsigned long)dma_mbps, (unsigned long)err);

    BSP_UART_Printf("[Lab13] summary: CPU=%lu MB/s DMA=%lu MB/s (SDCLK=%lu MHz)\r\n",
                    (unsigned long)cpu_mbps, (unsigned long)dma_mbps,
                    (unsigned long)sdclk_mhz);

#if LAB13_CACHE_DEMO
    cache_demo();
#else
    BSP_UART_SendString("[Lab13] part D skipped (LAB13_CACHE_DEMO=0)\r\n");
#endif

    BSP_UART_SendString("[Lab13] done\r\n");
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
