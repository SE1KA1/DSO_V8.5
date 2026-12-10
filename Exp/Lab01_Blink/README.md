# Lab01 BG_LED 闪烁

BG_LED1（DS1，MCP23017 U6 GPA0，I2C 地址 0x26）500 ms 翻转；
USART1 115200 输出启动信息。BG_LED 为低电平点亮。

## 构建

```bash
cd Exp/Lab01_Blink
make
```

GCC 产物在 `build/`。Keil/CubeIDE 工程生成步骤见
`Exp/Doc/00_实验环境与双IDE使用.md`。

## 现象

- BG_LED1（底板 DS1）以 1 Hz 闪烁（亮 500 ms / 灭 500 ms）；
- 串口输出 `[Lab01] BG_LED1 blink via MCP23017, 500 ms`；
- 随后输出 `[Lab01] MCP23017 @0x26: OK`（若为 FAIL，检查 PB8/PB7 和底板供电）。

## 硬件连接

- MCP23017 #1：7 位地址 0x26，A2A1A0=110；
- I2C：PB8=SCL、PB7=SDA，4.7 kΩ 外部上拉；
- BG_LED1：MCP23017 GPA0 → 1 kΩ → DS1 → VCC3V3（低电平点亮）。

## 文件

- `App/main.c`：HAL 初始化、时钟、BSP、主循环；
- `Doc/实验指导.md`：完整教程；
- `Exp/Common/Src/bsp_led.c`：BG_LED 驱动（封装 MCP23017）；
- `Exp/Common/Src/mcp23017.c`：MCP23017 0x26 驱动；
- `Exp/Common/Src/bsp_i2c_soft.c`：PB8/PB7 软件 I2C。
