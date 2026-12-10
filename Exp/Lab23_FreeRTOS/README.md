# Lab23 FreeRTOS：任务、队列、互斥量与软件定时器

在 STM32H743 上跑 **FreeRTOS V10.2**（Cortex-M7 端口），演示多任务调度、
队列生产者/消费者、UART 互斥量、2 s 软件定时器，以及堆/栈水位统计。
**仅 STM32 侧**，不依赖任何外部器件。

## 关键配置

| 项 | 值 |
|---|---|
| 内核 | FreeRTOS V10.2（`D:\DSO_V8.5\FreeRTOS`） |
| 端口 | GCC：`portable/GCC/ARM_CM7/r0p1`；Keil(AC6)：同一份 GCC 端口 |
| Tick | 1 kHz（`configTICK_RATE_HZ`），SysTick 优先级 15 |
| 堆 | `heap_4`，32 KB（`configTOTAL_HEAP_SIZE`） |
| 优先级 | 0..6；logger=1、led/producer=2、consumer/timer=3 |
| 时间基 | SysTick 同时供 `HAL_GetTick()` 与内核使用（`exp_it.c` 里路由） |

## 任务与对象

| 对象 | 优先级 | 周期/行为 |
|---|---|---|
| `led` | 2 | 500 ms 走位点亮 BG_LED1–4（MCP23017） |
| `prod` | 2 | 200 ms 向队列发送递增计数 |
| `cons` | 3 | 阻塞收队列，累计并每 10 条打印 |
| `log` | 1 | 2 s 打印堆/队列/栈水位 |
| 软件定时器 | 3 | 2 s 周期，累计触发次数 |
| 互斥量 | — | 串行化所有 UART 输出 |

## 现象

```text
[Lab23] FreeRTOS tasks/queue/mutex/timer
[Lab23] starting scheduler (1 kHz tick)
[Lab23] queue: got=10 sum=45
[Lab23] t=2s heap_free=26712/32768 min=26712 q=1 prod=10 cons=9 timer=1
[Lab23] stacks(words): led=347 prod=351 cons=278 log=264 idle=...
[Lab23] queue: got=20 sum=190
...
```

- `heap_free` 创建任务后稳定；`min` 是历史最低值；
- `q` 是队列当前深度（生产者 200 ms、消费者即时，通常 0/1）；
- 栈水位单位为 **word**，越小越接近溢出；
- 软件定时器每秒触发 0.5 次（2 s 周期），`timer` 递增。

## 说明与限制

- FreeRTOS 与 HAL 共用 SysTick：`FreeRTOSConfig.h` 把 `vPortSVCHandler` /
  `xPortPendSVHandler` 映射为 `SVC_Handler` / `PendSV_Handler`（这两个是
  裸异常处理函数，不能包一层 C 调用）；`exp_it.c` 只包装 `SysTick_Handler`，
  先 `HAL_IncTick()` 再 `xPortSysTickHandler()`；
- **HAL_Init() 会先开 SysTick**：调度器启动前内核 tick 不能运行，`exp_it.c`
  用 `xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED` 守卫；否则上电
  1 ms 内访问未初始化的任务列表 → 无串口输出、疑似卡死；
- `HAL_Delay()` 是忙等，会占住 CPU；任务里请用 `vTaskDelay()`；
- BG_LED 走软件 I2C，只有 `led` 任务访问；UART 输出统一走 `logf()` 的互斥量；
- 栈溢出钩子 `configCHECK_FOR_STACK_OVERFLOW=2`、堆失败钩子均已实现；
- 与 Lab21/22 无引脚冲突（本实验只用 USART1 与 MCP23017 的 I2C）。

## 构建

```bash
cd Exp/Lab23_FreeRTOS
make
```

Keil：`MDK-ARM/Lab23_FreeRTOS.uvprojx`（C 标准 **gnu11**）；CubeIDE：
`STM32CubeIDE`（`python Exp/ci/scaffold_lab23.py` 生成）。
