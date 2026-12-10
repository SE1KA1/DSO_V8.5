/**
 * @file main.c
 * @brief Lab26: independent watchdog (IWDG) + low-power modes (STOP/STANDBY).
 *
 * Cycle (automatic, visible on the serial port):
 *   1. boot 1  : feed IWDG for 3 s, then stop feeding -> IWDG reset;
 *   2. boot 2  : IWDG reset detected -> three RTC wake-up cycles in STOP
 *                (5 s each), then enter STANDBY with an RTC alarm in 10 s;
 *   3. boot 3  : STANDBY wake detected -> back to step 1.
 *
 * The RTC runs from LSE when the crystal starts, otherwise LSI (same fallback
 * as Lab20).  Backup registers keep the boot counter across resets.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include <stdio.h>
#include <string.h>

#define LAB26_LSE_TIMEOUT_MS 1500u
/* LSI 32 kHz / 256 = 125 Hz; 1250 counts = 10 s.  Long enough that a 5 s
 * STOP cycle (and the IWDG demo's deliberate stop) both behave predictably. */
#define LAB26_IWDG_PRESCALER IWDG_PRESCALER_256
#define LAB26_IWDG_RELOAD    1250u

RTC_HandleTypeDef hrtc;
IWDG_HandleTypeDef hiwdg;

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

/* ---- reset cause ------------------------------------------------------ */
static void print_reset_cause(void)
{
    uint32_t boots = RTC->BKP1R + 1u;

    RTC->BKP1R = boots;

    if (__HAL_PWR_GET_FLAG(PWR_FLAG_SB) != 0u) {
        __HAL_PWR_CLEAR_FLAG(PWR_FLAG_SB);
        BSP_UART_SendString("[Lab26] reset cause: STANDBY wake\r\n");
    } else if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDG1RST) != 0u) {
        BSP_UART_SendString("[Lab26] reset cause: IWDG\r\n");
    } else if (__HAL_RCC_GET_FLAG(RCC_FLAG_WWDG1RST) != 0u) {
        BSP_UART_SendString("[Lab26] reset cause: WWDG\r\n");
    } else if (__HAL_RCC_GET_FLAG(RCC_FLAG_LPWR1RST) != 0u) {
        BSP_UART_SendString("[Lab26] reset cause: low-power\r\n");
    } else if (__HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST) != 0u) {
        BSP_UART_SendString("[Lab26] reset cause: software\r\n");
    } else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PINRST) != 0u) {
        BSP_UART_SendString("[Lab26] reset cause: NRST pin\r\n");
    } else {
        BSP_UART_SendString("[Lab26] reset cause: power-on\r\n");
    }

    BSP_UART_Printf("[Lab26] boot counter: %lu\r\n", (unsigned long)boots);
    __HAL_RCC_CLEAR_RESET_FLAGS();
}

/* ---- RTC (LSE crystal, fallback LSI) --------------------------------- */
static int lse_try_start(void)
{
    uint32_t t0;

    __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_HIGH);
    __HAL_RCC_LSE_CONFIG(RCC_LSE_ON);
    t0 = HAL_GetTick();
    while (__HAL_RCC_GET_FLAG(RCC_FLAG_LSERDY) == 0u) {
        if ((HAL_GetTick() - t0) > LAB26_LSE_TIMEOUT_MS) {
            __HAL_RCC_LSE_CONFIG(RCC_LSE_OFF);
            return -1;
        }
    }
    return 0;
}

static int rtc_init(void)
{
    RCC_OscInitTypeDef osc;
    RCC_PeriphCLKInitTypeDef periph;
    uint32_t src;

    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();

    if (lse_try_start() == 0) {
        src = RCC_RTCCLKSOURCE_LSE;
        BSP_UART_SendString("[Lab26] RTC clock: LSE 32768 Hz\r\n");
    } else {
        (void)memset(&osc, 0, sizeof(osc));
        osc.OscillatorType = RCC_OSCILLATORTYPE_LSI;
        osc.PLL.PLLState = RCC_PLL_NONE;
        osc.LSIState = RCC_LSI_ON;
        if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
            return -1;
        }
        src = RCC_RTCCLKSOURCE_LSI;
        BSP_UART_SendString("[Lab26] RTC clock: LSI ~32 kHz (fallback)\r\n");
    }

    (void)memset(&periph, 0, sizeof(periph));
    periph.PeriphClockSelection = RCC_PERIPHCLK_RTC;
    periph.RTCClockSelection = src;
    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        return -2;
    }
    __HAL_RCC_RTC_ENABLE();

    hrtc.Instance = RTC;
    hrtc.Init.HourFormat = RTC_HOURFORMAT_24;
    hrtc.Init.AsynchPrediv = 127u;
    hrtc.Init.SynchPrediv = 255u;
    hrtc.Init.OutPut = RTC_OUTPUT_DISABLE;
    hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    hrtc.Init.OutPutType = RTC_OUTPUT_TYPE_OPENDRAIN;
    return (HAL_RTC_Init(&hrtc) == HAL_OK) ? 0 : -3;
}

static uint32_t rtc_now_seconds(void)
{
    RTC_TimeTypeDef t;
    RTC_DateTypeDef d;

    (void)memset(&t, 0, sizeof(t));
    (void)memset(&d, 0, sizeof(d));
    if (HAL_RTC_GetTime(&hrtc, &t, RTC_FORMAT_BIN) != HAL_OK ||
        HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN) != HAL_OK) {
        return 0u;
    }
    return (uint32_t)t.Hours * 3600u + (uint32_t)t.Minutes * 60u +
           (uint32_t)t.Seconds;
}

/* ---- demos ------------------------------------------------------------ */
static void iwdg_demo(void)
{
    uint8_t i;

    BSP_UART_SendString("[Lab26] IWDG demo: feed for 3 s, then stop feeding\r\n");

    hiwdg.Instance = IWDG1;
    hiwdg.Init.Prescaler = LAB26_IWDG_PRESCALER;   /* LSI/256 = 125 Hz */
    hiwdg.Init.Reload = LAB26_IWDG_RELOAD;         /* 10 s timeout */
    hiwdg.Init.Window = IWDG_WINDOW_DISABLE;
    if (HAL_IWDG_Init(&hiwdg) != HAL_OK) {
        fail_loop("[Lab26] IWDG init FAILED\r\n");
    }

    for (i = 0u; i < 6u; i++) {
        (void)HAL_IWDG_Refresh(&hiwdg);
        BSP_UART_Printf("[Lab26] feed %u/6\r\n", (unsigned)(i + 1u));
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }

    BSP_UART_SendString("[Lab26] stop feeding -> IWDG reset in ~10 s\r\n");
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

static void stop_demo(void)
{
    uint8_t i;

    BSP_UART_SendString("[Lab26] STOP demo: RTC wake-up every 5 s\r\n");

    for (i = 0u; i < 3u; i++) {
        /* The IWDG keeps running after its reset; feed it so the 5 s STOP
         * window is shorter than the 10 s timeout. */
        (void)HAL_IWDG_Refresh(&hiwdg);
        if (HAL_RTCEx_SetWakeUpTimer_IT(&hrtc, 5u,
                                        RTC_WAKEUPCLOCK_CK_SPRE_16BITS) != HAL_OK) {
            BSP_UART_SendString("[Lab26] wake-up timer FAILED\r\n");
            return;
        }
        HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);
        BSP_UART_Printf("[Lab26] enter STOP #%u ...\r\n", (unsigned)(i + 1u));
        HAL_SuspendTick();
        HAL_PWREx_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI,
                                PWR_D1_DOMAIN);
        HAL_ResumeTick();

        /* STOP wakes on HSI; restore the 400 MHz profile and the UART. */
        EXP_SystemClock_Config();
        BSP_UART_Init(EXP_UART_BAUD);
        (void)HAL_IWDG_Refresh(&hiwdg);
        BSP_UART_Printf("[Lab26] woke from STOP #%u\r\n", (unsigned)(i + 1u));
        HAL_RTCEx_DeactivateWakeUpTimer(&hrtc);
    }
}

static void standby_demo(void)
{
    RTC_AlarmTypeDef alarm;
    uint32_t total = (rtc_now_seconds() + 10u) % 86400u;

    (void)memset(&alarm, 0, sizeof(alarm));
    alarm.AlarmTime.Hours = (uint8_t)(total / 3600u);
    alarm.AlarmTime.Minutes = (uint8_t)((total / 60u) % 60u);
    alarm.AlarmTime.Seconds = (uint8_t)(total % 60u);
    alarm.AlarmTime.TimeFormat = RTC_HOURFORMAT12_AM;
    alarm.AlarmMask = RTC_ALARMMASK_DATEWEEKDAY;
    alarm.AlarmSubSecondMask = RTC_ALARMSUBSECONDMASK_ALL;
    alarm.AlarmDateWeekDaySel = RTC_ALARMDATEWEEKDAYSEL_DATE;
    alarm.AlarmDateWeekDay = 1u;
    alarm.Alarm = RTC_ALARM_A;

    /* IT variant also enables EXTI17, which is what wakes the core from
     * STANDBY; no ISR runs because the MCU resets on wake. */
    if (HAL_RTC_SetAlarm_IT(&hrtc, &alarm, RTC_FORMAT_BIN) != HAL_OK) {
        BSP_UART_SendString("[Lab26] RTC alarm arm FAILED\r\n");
        return;
    }

    BSP_UART_SendString("[Lab26] STANDBY in 1 s, RTC alarm wakes after 10 s\r\n");
    HAL_Delay(1000u);
    __HAL_PWR_CLEAR_FLAG(PWR_FLAG_WU);
    HAL_PWR_EnterSTANDBYMode();
}

void RTC_WKUP_IRQHandler(void)
{
    HAL_RTCEx_WakeUpTimerIRQHandler(&hrtc);
}

/* ---- main ------------------------------------------------------------- */
int main(void)
{
    uint8_t standby_wake;
    uint8_t iwdg_reset;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    /* Backup-register access is needed before the boot counter is updated. */
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();

    /* IWDG keeps running across resets; set the instance so Refresh() is
     * valid even on the boot that does not call HAL_IWDG_Init(). */
    hiwdg.Instance = IWDG1;

    BSP_UART_SendString("\r\n[Lab26] IWDG + STOP/STANDBY low-power\r\n");

    standby_wake = (uint8_t)((__HAL_PWR_GET_FLAG(PWR_FLAG_SB) != 0u) ? 1u : 0u);
    iwdg_reset = (uint8_t)((__HAL_RCC_GET_FLAG(RCC_FLAG_IWDG1RST) != 0u) ? 1u : 0u);

    print_reset_cause();

    if (rtc_init() != 0) {
        fail_loop("[Lab26] RTC init FAILED\r\n");
    }
    if (standby_wake == 0u) {
        HAL_NVIC_SetPriority(RTC_WKUP_IRQn, 5u, 0u);
    }

    if (iwdg_reset != 0u) {
        /* Second boot: exercise STOP, then STANDBY. */
        stop_demo();
        standby_demo();
        for (;;) {
        }
    }

    /* Power-on / NRST / STANDBY wake: start with the IWDG reset demo. */
    iwdg_demo();
    for (;;) {
    }
}
