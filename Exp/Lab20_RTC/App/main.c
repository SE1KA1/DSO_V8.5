/**
 * @file main.c
 * @brief Lab20: RTC calendar, alarm and periodic wake-up (LSE crystal,
 *        automatic fallback to LSI when the crystal does not start).
 *
 * The RTC runs from the backup domain, so the date/time survives a reset
 * while VDD (or VBAT) is present.  The lab demonstrates:
 *
 *   1. reset cause from RCC flags + the one stored in a backup register;
 *   2. first-boot detection with a magic word in BKP0R (set the date once);
 *   3. calendar readout (date + time, shadow registers read in the HAL
 *      mandated order: GetTime then GetDate);
 *   4. alarm A every 5 s -> interrupt -> LED + counter;
 *   5. wake-up timer at 1 Hz -> interrupt, counted in the main loop.
 *
 * Pressing RESET should keep the same time and increase the boot counter:
 * that is the point of the backup domain.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include <stdio.h>
#include <string.h>

#define RTC_MAGIC        0x32F2u
#define BKP_MAGIC_REG    (RTC->BKP0R)
#define BKP_RESET_REG    (RTC->BKP1R)
#define BKP_BOOT_REG     (RTC->BKP2R)
#define BKP_ALARM_REG    (RTC->BKP3R)

/* How long to wait for the 32.768 kHz crystal before falling back to LSI. */
#define LAB20_LSE_TIMEOUT_MS  1500u

typedef enum {
    LAB20_RTC_CLK_LSE = 0,
    LAB20_RTC_CLK_LSI
} lab20_rtc_clk_t;

static lab20_rtc_clk_t s_rtc_clk = LAB20_RTC_CLK_LSE;
static uint8_t s_bd_reset;   /* 1 = HAL reset the backup domain (RTCSEL change) */

RTC_HandleTypeDef hrtc;

static volatile uint32_t s_alarm_count;
static volatile uint8_t s_alarm_flag;
static volatile uint32_t s_wakeup_count;

/* ---- interrupt plumbing --------------------------------------------- */
void RTC_Alarm_IRQHandler(void)
{
    HAL_RTC_AlarmIRQHandler(&hrtc);
}

void RTC_WKUP_IRQHandler(void)
{
    HAL_RTCEx_WakeUpTimerIRQHandler(&hrtc);
}

void HAL_RTC_AlarmAEventCallback(RTC_HandleTypeDef *hrtc_unused)
{
    (void)hrtc_unused;
    s_alarm_count++;
    s_alarm_flag = 1u;
}

void HAL_RTCEx_WakeUpTimerEventCallback(RTC_HandleTypeDef *hrtc_unused)
{
    (void)hrtc_unused;
    s_wakeup_count++;
}

/* ---- time helpers ---------------------------------------------------- */
static const char *const s_weekday[8] = {
    "---", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun",
};

static void print_datetime(const char *tag)
{
    RTC_TimeTypeDef t;
    RTC_DateTypeDef d;

    (void)memset(&t, 0, sizeof(t));
    (void)memset(&d, 0, sizeof(d));

    /* HAL requires GetTime before GetDate (shadow register unlock). */
    if (HAL_RTC_GetTime(&hrtc, &t, RTC_FORMAT_BIN) != HAL_OK ||
        HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN) != HAL_OK) {
        BSP_UART_SendString("[Lab20] RTC read FAILED\r\n");
        return;
    }
    BSP_UART_Printf("[Lab20] %s %04u-%02u-%02u %s %02u:%02u:%02u\r\n",
                    tag,
                    (unsigned)(2000u + d.Year), (unsigned)d.Month, (unsigned)d.Date,
                    s_weekday[(d.WeekDay < 8u) ? d.WeekDay : 0u],
                    (unsigned)t.Hours, (unsigned)t.Minutes, (unsigned)t.Seconds);
}

static uint32_t now_seconds(void)
{
    RTC_TimeTypeDef t;
    RTC_DateTypeDef d;

    (void)memset(&t, 0, sizeof(t));
    (void)memset(&d, 0, sizeof(d));
    if (HAL_RTC_GetTime(&hrtc, &t, RTC_FORMAT_BIN) != HAL_OK ||
        HAL_RTC_GetDate(&hrtc, &d, RTC_FORMAT_BIN) != HAL_OK) {
        return 0u;
    }
    return (uint32_t)t.Hours * 3600u + (uint32_t)t.Minutes * 60u + (uint32_t)t.Seconds;
}

/* ---- init ------------------------------------------------------------ */
/*
 * Start the 32.768 kHz crystal on PC14/PC15 and wait for LSERDY.
 * RCC_LSE_BYPASS is for an EXTERNAL clock source; a crystal needs
 * RCC_LSE_ON.  The drive strength must be programmed before enabling.
 * Returns 0 when the crystal is stable, -1 on timeout (LSE switched off).
 */
static int lse_try_start(void)
{
    uint32_t t0;

    __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_HIGH);
    __HAL_RCC_LSE_CONFIG(RCC_LSE_ON);

    t0 = HAL_GetTick();
    while (__HAL_RCC_GET_FLAG(RCC_FLAG_LSERDY) == 0u) {
        if ((HAL_GetTick() - t0) > LAB20_LSE_TIMEOUT_MS) {
            __HAL_RCC_LSE_CONFIG(RCC_LSE_OFF);
            return -1;
        }
    }
    return 0;
}

static int rtc_clock_init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_PeriphCLKInitTypeDef periph = {0};
    uint32_t rtcsel_before;

    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();

    if (lse_try_start() == 0) {
        s_rtc_clk = LAB20_RTC_CLK_LSE;
    } else {
        osc.OscillatorType = RCC_OSCILLATORTYPE_LSI;
        osc.PLL.PLLState = RCC_PLL_NONE;
        osc.LSIState = RCC_LSI_ON;
        if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
            return -1;
        }
        s_rtc_clk = LAB20_RTC_CLK_LSI;
    }

    periph.PeriphClockSelection = RCC_PERIPHCLK_RTC;
    periph.RTCClockSelection = (s_rtc_clk == LAB20_RTC_CLK_LSE)
                             ? RCC_RTCCLKSOURCE_LSE : RCC_RTCCLKSOURCE_LSI;

    /*
     * HAL_RCCEx_PeriphCLKConfig() resets the backup domain whenever RTCSEL
     * changes, which clears BKP0R..3R.  Record that so main() can warn:
     * the first LSI boot therefore restarts the boot counter at 1.
     */
    rtcsel_before = RCC->BDCR & RCC_BDCR_RTCSEL;
    s_bd_reset = (rtcsel_before != (periph.RTCClockSelection & RCC_BDCR_RTCSEL))
                 ? 1u : 0u;

    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        return -2;
    }
    __HAL_RCC_RTC_ENABLE();

    hrtc.Instance = RTC;
    hrtc.Init.HourFormat = RTC_HOURFORMAT_24;
    /* 32768 / 128 / 256 = 1.000 Hz on LSE; LSI (~32 kHz) gives ~0.977 Hz,
     * i.e. the calendar runs ~2.3 % slow (documented in the tutorial). */
    hrtc.Init.AsynchPrediv = 127u;        /* /128 -> 256 Hz */
    hrtc.Init.SynchPrediv = 255u;         /* /256 -> 1 Hz */
    hrtc.Init.OutPut = RTC_OUTPUT_DISABLE;
    hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    hrtc.Init.OutPutType = RTC_OUTPUT_TYPE_OPENDRAIN;

    return (HAL_RTC_Init(&hrtc) == HAL_OK) ? 0 : -3;
}

static void rtc_set_default_time(void)
{
    RTC_DateTypeDef d;
    RTC_TimeTypeDef t;

    (void)memset(&d, 0, sizeof(d));
    (void)memset(&t, 0, sizeof(t));

    d.Year = 26u;                       /* 2026 */
    d.Month = RTC_MONTH_NOVEMBER;
    d.Date = 24u;
    d.WeekDay = RTC_WEEKDAY_TUESDAY;
    (void)HAL_RTC_SetDate(&hrtc, &d, RTC_FORMAT_BIN);

    t.Hours = 12u;
    t.Minutes = 0u;
    t.Seconds = 0u;
    t.TimeFormat = RTC_HOURFORMAT12_AM;  /* ignored in 24 h mode */
    t.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
    t.StoreOperation = RTC_STOREOPERATION_RESET;
    (void)HAL_RTC_SetTime(&hrtc, &t, RTC_FORMAT_BIN);
}

static void alarm_set_in(uint32_t seconds)
{
    RTC_AlarmTypeDef alarm;
    uint32_t total = (now_seconds() + seconds) % 86400u;

    (void)memset(&alarm, 0, sizeof(alarm));
    alarm.AlarmTime.Hours = (uint8_t)(total / 3600u);
    alarm.AlarmTime.Minutes = (uint8_t)((total / 60u) % 60u);
    alarm.AlarmTime.Seconds = (uint8_t)(total % 60u);
    alarm.AlarmTime.TimeFormat = RTC_HOURFORMAT12_AM;
    alarm.AlarmMask = RTC_ALARMMASK_DATEWEEKDAY;   /* daily at this time */
    /* Ignore sub-seconds: with MASK_NONE the alarm waits for SSR==0, i.e. the
     * very end of the matching second, so the printed time looks 1 s late. */
    alarm.AlarmSubSecondMask = RTC_ALARMSUBSECONDMASK_ALL;
    alarm.AlarmDateWeekDaySel = RTC_ALARMDATEWEEKDAYSEL_DATE;
    alarm.AlarmDateWeekDay = 1u;
    alarm.Alarm = RTC_ALARM_A;

    if (HAL_RTC_SetAlarm_IT(&hrtc, &alarm, RTC_FORMAT_BIN) != HAL_OK) {
        BSP_UART_SendString("[Lab20] alarm arm FAILED\r\n");
    }
}

/* ---- reset cause ----------------------------------------------------- */
static uint8_t reset_cause_code(void)
{
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_PORRST) != 0u)   return 1u;  /* power-on */
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_PINRST) != 0u)   return 2u;  /* NRST */
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST) != 0u)   return 3u;  /* software */
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDG1RST) != 0u) return 4u;
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_WWDG1RST) != 0u) return 5u;
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_LPWR1RST) != 0u) return 6u;
    return 0u;
}

static const char *reset_cause_name(uint8_t code)
{
    switch (code) {
    case 1u: return "power-on";
    case 2u: return "NRST pin";
    case 3u: return "software";
    case 4u: return "IWDG";
    case 5u: return "WWDG";
    case 6u: return "low-power";
    default: return "unknown";
    }
}

int main(void)
{
    uint8_t cause;
    uint8_t previous;
    uint32_t boots;
    uint32_t last_print;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab20] RTC calendar / alarm / wake-up (LSE/LSI)\r\n");

    if (rtc_clock_init() != 0) {
        BSP_UART_SendString("[Lab20] RTC init FAILED (LSE and LSI both not ready?)\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }

    if (s_rtc_clk == LAB20_RTC_CLK_LSE) {
        BSP_UART_SendString("[Lab20] RTC clock: LSE 32768 Hz (crystal)\r\n");
    } else {
        BSP_UART_SendString("[Lab20] RTC clock: LSI ~32 kHz (LSE crystal failed -> fallback)\r\n");
    }
    if (s_bd_reset != 0u) {
        BSP_UART_SendString("[Lab20] note: RTC clock source changed -> backup domain reset\r\n");
    }

    cause = reset_cause_code();
    previous = (uint8_t)(BKP_RESET_REG & 0xFFu);
    boots = BKP_BOOT_REG + 1u;
    BSP_UART_Printf("[Lab20] reset cause: %s (previous run: %s)\r\n",
                    reset_cause_name(cause), reset_cause_name(previous));
    BSP_UART_Printf("[Lab20] boot counter: %lu (backup register)\r\n",
                    (unsigned long)boots);
    BKP_RESET_REG = cause;
    BKP_BOOT_REG = boots;
    __HAL_RCC_CLEAR_RESET_FLAGS();

    if (BKP_MAGIC_REG != RTC_MAGIC) {
        rtc_set_default_time();
        BKP_MAGIC_REG = RTC_MAGIC;
        BSP_UART_SendString("[Lab20] first boot: date/time initialised\r\n");
    } else {
        BSP_UART_SendString("[Lab20] backup domain kept running: date/time restored\r\n");
    }
    print_datetime("now:");

    alarm_set_in(5u);
    BSP_UART_SendString("[Lab20] alarm A armed: +5 s (re-armed after each fire)\r\n");

    if (HAL_RTCEx_SetWakeUpTimer_IT(&hrtc, 0u, RTC_WAKEUPCLOCK_CK_SPRE_16BITS) != HAL_OK) {
        BSP_UART_SendString("[Lab20] wake-up timer FAILED\r\n");
    } else {
        BSP_UART_SendString("[Lab20] wake-up timer: 1 Hz\r\n");
    }

    HAL_NVIC_SetPriority(RTC_Alarm_IRQn, 5u, 0u);
    HAL_NVIC_EnableIRQ(RTC_Alarm_IRQn);
    HAL_NVIC_SetPriority(RTC_WKUP_IRQn, 6u, 0u);
    HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);

    last_print = HAL_GetTick();

    for (;;) {
        if (s_alarm_flag != 0u) {
            s_alarm_flag = 0u;
            BSP_UART_Printf("[Lab20] ALARM #%lu\r\n", (unsigned long)s_alarm_count);
            BKP_ALARM_REG = s_alarm_count;
            print_datetime("alarm at");
            BSP_LED_Toggle(1);
            alarm_set_in(5u);            /* re-arm for the next one */
        }

        if ((HAL_GetTick() - last_print) >= 5000u) {
            last_print = HAL_GetTick();
            print_datetime("tick:");
            BSP_UART_Printf("[Lab20] wake-up interrupts: %lu\r\n",
                            (unsigned long)s_wakeup_count);
        }

        HAL_Delay(50u);
    }
}
