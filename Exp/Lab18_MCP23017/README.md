# Lab18 MCP23017：I/O 扩展 + 5 向摇杆 + EC11 + BG LED

用板载 **MCP23017 U6（I2C 0x26，PB8/PB7 软件 I2C）** 演示 16 位 I/O
扩展器的完整用法：PORTA 输出点亮 BG_LED1..8，PORTB 输入读取 5 向摇杆
和 EC11，全部**轮询**，不使用中断、不依赖 XO2。

## 硬件前提：U5_JP 必须短接 2-3

GPB5/GPB4/GPB3 与 EC2 编码器经底板 U5 总线开关二选一，选择脚
`BG_EC2_KEY_SEL` 由 U5_JP 决定：

| U5_JP | GPB5/4/3 接的是 |
|---|---|
| **2-3（必须）** | 摇杆 C / D / CENTER |
| 1-2 | EC2 A/B/R |
| 未插（悬空） | 电平不定，C/D/CENTER 失效 |

不接跳线时 C/D/CENTER 会读不到，这与 Lab06 遇到的硬件问题同源；
Lab06 已按此跳线实机验证通过并结项。

## 寄存器配置

| 寄存器 | 值 | 含义 |
|---|---|---|
| IODIRA | 0x00 | GPA0..7 输出（BG_LED1..8，低电平点亮） |
| IODIRB | 0xFF | GPB0..7 输入 |
| GPPUB | 0xFF | GPB 内部 100 kΩ 上拉（按键对地，低有效） |
| OLATA | ~LED 掩码 | 上电先写 0xFF，全部 LED 熄灭 |
| IOCON | 0x44 | BANK=0、MIRROR=1、ODR=1（本实验不用中断） |
| GPINTENB | 0x00 | 关闭中断，纯轮询 |

上电先打印 IODIRA/IODIRB/GPPUA/GPPUB/IOCON/OLATA/OLATB 快照，随后做
一遍 BG_LED 走位自检（验证 GPA 输出通路）。

## 输入映射

| GPB 位 | 功能 | 有效电平 |
|---|---|---|
| GPB7 | 摇杆 A | 低 |
| GPB6 | 摇杆 B | 低 |
| GPB5 | 摇杆 C（U5_JP=2-3） | 低 |
| GPB4 | 摇杆 D（U5_JP=2-3） | 低 |
| GPB3 | 摇杆 CENTER（U5_JP=2-3） | 低 |
| GPB2 | EC11 A 相 | — |
| GPB1 | EC11 B 相 | — |
| GPB0 | EC11 按键 R | 低 |

## LED 显示

| LED | 含义 |
|---|---|
| BG_LED1..5 | 摇杆 A/B/C/D/CENTER 按下时点亮 |
| BG_LED6..8 | EC11 正交计数低 3 位（二进制，0..7） |

EC11 按键 R 按下清零计数；每转过一格串口打印
`EC11 delta=±1 count=...`。摇杆 3 次采样（约 3 ms）一致才更新，
避免机械抖动刷屏；EC11 用原始采样解码，避免快速旋转丢步。

## 现象

```text
[Lab18] MCP23017 0x26: joystick + EC11 + BG LED (polling)
[Lab18] --- MCP23017 0x26 register audit ---
[Lab18] IODIRA   0x00 = 0x00
[Lab18] IODIRB   0x01 = 0xFF
[Lab18] GPPUA    0x0C = 0x00
[Lab18] GPPUB    0x0D = 0xFF
[Lab18] IOCON    0x0A = 0x44
[Lab18] OLATA    0x14 = 0xFF
[Lab18] OLATB    0x15 = 0xFF
[Lab18] BG LED self-test (GPA output path)
[Lab18] NOTE: U5_JP must be 2-3 (BG_EC2_KEY_SEL=GND)
[Lab18] LED1..LED5 = A/B/C/D/CENTER, LED6..LED8 = EC11 count[2:0], R = clear
[Lab18] joy pressed=0x80 | A=1 B=0 C=0 D=0 CEN=0
[Lab18] EC11 delta=+1 count=1 (0x00000001)
[Lab18] EC11 delta=+1 count=2 (0x00000002)
[Lab18] EC11 R pressed -> count cleared
[Lab18] status gpb=0xFF joy=0x00 ec=0 detents=0 leds=0x00
```

## 关键点

- GPA 与 GPB 方向必须分别设置；MCP23017 上电默认全输入，LED 需要
  先把 OLATA 预置 0xFF 再切输出，避免上电闪一下；
- 按键是"对地闭合"，所以**读到的 0 才是按下**，显示前要按位取反；
- 内部上拉只有 100 kΩ，长排线易受干扰；本板按键在板上，够用；
- EC11 是增量式编码器，必须按 (A,B) 状态跳变解码，不能只看 A 相；
- 轮询周期 1 ms：软件 I2C 单字节读约几十 µs，既能跟上手转速度，
  也不会占满 CPU。

## 构建

```bash
cd Exp/Lab18_MCP23017
make
```

Keil：`MDK-ARM/Lab18_MCP23017.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab18.py` 生成）。

## 依赖

- MCP23017 U6：0x26，PB8/PB7 软件 I2C；
- 5 向摇杆 SKRHABE010：GPB7..GPB3；
- EC11：GPB2..GPB0；
- BG_LED1..8：同一片 MCP23017 的 GPA0..GPA7；
- U5_JP = 2-3。
