/**
 * @file main.c
 * @brief Lab23: FreeRTOS tasks, queue, mutex, software timer and heap stats.
 *
 * Demonstrates the STM32-side FreeRTOS basics:
 *   - four tasks at different priorities (LED, producer, consumer, logger);
 *   - a queue producer/consumer pair;
 *   - a mutex serialising UART output;
 *   - a 2 s software timer;
 *   - heap / stack high-water-mark reporting.
 *
 * SysTick is used by both HAL_GetTick() and the kernel: exp_it.c routes
 * SysTick/PendSV/SVC to FreeRTOS when EXP_USE_FREERTOS is defined.
 */
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "timers.h"

#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include <stdarg.h>
#include <stdio.h>

#define LAB23_QUEUE_LEN     8u
#define LAB23_LOG_STACK     384u   /* vsnprintf needs more than the minimum */
#define LAB23_TASK_STACK    384u

static QueueHandle_t      s_queue;
static SemaphoreHandle_t  s_log_mtx;
static TimerHandle_t      s_timer;

static TaskHandle_t s_h_led;
static TaskHandle_t s_h_prod;
static TaskHandle_t s_h_cons;
static TaskHandle_t s_h_log;

static volatile uint32_t s_timer_fires;
static volatile uint32_t s_produced;
static volatile uint32_t s_consumed;
static volatile uint32_t s_sum;

/* ---- serialised logging ---------------------------------------------- */
static void logf(const char *fmt, ...)
{
    char buf[192];
    va_list ap;

    va_start(ap, fmt);
    (void)vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if (s_log_mtx != NULL) {
        (void)xSemaphoreTake(s_log_mtx, portMAX_DELAY);
    }
    BSP_UART_SendString(buf);
    if (s_log_mtx != NULL) {
        (void)xSemaphoreGive(s_log_mtx);
    }
}

/* ---- tasks ------------------------------------------------------------ */
static void led_task(void *arg)
{
    uint8_t pos = 0u;
    (void)arg;

    for (;;) {
        BSP_LED_WriteMask((uint8_t)(1u << pos));   /* BG_LED1..4 walk */
        pos = (uint8_t)((pos + 1u) & 3u);
        vTaskDelay(pdMS_TO_TICKS(500u));
    }
}

static void producer_task(void *arg)
{
    (void)arg;

    for (;;) {
        uint32_t value = s_produced;
        if (xQueueSend(s_queue, &value, pdMS_TO_TICKS(50u)) == pdPASS) {
            s_produced++;
        }
        vTaskDelay(pdMS_TO_TICKS(200u));
    }
}

static void consumer_task(void *arg)
{
    uint32_t value;
    (void)arg;

    for (;;) {
        if (xQueueReceive(s_queue, &value, portMAX_DELAY) == pdPASS) {
            s_consumed++;
            s_sum += value;
            if ((s_consumed % 10u) == 0u) {
                logf("[Lab23] queue: got=%lu sum=%lu\r\n",
                     (unsigned long)s_consumed, (unsigned long)s_sum);
            }
        }
    }
}

static void log_task(void *arg)
{
    (void)arg;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(2000u));
        logf("[Lab23] t=%lus heap_free=%u/%u min=%u q=%u "
             "prod=%lu cons=%lu timer=%lu\r\n",
             (unsigned long)(xTaskGetTickCount() / configTICK_RATE_HZ),
             (unsigned)xPortGetFreeHeapSize(),
             (unsigned)configTOTAL_HEAP_SIZE,
             (unsigned)xPortGetMinimumEverFreeHeapSize(),
             (unsigned)uxQueueMessagesWaiting(s_queue),
             (unsigned long)s_produced, (unsigned long)s_consumed,
             (unsigned long)s_timer_fires);
        logf("[Lab23] stacks(words): led=%u prod=%u cons=%u log=%u "
             "idle=%u\r\n",
             (unsigned)uxTaskGetStackHighWaterMark(s_h_led),
             (unsigned)uxTaskGetStackHighWaterMark(s_h_prod),
             (unsigned)uxTaskGetStackHighWaterMark(s_h_cons),
             (unsigned)uxTaskGetStackHighWaterMark(s_h_log),
             (unsigned)uxTaskGetStackHighWaterMark(xTaskGetIdleTaskHandle()));
    }
}

/* ---- timer ------------------------------------------------------------ */
static void timer_cb(TimerHandle_t timer)
{
    (void)timer;
    s_timer_fires++;
}

/* ---- kernel hooks ----------------------------------------------------- */
void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    BSP_UART_SendString("[Lab23] STACK OVERFLOW: ");
    BSP_UART_SendString((name != NULL) ? name : "?");
    BSP_UART_SendString("\r\n");
    __disable_irq();
    for (;;) {
    }
}

void vApplicationMallocFailedHook(void)
{
    BSP_UART_SendString("[Lab23] MALLOC FAILED (heap exhausted)\r\n");
    __disable_irq();
    for (;;) {
    }
}

/* ---- main ------------------------------------------------------------- */
int main(void)
{
    BaseType_t rc;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab23] FreeRTOS tasks/queue/mutex/timer\r\n");

    /* SysTick is shared with HAL_GetTick(); FreeRTOS requires the lowest
     * priority for the kernel tick. */
    HAL_NVIC_SetPriority(SysTick_IRQn, 15u, 0u);

    s_log_mtx = xSemaphoreCreateMutex();
    s_queue = xQueueCreate(LAB23_QUEUE_LEN, sizeof(uint32_t));
    s_timer = xTimerCreate("t2s", pdMS_TO_TICKS(2000u), pdTRUE,
                           NULL, timer_cb);
    if (s_log_mtx == NULL || s_queue == NULL || s_timer == NULL) {
        BSP_UART_SendString("[Lab23] object create FAILED\r\n");
        for (;;) {
        }
    }

    rc = xTaskCreate(led_task, "led", LAB23_TASK_STACK, NULL, 2u, &s_h_led);
    rc &= xTaskCreate(producer_task, "prod", LAB23_TASK_STACK, NULL, 2u,
                      &s_h_prod);
    rc &= xTaskCreate(consumer_task, "cons", LAB23_TASK_STACK, NULL, 3u,
                      &s_h_cons);
    rc &= xTaskCreate(log_task, "log", LAB23_LOG_STACK, NULL, 1u, &s_h_log);
    if (rc != pdPASS) {
        BSP_UART_SendString("[Lab23] task create FAILED\r\n");
        for (;;) {
        }
    }

    (void)xTimerStart(s_timer, 0u);
    BSP_UART_SendString("[Lab23] starting scheduler (1 kHz tick)\r\n");
    vTaskStartScheduler();

    /* Only reached if the heap ran out inside the scheduler. */
    BSP_UART_SendString("[Lab23] scheduler returned!\r\n");
    for (;;) {
    }
}
