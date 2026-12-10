# Lab09 ADC：PA6 + PC2/PC3 + VREFINT（轮询基线）

- PA6（ADC1_INP3）：单通道轮询；
- PC2（ADC3_INP0）、PC3（ADC3_INP1）：ADC3 扫描轮询；
- VREFINT（ADC3 内部通道）：反推 VDDA。

> 首版 DMA 初始化在实机上失败，先改成轮询基线确认 ADC 本身；DMA 作为
> 后续选做扩展。

## 构建

```bash
cd Exp/Lab09_ADC
make
```

Keil：`MDK-ARM/Lab09_ADC.uvprojx`；CubeIDE：`STM32CubeIDE` 工程。

## 现象

串口每 500 ms 输出：

```text
[Lab09] PA6=.. mV PC2=.. mV PC3=.. mV VDDA=.. mV
```

- 给 PA6/PC2/PC3 接 0–3.3V 已知电压，读数应接近；
- VDDA 应接近 3.3V（板载 3.287V 参考）。

**2026-11-18 实测**（三路悬空）：

```text
[Lab09] PA6=4 mV PC2=2 mV PC3=0 mV VDDA=3316 mV
```

- VDDA 3.30–3.33 V ⇒ VREFINT 反推链路正确；
- 三路只有 0–18 mV 的跳变 ⇒ 引脚悬空（模拟输入阻抗高，拾取少量噪声），
  **不是 ADC 故障**。验证线性度必须接已知电压，例如：
  - PC2 用杜邦线接 3V3 → 应读到约 3300 mV（PC3/PA6 同理）；
  - 或接 10 kΩ 电位器分压，扫 0/25/50/75/100%。
- ADC 换算公式本身没变：`V = raw * VDDA / 65535`。

## 说明

- 若仍打印 `ADC init FAILED`，现在会额外打印具体失败步骤
  （ADC1/ADC3 的 Init/Calibration/Channel）；
- PC2/PC3 已不再被 Lab08 占用。
