# Lab08 定时器输入测频：PA1 板载 PHY REF_CLK（无线）

单引脚自捕获不可行：TIM3_CH1 作为输出时 `CC1S=00`，TI1 与输入滤波器
断开，CH2 间接 TI1 看不到边沿。

改用**完全不需要外部连线的板载信号**：

- **PA1 = RMII_REF_CLK**（LAN8720A 输出，50 MHz 或 25 MHz）；
- **PA1 = TIM2_CH2**（AF1）；
- 50 MHz 边沿太快，逐边沿捕获中断不现实，因此 TIM2 用 **外部时钟模式**
  （TI2FP2 驱动 32-bit 计数器），每 1 s 读一次计数差值。

## 构建

```bash
cd Exp/Lab08_InputCapture
make
```

Keil：`MDK-ARM/Lab08_InputCapture.uvprojx`；CubeIDE：`STM32CubeIDE` 工程。

## 现象

PHY 供电时：

```text
[Lab08] REFCLK counts=50000000/s f=50000000 Hz (duty fixed by PHY ~50%)
```

25 MHz 时 counts≈25000000。无扩展板/PHY 未供电时打印
`no REF_CLK`。

**2026-11-18 实测**（BIDT 核心板，PHY 供电）：

```text
[Lab08] REFCLK counts=50000091/s f=50000091 Hz (duty fixed by PHY ~50%)
```

计数在 50 000 090～50 000 092 之间波动（约 ±0.05 ppm），说明定时器外部
计数与 1 s 闸门都准确；上电首秒 49 951 201 是闸门起点未对齐，属正常。

## 说明

- 本实验验证的是**定时器输入计数/测频**，不是逐边沿 IC 中断；
- 占空比由 PHY 固定约 50%，不测 duty；
- 若要同时测频率和占空比，仍需 **PC2→PC3 短接** 或 **PA8→PA15**；
- PA1 同时是 ETH RMII_REF_CLK；本实验不初始化 ETH，只复用为 TIM2_CH2。
