# Lab05 时钟、SysTick 与 TIM6 中断

验证 400 MHz 时钟树，用 TIM6 产生 1 ms 中断；主循环从毫秒计数派生
500 ms（LED）和 1000 ms（串口）事件。

## 构建

GCC：

```bash
cd Exp/Lab05_Clock_Timer
make
```

产物在 `build/`（`.elf/.hex/.bin/.map`）。

Keil：

打开 `MDK-ARM/Lab05_Clock_Timer.uvprojx`，Rebuild → Download；
产物在 `MDK-ARM/Objects/`。

## 现象

- 串口打印 SYSCLK/PCLK1；
- 每秒输出 `[Lab05] t=... ms`；
- BG_LED1 每 500 ms 翻转。
