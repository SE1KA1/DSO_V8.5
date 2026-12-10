/**
 * @file main.c
 * @brief Lab10: STM32H743 internal temperature sensor (ADC3 channel 18).
 *
 * ADC3 also samples VREFINT (channel 19) so VDDA and the temperature
 * calibration are both taken into account.  The result is the MCU die
 * temperature, not the room temperature.
 *
 * Accuracy notes
 * --------------
 *  - TS_CAL1/TS_CAL2 are single-point factory values (30 C and 110 C at
 *    VDDA = 3.3 V).  The on-chip sensor is a few-degree part; it is fine
 *    for die-temperature monitoring and trends, not for 0.5 C metrology.
 *  - The raw temperature reading is ratiometric to VDDA, so it is
 *    normalised to the factory VREFINT value before the formula.
 *  - The very first conversions after power-up can be taken while the
 *    3.3 V rail (and the FPGA configuration current) is still settling.
 *    That sample is printed separately and must not be used for the
 *    accuracy verdict.  The die also starts to self-heat within seconds,
 *    so "cold start" is the closest point to ambient that exists.
 *  - Both the unfiltered (T_raw) and the filtered (T) value are printed,
 *    so the filter cannot hide an error that the accuracy check looks for.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#define TS_CAL1_ADDR       ((volatile uint16_t *)0x1FF1E820UL)  /* 30 C  */
#define TS_CAL2_ADDR       ((volatile uint16_t *)0x1FF1E840UL)  /* 110 C */
#define VREFINT_CAL_ADDR   ((volatile uint16_t *)0x1FF1E860UL)  /* 3.3 V */

#define VREFINT_CAL_VREF   3300u

/* 16 conversions per channel, then a 1/8 exponential filter.  The filter
 * is applied in 0.01 C units with rounding, so its dead band is ~0.005 C
 * and it does not freeze small real changes. */
#define LAB10_AVG_N        16u
#define LAB10_EMA_SHIFT    3u

/* Let the 3.3 V rail settle before the first reported sample.  The die
 * is still close to ambient after one second. */
#define LAB10_SETTLE_MS    1000u

ADC_HandleTypeDef hadc3;

static int adc3_init(void)
{
    ADC_ChannelConfTypeDef ch = {0};

    __HAL_RCC_ADC3_CLK_ENABLE();

    hadc3.Instance = ADC3;
    hadc3.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
    hadc3.Init.Resolution = ADC_RESOLUTION_16B;
    hadc3.Init.ScanConvMode = ENABLE;
    hadc3.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    hadc3.Init.LowPowerAutoWait = DISABLE;
    hadc3.Init.ContinuousConvMode = DISABLE;
    hadc3.Init.NbrOfConversion = 2u;
    hadc3.Init.DiscontinuousConvMode = DISABLE;
    hadc3.Init.NbrOfDiscConversion = 1u;
    hadc3.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc3.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc3.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
    hadc3.Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
    hadc3.Init.OversamplingMode = DISABLE;
    hadc3.Init.BoostMode = ENABLE;
    if (HAL_ADC_Init(&hadc3) != HAL_OK) {
        BSP_UART_SendString("[Lab10] ADC3 HAL_ADC_Init FAILED\r\n");
        return -1;
    }
    if (HAL_ADCEx_Calibration_Start(&hadc3, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK) {
        BSP_UART_SendString("[Lab10] ADC3 calibration FAILED\r\n");
        return -1;
    }

    ch.SamplingTime = ADC_SAMPLETIME_810CYCLES_5;
    ch.SingleDiff = ADC_SINGLE_ENDED;
    ch.OffsetNumber = ADC_OFFSET_NONE;
    ch.Offset = 0u;

    ch.Channel = ADC_CHANNEL_TEMPSENSOR;  /* 18, ADC3 only */
    ch.Rank = ADC_REGULAR_RANK_1;
    if (HAL_ADC_ConfigChannel(&hadc3, &ch) != HAL_OK) {
        BSP_UART_SendString("[Lab10] temperature channel FAILED\r\n");
        return -1;
    }

    ch.Channel = ADC_CHANNEL_VREFINT;     /* 19, ADC3 only */
    ch.Rank = ADC_REGULAR_RANK_2;
    if (HAL_ADC_ConfigChannel(&hadc3, &ch) != HAL_OK) {
        BSP_UART_SendString("[Lab10] VREFINT channel FAILED\r\n");
        return -1;
    }

    return 0;
}

static int adc3_read_avg(uint16_t *temp_raw, uint16_t *vref_raw)
{
    uint32_t sum_t = 0u;
    uint32_t sum_v = 0u;
    uint8_t i;

    for (i = 0u; i < LAB10_AVG_N; i++) {
        if (HAL_ADC_Start(&hadc3) != HAL_OK) return -1;
        if (HAL_ADC_PollForConversion(&hadc3, 20u) != HAL_OK) {
            HAL_ADC_Stop(&hadc3);
            return -1;
        }
        sum_t += HAL_ADC_GetValue(&hadc3);
        if (HAL_ADC_PollForConversion(&hadc3, 20u) != HAL_OK) {
            HAL_ADC_Stop(&hadc3);
            return -1;
        }
        sum_v += HAL_ADC_GetValue(&hadc3);
        HAL_ADC_Stop(&hadc3);
    }
    *temp_raw = (uint16_t)(sum_t / LAB10_AVG_N);
    *vref_raw = (uint16_t)(sum_v / LAB10_AVG_N);
    return 0;
}

/* y += (x - y) / 2^shift, rounded so that a residual smaller than half a
 * unit is not silently frozen out by integer truncation. */
static int32_t ema_step(int32_t prev, int32_t x)
{
    const int32_t half = 1 << (LAB10_EMA_SHIFT - 1);
    int32_t d = x - prev;

    if (d >= 0) {
        d = (d + half) >> LAB10_EMA_SHIFT;
    } else {
        d = -((-d + half) >> LAB10_EMA_SHIFT);
    }
    return prev + d;
}

/* Absolute value of the fractional part of a 0.01 C value. */
static long frac2(long centi)
{
    long f = centi % 100;
    return (f < 0) ? -f : f;
}

int main(void)
{
    uint16_t temp_raw = 0u;
    uint16_t vref_raw = 0u;
    int32_t temp_filt_centi = 0;
    uint8_t filt_valid = 0u;
    int32_t t1, t2, vcal;
    int32_t slope_x10, lsb_mc_x10;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    t1 = (int32_t)(*TS_CAL1_ADDR);
    t2 = (int32_t)(*TS_CAL2_ADDR);
    vcal = (int32_t)(*VREFINT_CAL_ADDR);

    BSP_UART_SendString("\r\n[Lab10] internal temperature sensor (ADC3)\r\n");

    if (t2 <= t1 || vcal == 0) {
        BSP_UART_SendString("[Lab10] bad factory calibration values\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }

    /* Publish the factory calibration so the accuracy of any reading can
     * be re-derived by hand.  slope is in LSB per C, 1 LSB in mC. */
    slope_x10 = ((t2 - t1) * 10) / 80;
    lsb_mc_x10 = (80000 * 10) / (t2 - t1);
    BSP_UART_Printf("[Lab10] cal TS_CAL1=%ld(30C) TS_CAL2=%ld(110C) VREFINT_CAL=%ld\r\n",
                    (long)t1, (long)t2, (long)vcal);
    BSP_UART_Printf("[Lab10] slope=%ld.%ld LSB/C  1LSB=%ld.%ld mC\r\n",
                    (long)(slope_x10 / 10), (long)(slope_x10 % 10),
                    (long)(lsb_mc_x10 / 10), (long)(lsb_mc_x10 % 10));

    if (adc3_init() != 0) {
        BSP_UART_SendString("[Lab10] ADC3 init FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }

    /* Boot sample: printed before the settle delay so rail inrush is
     * visible.  Do not use it for the accuracy verdict. */
    if (adc3_read_avg(&temp_raw, &vref_raw) == 0 && vref_raw != 0u) {
        uint32_t vdda_mv = ((uint32_t)VREFINT_CAL_VREF * (uint32_t)vcal) / vref_raw;
        int32_t temp_norm = ((int32_t)temp_raw * vcal) / (int32_t)vref_raw;
        int32_t temp_centi = 3000 + ((temp_norm - t1) * 8000) / (t2 - t1);

        BSP_UART_Printf("[Lab10] boot raw_t=%u raw_vref=%u VDDA=%lu mV T=%ld.%02ld C "
                        "(rail may still be settling)\r\n",
                        (unsigned)temp_raw, (unsigned)vref_raw,
                        (unsigned long)vdda_mv,
                        (long)(temp_centi / 100), frac2(temp_centi));
    }

    HAL_Delay(LAB10_SETTLE_MS);

    for (;;) {
        if (adc3_read_avg(&temp_raw, &vref_raw) == 0 && vref_raw != 0u) {
            uint32_t vdda_mv = ((uint32_t)VREFINT_CAL_VREF * (uint32_t)vcal) / vref_raw;
            int32_t temp_norm = ((int32_t)temp_raw * vcal) / (int32_t)vref_raw;
            int32_t temp_centi = 3000 + ((temp_norm - t1) * 8000) / (t2 - t1);

            if (filt_valid == 0u) {
                temp_filt_centi = temp_centi;
                filt_valid = 1u;
            } else {
                temp_filt_centi = ema_step(temp_filt_centi, temp_centi);
            }

            BSP_UART_Printf("[Lab10] raw_t=%u raw_vref=%u VDDA=%lu mV "
                            "T_raw=%ld.%02ld C T=%ld.%02ld C\r\n",
                            (unsigned)temp_raw,
                            (unsigned)vref_raw,
                            (unsigned long)vdda_mv,
                            (long)(temp_centi / 100), frac2(temp_centi),
                            (long)(temp_filt_centi / 100), frac2(temp_filt_centi));
            BSP_LED_Toggle(1);
        } else {
            BSP_UART_SendString("[Lab10] ADC3 read FAILED\r\n");
        }
        HAL_Delay(500u);
    }
}
