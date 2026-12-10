# Lab03 GPIO 输入：XO2 8 按键

通过 FMC16 读取 XO2 ModeA 的 8 个面板按键（F1..F8），显示在
DP8..DP1、LED1..LED8 与 BG_LED1..BG_LED8 上，并通过 USART1 打印变化。

## 构建

GCC：

```bash
cd Exp/Lab03_GPIO_Input
make
```

Keil：

打开 `MDK-ARM/Lab03_GPIO_Input.uvprojx`，Rebuild → Download。

## 现象

- 按下 F1..F8，对应 DP8..DP1 显示 1，松开显示 0；
- LED1..LED8 与 BG_LED1..BG_LED8 同步点亮；
- 串口输出 `[Lab03] keys=0x.. events=.. mode=12`；
- 若 XO2 未响应，串口每秒打印 `XO2 status timeout`。

## 依赖

- XO2 已烧录 ModeA（模式 12）位流；
- FMC16：NE1=PC7，16-bit，PH8 桥使能；
- 8 按键由 XO2 消抖，`keys` 位定义 bit0=F1 … bit7=F8。
