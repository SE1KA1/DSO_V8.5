# Lab26 看门狗与低功耗：IWDG + STOP / STANDBY

用 **独立看门狗 IWDG** 演示"停喂→复位→复位原因识别"，再用 **RTC 唤醒**
演示 STOP 与 STANDBY 两种低功耗模式。整个过程自动循环，串口可完整观察。

## 关键配置

| 项 | 值 |
|---|---|
| IWDG | LSI 32 kHz / 256 = 125 Hz，Reload 1250 → **10 s** 超时 |
| 复位原因 | POR / NRST / SFT / IWDG / WWDG / LPWR / STANDBY(SB) |
| RTC | LSE 晶振起振优先，失败回退 LSI；127/255 → 1 Hz |
| STOP | `HAL_PWREx_EnterSTOPMode(LOWPOWER, WFI, D1)`，RTC 唤醒 5 s |
| STANDBY | `HAL_PWR_EnterSTANDBYMode()`，RTC 闹钟 10 s 唤醒 |
| 备份寄存器 | `RTC->BKP1R` 启动计数（跨复位保持） |

## 自动循环

1. **上电/复位**：打印复位原因与启动计数；RTC 初始化；
2. **IWDG 演示**：喂狗 6 次（3 s），随后停止喂狗，约 10 s 后 IWDG 复位；
3. **第二次启动**（原因=IWDG）：跑 3 次 STOP（每次 RTC 唤醒 5 s），
   然后进入 STANDBY，RTC 闹钟 10 s 后唤醒；
4. **第三次启动**（原因=STANDBY wake）：回到第 2 步，循环。

> IWDG 复位后看门狗仍在运行，所以 STOP 演示里每次进入前/唤醒后都会喂狗，
> 5 s 的 STOP 窗口小于 10 s 超时。

## 现象

```text
[Lab26] IWDG + STOP/STANDBY low-power
[Lab26] reset cause: power-on
[Lab26] boot counter: 1
[Lab26] RTC clock: LSI ~32 kHz (fallback)
[Lab26] IWDG demo: feed for 3 s, then stop feeding
[Lab26] feed 1/6
...
[Lab26] stop feeding -> IWDG reset in ~10 s
```

复位后：

```text
[Lab26] reset cause: IWDG
[Lab26] boot counter: 2
[Lab26] STOP demo: RTC wake-up every 5 s
[Lab26] enter STOP #1 ...
[Lab26] woke from STOP #1
...
[Lab26] STANDBY in 1 s, RTC alarm wakes after 10 s
```

再次上电/唤醒后：

```text
[Lab26] reset cause: STANDBY wake
[Lab26] boot counter: 3
[Lab26] IWDG demo: ...
```

## 说明与限制

- LSE 晶振不起振时自动用 LSI，RTC 走时约慢 2–3%（同 Lab20）；
- STOP 唤醒后时钟回到 HSI，固件会重新执行 `EXP_SystemClock_Config()` 与
  `BSP_UART_Init()`，否则串口不工作；
- STANDBY 唤醒等价于复位：RAM 丢失，只有备份域（RTC/BKP）保留；
- 本实验只演示 IWDG；WWDG 仅在复位原因里识别，未单独配置；
- 整板断电后时间/计数丢失属正常（无 VBAT）。

## 构建

```bash
cd Exp/Lab26_Watchdog_LowPower
make
```

Keil：`MDK-ARM/Lab26_Watchdog_LowPower.uvprojx`；CubeIDE：`STM32CubeIDE`
（`python Exp/ci/scaffold_lab26.py` 生成）。
