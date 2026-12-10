/**
 * @file main.c
 * @brief Lab09: ADC1 PA6 + ADC3 PC2/PC3/VREFINT (polling baseline).
 *
 * The first DMA version failed to initialise on the bench; this polling
 * baseline isolates the ADC itself.  DMA can be added later as an extension
 * once the ADC channels are confirmed.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#define VREFINT_CAL_ADDR   ((volatile uint16_t *)0x1FF1E860UL)
#define VREFINT_CAL_VREF   3300u

ADC_HandleTypeDef hadc1;
ADC_HandleTypeDef hadc3;

static int adc1_pa6_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    ADC_ChannelConfTypeDef ch = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_ADC12_CLK_ENABLE();
    HAL_Delay(1u);

    gpio.Pin = GPIO_PIN_6;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &gpio);

    hadc1.Instance = ADC1;
    hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
    hadc1.Init.Resolution = ADC_RESOLUTION_16B;
    hadc1.Init.ScanConvMode = DISABLE;
    hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    hadc1.Init.LowPowerAutoWait = DISABLE;
    hadc1.Init.ContinuousConvMode = DISABLE;
    hadc1.Init.NbrOfConversion = 1u;
    hadc1.Init.DiscontinuousConvMode = DISABLE;
    hadc1.Init.NbrOfDiscConversion = 1u;
    hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc1.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
    hadc1.Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
    hadc1.Init.OversamplingMode = DISABLE;
    hadc1.Init.BoostMode = ENABLE;
    if (HAL_ADC_Init(&hadc1) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC1 HAL_ADC_Init FAILED\r\n");
        return -1;
    }
    if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC1 calibration FAILED\r\n");
        return -1;
    }

    ch.Channel = ADC_CHANNEL_3;          /* PA6 = ADC1_INP3 */
    ch.Rank = ADC_REGULAR_RANK_1;
    ch.SamplingTime = ADC_SAMPLETIME_810CYCLES_5;
    ch.SingleDiff = ADC_SINGLE_ENDED;
    ch.OffsetNumber = ADC_OFFSET_NONE;
    ch.Offset = 0u;
    if (HAL_ADC_ConfigChannel(&hadc1, &ch) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC1 channel config FAILED\r\n");
        return -1;
    }
    return 0;
}

static int adc3_init(void)
{
    GPIO_InitTypeDef gpio = {0};
    ADC_ChannelConfTypeDef ch = {0};

    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_ADC3_CLK_ENABLE();
    HAL_Delay(1u);

    gpio.Pin = GPIO_PIN_2 | GPIO_PIN_3;
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &gpio);

    hadc3.Instance = ADC3;
    hadc3.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
    hadc3.Init.Resolution = ADC_RESOLUTION_16B;
    hadc3.Init.ScanConvMode = ENABLE;
    hadc3.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
    hadc3.Init.LowPowerAutoWait = DISABLE;
    hadc3.Init.ContinuousConvMode = DISABLE;
    hadc3.Init.NbrOfConversion = 3u;
    hadc3.Init.DiscontinuousConvMode = DISABLE;
    hadc3.Init.NbrOfDiscConversion = 1u;
    hadc3.Init.ExternalTrigConv = ADC_SOFTWARE_START;
    hadc3.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
    hadc3.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DR;
    hadc3.Init.Overrun = ADC_OVR_DATA_OVERWRITTEN;
    hadc3.Init.OversamplingMode = DISABLE;
    hadc3.Init.BoostMode = ENABLE;
    if (HAL_ADC_Init(&hadc3) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC3 HAL_ADC_Init FAILED\r\n");
        return -1;
    }
    if (HAL_ADCEx_Calibration_Start(&hadc3, ADC_CALIB_OFFSET, ADC_SINGLE_ENDED) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC3 calibration FAILED\r\n");
        return -1;
    }

    ch.SamplingTime = ADC_SAMPLETIME_810CYCLES_5;
    ch.SingleDiff = ADC_SINGLE_ENDED;
    ch.OffsetNumber = ADC_OFFSET_NONE;
    ch.Offset = 0u;

    ch.Channel = ADC_CHANNEL_0;          /* PC2 = ADC3_INP0 */
    ch.Rank = ADC_REGULAR_RANK_1;
    if (HAL_ADC_ConfigChannel(&hadc3, &ch) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC3 PC2 channel FAILED\r\n");
        return -1;
    }
    ch.Channel = ADC_CHANNEL_1;          /* PC3 = ADC3_INP1 */
    ch.Rank = ADC_REGULAR_RANK_2;
    if (HAL_ADC_ConfigChannel(&hadc3, &ch) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC3 PC3 channel FAILED\r\n");
        return -1;
    }
    ch.Channel = ADC_CHANNEL_VREFINT;    /* internal, ADC3 only */
    ch.Rank = ADC_REGULAR_RANK_3;
    if (HAL_ADC_ConfigChannel(&hadc3, &ch) != HAL_OK) {
        BSP_UART_SendString("[Lab09] ADC3 VREFINT channel FAILED\r\n");
        return -1;
    }
    return 0;
}

static int adc1_read(uint16_t *raw)
{
    if (HAL_ADC_Start(&hadc1) != HAL_OK) return -1;
    if (HAL_ADC_PollForConversion(&hadc1, 20u) != HAL_OK) {
        HAL_ADC_Stop(&hadc1);
        return -1;
    }
    *raw = (uint16_t)HAL_ADC_GetValue(&hadc1);
    HAL_ADC_Stop(&hadc1);
    return 0;
}

static int adc3_read(uint16_t raw[3])
{
    uint8_t i;

    if (HAL_ADC_Start(&hadc3) != HAL_OK) return -1;
    for (i = 0u; i < 3u; i++) {
        if (HAL_ADC_PollForConversion(&hadc3, 20u) != HAL_OK) {
            HAL_ADC_Stop(&hadc3);
            return -1;
        }
        raw[i] = (uint16_t)HAL_ADC_GetValue(&hadc3);
    }
    HAL_ADC_Stop(&hadc3);
    return 0;
}

int main(void)
{
    uint16_t raw3[3];
    uint16_t pa6_raw = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab09] ADC1 PA6 + ADC3 PC2/PC3/VREFINT (polling)\r\n");

    if (adc1_pa6_init() != 0 || adc3_init() != 0) {
        BSP_UART_SendString("[Lab09] ADC init FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }

    for (;;) {
        if (adc1_read(&pa6_raw) == 0 && adc3_read(raw3) == 0 && raw3[2] != 0u) {
            uint32_t vdda_mv = ((uint32_t)VREFINT_CAL_VREF * (*VREFINT_CAL_ADDR)) / raw3[2];
            uint32_t pa6_mv = ((uint32_t)pa6_raw * vdda_mv) / 65535u;
            uint32_t pc2_mv = ((uint32_t)raw3[0] * vdda_mv) / 65535u;
            uint32_t pc3_mv = ((uint32_t)raw3[1] * vdda_mv) / 65535u;

            BSP_UART_Printf("[Lab09] PA6=%lu mV PC2=%lu mV PC3=%lu mV VDDA=%lu mV\r\n",
                            (unsigned long)pa6_mv,
                            (unsigned long)pc2_mv,
                            (unsigned long)pc3_mv,
                            (unsigned long)vdda_mv);
            BSP_LED_Toggle(1);
        } else {
            BSP_UART_SendString("[Lab09] ADC read FAILED\r\n");
        }
        HAL_Delay(500u);
    }
}
