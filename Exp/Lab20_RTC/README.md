# Lab20 RTC：日历、闹钟与周期唤醒

用 **LSE 32.768 kHz 晶振**驱动 RTC；晶振不起振时自动回退 **LSI（~32 kHz）**，
演示日历读写、闹钟中断、1 Hz 周期唤醒，以及备份域在复位后保持时间/计数的能力。

## 关键配置

| 项 | 值 |
|---|---|
| 时钟源 | LSE 32.768 kHz 晶振（`RCC_LSE_ON`，驱动能力 HIGH）；失败自动 LSI |
| 分频 | 异步 127（32768/128 = 256 Hz）→ 同步 255（1 Hz） |
| 格式 | 24 小时制、BCD 存储、HAL 以 `RTC_FORMAT_BIN` 读写 |
| 备份寄存器 | `BKP0R` magic、`BKP1R` 复位原因、`BKP2R` 启动计数、`BKP3R` 闹钟计数 |
| 闹钟 | A，5 s 后触发，触发后重新装载 |
| 唤醒 | `CK_SPRE_16BITS` 计数 0 → **1 Hz** |

## 实验流程

1. 打开 PWR 时钟与备份域访问；先配 `LSEDRIVE` 再 `RCC_LSE_ON`，轮询 LSERDY
   （超时 1.5 s）；失败则打开 LSI 并把 RTC 时钟源切到 LSI；
2. 读 RCC 复位标志得到本次复位原因，并打印 `BKP1R` 里**上一次**的原因；
3. `BKP0R` 不等于 magic 说明是首次上电 → 写入默认时间（2026-11-24 12:00:00），
   否则打印"备份域保持运行"；
4. 读日期时间（HAL 要求先 `GetTime` 再 `GetDate`）；
5. 装载 5 s 闹钟 + 1 Hz 唤醒定时器，使能 `RTC_Alarm_IRQn` / `RTC_WKUP_IRQn`；
6. 主循环每 5 s 打印一次时间与唤醒计数；闹钟触发时打印并重新装载。

## 现象

```text
[Lab20] RTC calendar / alarm / wake-up (LSE/LSI)
[Lab20] RTC clock: LSI ~32 kHz (LSE crystal failed -> fallback)
[Lab20] note: RTC clock source changed -> backup domain reset
[Lab20] reset cause: power-on (previous run: unknown)
[Lab20] boot counter: 1 (backup register)
[Lab20] first boot: date/time initialised
[Lab20] now: 2026-11-24 Tue 12:00:00
[Lab20] alarm A armed: +5 s (re-armed after each fire)
[Lab20] wake-up timer: 1 Hz
[Lab20] ALARM #1
[Lab20] alarm at 2026-11-24 Tue 12:00:05
[Lab20] tick: 2026-11-24 Tue 12:00:05
[Lab20] wake-up interrupts: 5
...
```

**按一下复位键**再观察：

```text
[Lab20] reset cause: NRST pin (previous run: power-on)
[Lab20] boot counter: 2 (backup register)
[Lab20] backup domain kept running: date/time restored
[Lab20] now: 2026-11-24 Tue 12:01:23
```

时间继续走、启动计数递增、复位原因记录贯通——这就是备份域的作用。

## 说明与限制

- **备份域只保 VDD/VBAT 存在时的复位**；整板断电 3V3 后时间会丢
  （没有纽扣电池时属正常），重新上电会走"first boot"分支；
- **LSE 必须用晶振模式 `RCC_LSE_ON`**；`RCC_LSE_BYPASS` 是"外部时钟输入"，
  板上焊的是 32.768 kHz 晶振时用它必然等不到 LSERDY（旧版本 `RTC init FAILED`
  的根因）；
- LSI 精度约 ±5%，日历会走慢约 2–3%（本实验约 1 分钟/天），教学够用；
- 切换 RTC 时钟源会触发 HAL 复位备份域（`BKP0R..3R` 清零），因此**首次回退
  LSI 那一次**启动计数从 1 开始、时间重新初始化，属预期；
- 若 LSE、LSI 都失败才会打印 `RTC init FAILED`；
- 闹钟/唤醒都走 EXTI 17/20，NVIC 使能在 `HAL_RTC_SetAlarm_IT` /
  `HAL_RTCEx_SetWakeUpTimer_IT` 之后单独打开；
- 闹钟亚秒屏蔽用 `RTC_ALARMSUBSECONDMASK_ALL`：用 `NONE` 会等 SSR=0，
  现象是"比设定晚约 1 秒"；
- 若要把时间写进备份 SRAM（4 KB），需 `HAL_PWREx_EnableBkUpSRAM()`。

## 构建

```bash
cd Exp/Lab20_RTC
make
```

Keil：`MDK-ARM/Lab20_RTC.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab20.py` 生成，脚本补 `hal_rtc.c / hal_rtc_ex.c`）。
