# Lab11 DAC 与 DDS：波形生成（PA4）

用 STM32H743 的 12 位 DAC 在 PA4 上输出直流、正弦、三角波，最后用
相位累加器实现可调频的 DDS。

## 硬件与冲突

- **PA4 = DAC1_OUT1**（模拟输出，量程 0 ~ VDDA）；
- 控制板上 **PA4 同时是 AD9833 的 FSYNC**，两者**二选一**：
  做本实验时不要插 AD9833 模块；
- AD9833 的 SPI3 时钟/数据在 **PC10/PC12**，与 SDMMC1（Lab19 TF 卡）
  也二选一；
- 观测：直流用万用表量 PA4；波形建议用示波器；没有示波器时可用
  Lab09 的 ADC 回环（PA4 → PA6 短接线）自检。

## 构建

```bash
cd Exp/Lab11_DAC_DDS
make
```

Keil：`MDK-ARM/Lab11_DAC_DDS.uvprojx`；CubeIDE：`STM32CubeIDE` 工程。

## 实验流程

| 阶段 | 内容 | 时间 |
|---|---|---|
| A | 直流扫描：0/1024/2048/3072/4095 → 0/0.82/1.65/2.48/3.3 V | 5 s |
| B | 1 kHz 正弦：64 点表 + TIM6 TRGO + DMA1（CPU 不参与） | 5 s |
| C | 1 kHz 三角：同一路径，只换表 | 5 s |
| D | DDS：TIM6 100 kHz 中断 + 32 位相位累加，500/1000/2000/5000 Hz | 12 s |

## 现象

```text
[Lab11] DAC on PA4: DC / table+DMA / DDS
[Lab11] keep the AD9833 module unplugged (PA4 = DAC_OUT1 = FSYNC)
[Lab11] part A: DC sweep, measure PA4 with a DMM
[Lab11] DC code=0 -> 0 mV
[Lab11] DC code=1024 -> 825 mV
...
[Lab11] part B: 1 kHz sine, 64-point table + TIM6/DMA
[Lab11] part C: 1 kHz triangle, same table+DMA path
[Lab11] part D: DDS sweep, phase accumulator @100 kHz
[Lab11] DDS f=1000 Hz phase_inc=42949672
```

- 万用表量 PA4 应与打印的 mV 相差在几十 mV 内（DAC 增益误差 + 表误差）；
- 示波器看 B/C 段应为 1 kHz、幅度约 0 ~ 3.2 V、偏置 1.65 V；
- D 段频率随打印变化，相位累加不改变定时器周期。

**2026-11-20 实测**（万用表，mV）：

```text
code=0 -> 19, 1024 -> 817, 2048 -> 1633, 3072 -> 2451, 4095 -> 3238
```

本板 VDDA 约 3.266 V，按 `code/4095 × 3266` 计算应为
0 / 816.7 / 1633.2 / 2449.9 / 3266。中间三点误差 ≤3 LSB；
两端 19 mV 与 3238 mV 是**输出缓冲器的上下限**（不能完全到轨），
属正常。注意串口打印用的是标称 3.300 V，所以比实测偏高约 1%。

## 关键参数

```text
表长 64，更新率 64 kHz  ->  f_out = 64 kHz / 64 = 1 kHz
DDS: f_out = fs * phase_inc / 2^32,  fs = 100 kHz
     phase_inc(1 kHz) = 2^32 / 100 = 42949672
     频率分辨率 = 100 kHz / 2^32 ≈ 23 µHz
```

## 实现要点

- DAC 内核时钟取 **APB1**：本仓库裁剪过的 CMSIS 头没有
  `DAC12SEL` 宏，代码直接写 `RCC->D2CCIP1R[27:25] = 001`；
  默认值（pll2_p）在 Lab11 不可用，因为 PLL2 未启动；
- 表放在 **Flash（const）**，DMA 直接读，不需要 cache clean；
- 波形模式用 `DAC_TRIGGER_T6_TRGO` + `HAL_DAC_Start_DMA()` 循环搬运；
  DDS 模式改为 `DAC_TRIGGER_NONE`，在 TIM6 中断里写 `DAC1->DHR12R1`；
- 启动 DMA 后关掉 TC/HT 中断（不需要回调）。
