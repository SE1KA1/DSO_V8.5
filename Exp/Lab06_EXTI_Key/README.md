# Lab06 EXTI 外部中断：MCP23017 INTA

用 MCP23017 #1（0x26）的 INTA（PB4）做真正的外部中断：GPB0..GPB7 接
5 向摇杆（A/B/C/D/CENTER）与 EC11（A/B/R）。中断触发后读取 GPB，
把按下的输入映射到 BG_LED1..8、XO2 LED1..8 和 7 段事件计数。

> 8 个 XO2 面板按键（F1..F8）经 FMC16 轮询，不在 STM32 EXTI 上；
> 8 按键的读取见 Lab03。本实验用 MCP23017 INTA 演示 EXTI。

## 硬件前提：U5_JP 必须选 2-3（2026-11-30 结项）

底板 U5 是 GPB5/GPB4/GPB3 的二选一总线开关（MCP23017 #2 与 EC2 共用
这三根线），选择脚 `BG_EC2_KEY_SEL` 由 **U5_JP** 跳线决定：

| U5_JP | BG_EC2_KEY_SEL | GPB5/4/3 接的是 |
|---|---|---|
| **2-3（本实验必须）** | GND | 摇杆 C / D / CENTER，可正常读取 |
| 1-2 | 3.3 V | EC2 A/B/R，摇杆 C/D/CENTER 读不到 |
| 未插（悬空） | 不确定 | 电平随机，C/D/CENTER 时好时坏 |

之前 C/D/CENTER 失效就是跳线缺失导致选择脚悬空；**把 U5_JP 短接 2-3 后
5 向按键全部正常，Lab06 已实机验证通过并结项**。Lab18 同样依赖此跳线。

## 寄存器审计（2026-11-21 新增）

上电先打印 MCP23017 的完整寄存器快照，并对 GPB 做一次"上拉开关"探针：

```text
[Lab06] --- GPB audit ---
[Lab06] IODIRB=0xFF  (1=input, 0=output) outputs=0x00
[Lab06] GPPUB =0xFF  (1=100k pull-up enabled)
[Lab06] GPIOB =0xFF  (current pin level)
[Lab06] OLATB =0x00  (output latch)
[Lab06] pull-up probe: on=0xFF off=0x00 restore=0xFF
```

| 现象 | 含义 |
|---|---|
| `IODIRB=0xFF`、`GPPUB=0xFF` | 配置正确：GPB 全输入、内部上拉使能 |
| `outputs` 非 0 | 对应位被设成**输出**，按键状态不会出现在 GPB |
| `GPPUB` 有 0 位 | 该位无上拉，悬空节点用万用表会量到 0.2–0.8 V 的"假电平" |
| `probe on=0xFF` | 上拉能把节点拉高 ⇒ MCP 引脚通路正常，外部开关/线路是断的 |
| `probe on` 有 0 位 | 该位被外部拉低：按键按下、短路，或总线开关导通 |

之后主循环每 100 ms 轮询，GPB 变化时打印解码行：

```text
[Lab06] mon gpb=0xFF | A=1 B=1 C=1 D=1 CEN=1 | EC_A=1 EC_B=1 EC_R=1
```

按下某个键时对应位应变成 0（输入低有效）。

### 驱动探针（`LAB06_DRIVE_TEST`）

上电后把 GPB 切成输出、每 500 ms 在 0x00/0xFF 之间翻转 6 s，然后恢复
输入+上拉。**测试期间不要按键**（按键对地短路时输出高电平会有电流）。
用途：用万用表分别量 **MCP 的 GPB 引脚** 与 **总线开关的 A 引脚**：

| MCP 引脚 | 开关 A 引脚 | 结论 |
|---|---|---|
| 跟着翻转 | 跟着翻转 | MCP 与走线正常，故障在开关通道或按键侧 |
| 跟着翻转 | 不动 | MCP 到开关之间的走线/焊点断开 |
| 不翻转 | — | MCP 引脚或其所在端口异常 |

## 构建

GCC：

```bash
cd Exp/Lab06_EXTI_Key
make
```

Keil：

打开 `MDK-ARM/Lab06_EXTI_Key.uvprojx`，Rebuild → Download。

## 现象

- 按摇杆/EC11，BG_LED 与 XO2 LED 对应位点亮；
- DP8..DP1 显示中断次数（十六进制）；
- 串口输出 `[Lab06] int=.. gpb=.. pressed=.. leds=..`。

## 依赖

- MCP23017 0x26：PB8/PB7 软件 I2C；
- INTA：PB4，开漏低有效，外部/内部上拉；
- XO2 ModeA：FMC16，用于 LED/7 段显示。
