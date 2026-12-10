/**
 * @file main.c
 * @brief Lab11: DAC on PA4 -- DC levels, table + timer/DMA waveforms, DDS.
 *
 * Part A  DC sweep (0/25/50/75/100 % of VREF) -- measure PA4 with a DMM.
 * Part B  1 kHz sine from a 64-point table, TIM6 TRGO + DAC DMA, no CPU.
 * Part C  1 kHz triangle, same path, to show the table is the only change.
 * Part D  DDS: phase accumulator in the TIM6 update interrupt (100 kHz
 *          sample rate), so the output frequency can be set to any value
 *          without changing the table or the timer period.
 *
 * Hardware notes
 * --------------
 *  - PA4 = DAC1_OUT1.  On the control board PA4 is also the AD9833 FSYNC
 *    net, so the on-board DDS module must NOT be plugged while this lab
 *    drives PA4 as an analog output (the two are mutually exclusive).
 *  - The DAC kernel clock is taken from APB1.  The trimmed CMSIS header in
 *    this repository does not define the D2CCIP1R.DAC12SEL field, so it is
 *    programmed by hand below; the reset value (pll2_p) is not available
 *    because Lab11 does not start PLL2.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#define LAB11_VREF_MV        3300u      /* nominal VDDA for the printed mV */
#define LAB11_SINE_POINTS    64u
#define LAB11_WAVE_FS_HZ     64000u     /* 64 points x 64 kHz = 1 kHz */
#define LAB11_DDS_FS_HZ      100000u    /* DDS interrupt rate */
#define LAB11_DDS_MAX_HZ     10000u

DAC_HandleTypeDef hdac;
DMA_HandleTypeDef hdma_dac1;
TIM_HandleTypeDef htim6;

static volatile uint32_t s_dds_phase;
static volatile uint32_t s_dds_phase_inc;
static volatile uint8_t  s_dds_running;

/* One period of sine, 2048 +/- 2000 (12-bit right aligned). */
static const uint16_t s_sine64[LAB11_SINE_POINTS] = {
    2048, 2244, 2438, 2629, 2813, 2991, 3159, 3317,
    3462, 3594, 3711, 3812, 3896, 3962, 4010, 4038,
    4048, 4038, 4010, 3962, 3896, 3812, 3711, 3594,
    3462, 3317, 3159, 2991, 2813, 2629, 2438, 2244,
    2048, 1852, 1658, 1467, 1283, 1105,  937,  779,
     634,  502,  385,  284,  200,  134,   86,   58,
      48,   58,   86,  134,  200,  284,  385,  502,
     634,  779,  937, 1105, 1283, 1467, 1658, 1852,
};

/* One period of triangle, same span as the sine. */
static const uint16_t s_tri64[LAB11_SINE_POINTS] = {
       0,  128,  256,  384,  512,  640,  768,  896,
    1024, 1152, 1280, 1408, 1536, 1664, 1792, 1920,
    2048, 2176, 2304, 2432, 2560, 2688, 2816, 2944,
    3072, 3200, 3328, 3456, 3584, 3712, 3840, 3968,
    3968, 3840, 3712, 3584, 3456, 3328, 3200, 3072,
    2944, 2816, 2688, 2560, 2432, 2304, 2176, 2048,
    1920, 1792, 1664, 1536, 1408, 1280, 1152, 1024,
     896,  768,  640,  512,  384,  256,  128,    0,
};

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

/* dac_ker_ck = APB1.  D2CCIP1R.DAC12SEL[2:0] = 001. */
static void dac_kernel_clock_apb1(void)
{
    MODIFY_REG(RCC->D2CCIP1R, (0x7UL << 25), (0x1UL << 25));
}

static int dac_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    DAC_ChannelConfTypeDef ch = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DAC12_CLK_ENABLE();
    dac_kernel_clock_apb1();

    /* PA4 = DAC1_OUT1, analog, no pull. */
    gpio.Pin = EXP_DAC1_OUT1_PIN;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(EXP_DAC1_OUT1_PORT, &gpio);

    hdac.Instance = DAC1;
    if (HAL_DAC_Init(&hdac) != HAL_OK) {
        return -1;
    }

    ch.DAC_Trigger = DAC_TRIGGER_NONE;
    ch.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
    if (HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_1) != HAL_OK) {
        return -1;
    }
    if (HAL_DAC_Start(&hdac, DAC_CHANNEL_1) != HAL_OK) {
        return -1;
    }
    return 0;
}

static uint32_t tim6_kernel_hz(void)
{
    RCC_ClkInitTypeDef clk = {0};
    uint32_t latency = 0u;

    HAL_RCC_GetClockConfig(&clk, &latency);
    /* APB1 prescaler != 1 -> timer clock is twice PCLK1. */
    return (clk.APB1CLKDivider == RCC_APB1_DIV1)
               ? HAL_RCC_GetPCLK1Freq()
               : HAL_RCC_GetPCLK1Freq() * 2u;
}

static int tim6_init(uint32_t fs_hz)
{
    TIM_MasterConfigTypeDef master = {0};
    uint32_t arr;

    if (fs_hz == 0u) {
        return -1;
    }
    arr = tim6_kernel_hz() / fs_hz;      /* prescaler = 1 */
    if (arr < 2u) {
        return -1;
    }

    __HAL_RCC_TIM6_CLK_ENABLE();

    htim6.Instance = TIM6;
    htim6.Init.Prescaler = 0u;
    htim6.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim6.Init.Period = arr - 1u;
    htim6.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim6.Init.RepetitionCounter = 0u;
    htim6.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    if (HAL_TIM_Base_Init(&htim6) != HAL_OK) {
        return -1;
    }

    master.MasterOutputTrigger = TIM_TRGO_UPDATE;
    master.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
    if (HAL_TIMEx_MasterConfigSynchronization(&htim6, &master) != HAL_OK) {
        return -1;
    }
    return 0;
}

static int dac_dma_init(void)
{
    __HAL_RCC_DMA1_CLK_ENABLE();

    hdma_dac1.Instance = DMA1_Stream5;
    hdma_dac1.Init.Request = DMA_REQUEST_DAC1_CH1;
    hdma_dac1.Init.Direction = DMA_MEMORY_TO_PERIPH;
    hdma_dac1.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_dac1.Init.MemInc = DMA_MINC_ENABLE;
    hdma_dac1.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_dac1.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdma_dac1.Init.Mode = DMA_CIRCULAR;
    hdma_dac1.Init.Priority = DMA_PRIORITY_HIGH;
    hdma_dac1.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    hdma_dac1.Init.MemBurst = DMA_MBURST_SINGLE;
    hdma_dac1.Init.PeriphBurst = DMA_PBURST_SINGLE;

    return (HAL_DMA_Init(&hdma_dac1) == HAL_OK) ? 0 : -1;
}

/* Start a circular table waveform: TIM6 TRGO -> DAC request -> DMA. */
static int dac_wave_start(const uint16_t *tab, uint32_t n, uint32_t fs_hz)
{
    DAC_ChannelConfTypeDef ch = {0};

    (void)HAL_TIM_Base_Stop(&htim6);
    (void)HAL_DAC_Stop(&hdac, DAC_CHANNEL_1);

    if (tim6_init(fs_hz) != 0) {
        return -1;
    }
    if (dac_dma_init() != 0) {
        return -1;
    }

    __HAL_LINKDMA(&hdac, DMA_Handle1, hdma_dac1);

    ch.DAC_Trigger = DAC_TRIGGER_T6_TRGO;
    ch.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
    if (HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_1) != HAL_OK) {
        return -1;
    }

    if (HAL_DAC_Start_DMA(&hdac, DAC_CHANNEL_1, (uint32_t *)tab, n,
                          DAC_ALIGN_12B_R) != HAL_OK) {
        return -1;
    }

    /* No callbacks are needed: keep the DMA and the DAC underrun
     * interrupt quiet. */
    __HAL_DMA_DISABLE_IT(&hdma_dac1, DMA_IT_TC | DMA_IT_HT);
    __HAL_DAC_DISABLE_IT(&hdac, DAC_IT_DMAUDR1);
    __HAL_DAC_CLEAR_FLAG(&hdac, DAC_FLAG_DMAUDR1);

    if (HAL_TIM_Base_Start(&htim6) != HAL_OK) {
        return -1;
    }
    return 0;
}

static void dac_wave_stop(void)
{
    (void)HAL_TIM_Base_Stop(&htim6);
    (void)HAL_DAC_Stop_DMA(&hdac, DAC_CHANNEL_1);
}

/* Back to a software-driven DC output (also used between parts). */
static void dac_resume_dc(uint32_t code)
{
    DAC_ChannelConfTypeDef ch = {0};

    (void)HAL_DAC_Stop(&hdac, DAC_CHANNEL_1);
    ch.DAC_Trigger = DAC_TRIGGER_NONE;
    ch.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
    (void)HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_1);
    (void)HAL_DAC_Start(&hdac, DAC_CHANNEL_1);
    (void)HAL_DAC_SetValue(&hdac, DAC_CHANNEL_1, DAC_ALIGN_12B_R, code);
}

static int dds_start(uint32_t freq_hz)
{
    DAC_ChannelConfTypeDef ch = {0};

    if (freq_hz == 0u || freq_hz > LAB11_DDS_MAX_HZ) {
        return -1;
    }

    (void)HAL_TIM_Base_Stop_IT(&htim6);
    (void)HAL_DAC_Stop(&hdac, DAC_CHANNEL_1);

    if (tim6_init(LAB11_DDS_FS_HZ) != 0) {
        return -1;
    }

    ch.DAC_Trigger = DAC_TRIGGER_NONE;   /* values are written by the ISR */
    ch.DAC_OutputBuffer = DAC_OUTPUTBUFFER_ENABLE;
    if (HAL_DAC_ConfigChannel(&hdac, &ch, DAC_CHANNEL_1) != HAL_OK) {
        return -1;
    }
    if (HAL_DAC_Start(&hdac, DAC_CHANNEL_1) != HAL_OK) {
        return -1;
    }

    s_dds_phase = 0u;
    s_dds_phase_inc = (uint32_t)(((uint64_t)freq_hz << 32) / LAB11_DDS_FS_HZ);
    s_dds_running = 1u;

    HAL_NVIC_SetPriority(TIM6_DAC_IRQn, 2u, 0u);
    HAL_NVIC_EnableIRQ(TIM6_DAC_IRQn);

    return (HAL_TIM_Base_Start_IT(&htim6) == HAL_OK) ? 0 : -1;
}

static void dds_stop(void)
{
    s_dds_running = 0u;
    (void)HAL_TIM_Base_Stop_IT(&htim6);
    HAL_NVIC_DisableIRQ(TIM6_DAC_IRQn);
    (void)HAL_DAC_Stop(&hdac, DAC_CHANNEL_1);
}

void TIM6_DAC_IRQHandler(void)
{
    if (__HAL_TIM_GET_FLAG(&htim6, TIM_FLAG_UPDATE) != RESET &&
        __HAL_TIM_GET_IT_SOURCE(&htim6, TIM_IT_UPDATE) != RESET) {
        __HAL_TIM_CLEAR_IT(&htim6, TIM_IT_UPDATE);
        if (s_dds_running != 0u) {
            /* Top 6 bits of the 32-bit phase index the 64-entry table. */
            uint32_t idx = (s_dds_phase >> 26) & (LAB11_SINE_POINTS - 1u);

            DAC1->DHR12R1 = s_sine64[idx];
            s_dds_phase += s_dds_phase_inc;
        }
    }
}

int main(void)
{
    static const uint16_t dc_codes[5] = { 0u, 1024u, 2048u, 3072u, 4095u };
    static const uint32_t dds_freqs[4] = { 500u, 1000u, 2000u, 5000u };
    uint32_t i;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab11] DAC on PA4: DC / table+DMA / DDS\r\n");
    BSP_UART_SendString("[Lab11] keep the AD9833 module unplugged (PA4 = DAC_OUT1 = FSYNC)\r\n");

    if (dac_init() != 0) {
        fail_loop("[Lab11] DAC init FAILED\r\n");
    }

    /* ---- Part A: DC levels, DMM on PA4 ---- */
    BSP_UART_SendString("[Lab11] part A: DC sweep, measure PA4 with a DMM\r\n");
    for (i = 0u; i < 5u; i++) {
        (void)HAL_DAC_SetValue(&hdac, DAC_CHANNEL_1, DAC_ALIGN_12B_R, dc_codes[i]);
        BSP_UART_Printf("[Lab11] DC code=%lu -> %lu mV\r\n",
                        (unsigned long)dc_codes[i],
                        (unsigned long)(((uint32_t)dc_codes[i] * LAB11_VREF_MV) / 4095u));
        HAL_Delay(1000u);
    }

    /* ---- Part B: 1 kHz sine, table + TIM6/DMA ---- */
    BSP_UART_SendString("[Lab11] part B: 1 kHz sine, 64-point table + TIM6/DMA\r\n");
    if (dac_wave_start(s_sine64, LAB11_SINE_POINTS, LAB11_WAVE_FS_HZ) != 0) {
        fail_loop("[Lab11] sine DMA start FAILED\r\n");
    }
    HAL_Delay(5000u);

    /* ---- Part C: 1 kHz triangle, same path ---- */
    BSP_UART_SendString("[Lab11] part C: 1 kHz triangle, same table+DMA path\r\n");
    if (dac_wave_start(s_tri64, LAB11_SINE_POINTS, LAB11_WAVE_FS_HZ) != 0) {
        fail_loop("[Lab11] triangle DMA start FAILED\r\n");
    }
    HAL_Delay(5000u);

    dac_wave_stop();
    dac_resume_dc(2048u);
    BSP_UART_SendString("[Lab11] waveform DMA stopped, PA4 back to 1.65 V DC\r\n");

    /* ---- Part D: DDS, phase accumulator in the TIM6 interrupt ---- */
    BSP_UART_SendString("[Lab11] part D: DDS sweep, phase accumulator @100 kHz\r\n");
    for (i = 0u; i < 4u; i++) {
        if (dds_start(dds_freqs[i]) != 0) {
            fail_loop("[Lab11] DDS start FAILED\r\n");
        }
        BSP_UART_Printf("[Lab11] DDS f=%lu Hz phase_inc=%lu\r\n",
                        (unsigned long)dds_freqs[i],
                        (unsigned long)s_dds_phase_inc);
        HAL_Delay(3000u);
    }
    dds_stop();
    dac_resume_dc(2048u);

    BSP_UART_SendString("[Lab11] done: PA4 at 1.65 V, LED heartbeat\r\n");
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
