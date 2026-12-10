# Lab22 FMC16 / XO2 FPGA 通信（STM32 侧）

用 **FMC 16 位异步接口**访问 XO2 ModeA 从机（`0x60000000`，NE1=PC7），
演示总线探测、协议状态读取、事务延迟测量，以及 7 段数码管、LED1–12、
8 按键（F1–F8）的读写。**不含 FPGA 工具/位流**；XO2 需预先烧好同事的
ModeA 位流（Lab03 已使用同一份）。

> ⚠️ **PE2–PE6 与 Lab21 的 SPI4 复用**：本实验与 Lab21 **二选一**，
> 不能同时初始化 FMC16 和 SPI4。

## 关键配置

| 项 | 值 |
|---|---|
| 总线 | FMC Bank1，`0x60000000`（64 KB），16 位，Mode A |
| 片选 | NE1 = PC7；NOE/NWE = PD4/PD5 |
| 桥使能 | PH8（低有效）；PH7（BSW）同拉低 |
| 协议 | `A55A/5AA5` 帧、CRC16、命令 0x0003 GET_STATUS / 0x0006 SET_DISPLAY / 0x0007 SET_LED / 0x0008 SET_SEG_RAW |
| 人机接口 | DP8–DP1 数码管、LED1–12、F1–F10 按键 |
| 缓存 | FMC 区走 MPU non-cacheable，避免 D-Cache 返回旧字 |

协议实现复用 `Exp/Common/Src/xo2_modea.c`（Lab03 同一份）。

## 实验流程

1. 初始化 FMC16（GPIO/时序/MPU/PH8 桥）并打印配置；
2. 原始总线探测 `XO2_ProbeBus()`，读状态机 mode（应为 12=MA）；
3. 用 DWT 测三条事务延迟：GET_STATUS / SET_DISPLAY / SET_LED；
4. **数码管**：每秒把 32 位十六进制计数器写到 DP8–DP1；
5. **LED**：LED1–12 每 200 ms 走位一次；
6. **按键**：F1–F10 变化时打印；按住时把按键位图镜像到 LED1–LED10；
7. **原始段码**：启动时 8 位全显示段 G（0x40）1 s，演示 `SET_SEG_RAW`；
8. 每 5 s 打印一次 mode/keys/events/timestamp。

## 现象

XO2 已烧 ModeA 位流时：

```text
[Lab22] FMC16 <-> XO2 ModeA (STM32 side)
[Lab22] base 0x60000000, 16-bit, mode A, NE1=PC7, bridge PH8
[Lab22] probe=0xFFFF (raw idle word) set-mode12 rc=0
[Lab22] latency: status=331us display=308us led=306us
[Lab22] note: probe 0xFFFF = idle/no pending packet; status read is authoritative
[Lab22] status: mode=12 keys=0x000 events=0 ts=1836124ms
[Lab22] raw segment demo: all digits = 0x40 (G)
[Lab22] keys=0x001 events=1 mode=12
[Lab22] tick mode=12 keys=0x000 events=1 ts=15000ms
```

未烧位流/桥未连通时：

```text
[Lab22] probe=0xFFFF set-mode12 rc=-1
[Lab22] status read FAILED (XO2 bitstream?)
[Lab22] status timeout (XO2 not responding)
```

## 说明与限制

- 本实验只做 **STM32 侧**；XO2 侧使用现成 ModeA 位流（含 FMC16 从机、
  按键消抖、数码管扫描），不包含 Lattice 工具链/位流源码；
- `XO2_ProbeBus()` 只是读一个原始字：XO2 空闲、没有待发帧时也会返回 `0xFFFF`。
  **以 `XO2_ReadStatus()` 成功与否为准**；只有状态读失败时才去查桥使能/
  XO2 位流/FMC 引脚占用；
- 事务延迟约 300 µs 属正常：协议层要轮询等待 `A55A` 帧头（多次 FMC 读）；
- FMC 区必须 non-cacheable（MPU 已在 `XO2_Init` 内配置）；
- 按键、数码管、LED 的语义由 XO2 位流定义，本实验只调用其协议；
- 与 Lab21（SPI4）互斥：同一时刻只能启用一个。

## 构建

```bash
cd Exp/Lab22_FMC16_XO2
make
```

Keil：`MDK-ARM/Lab22_FMC16_XO2.uvprojx`；CubeIDE：`STM32CubeIDE`
（`python Exp/ci/scaffold_lab22.py` 生成）。
