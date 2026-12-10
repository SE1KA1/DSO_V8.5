# Lab07 PWM：PA8 1 kHz + BG_LED1 呼吸灯

TIM1_CH1（PA8）输出 1 kHz PWM，占空比 0→100%→0 每 200 ms 变 10%；
BG_LED1 用 **50 Hz 软件 PWM（20 级）**跟随同一占空比，亮度随时间
渐变，直观体现“占空比 → 亮度”。

## 构建

```bash
cd Exp/Lab07_PWM
make
```

Keil：`MDK-ARM/Lab07_PWM.uvprojx`；CubeIDE：`STM32CubeIDE` 工程。

## 现象

- PA8 输出 1 kHz PWM，占空比 0..100% 循环；示波器/逻辑分析仪可测；
- 若板载蜂鸣器接 PA8，会听到 1 kHz 音调随占空比变化；
- BG_LED1 亮度随占空比呼吸（亮→暗→亮）；
- 串口每 500 ms 打印 `PA8 duty=..% CCR=.. BG_LED1 duty=..%`。

## 与 Lab08 联调

用杜邦线把 **PA8 接到 PA15**，Lab08 的 TIM2_CH1 输入捕获即可测量
本实验的 1 kHz 与占空比。
