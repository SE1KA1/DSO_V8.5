# Lab02 GPIO 输出：三灯图案

BG_LED1/BG_LED2/BG_LED3（MCP23017 U6 GPA0/GPA1/GPA2，I2C 0x26）
按预设图案轮流点亮，串口打印当前掩码。BG_LED 为低电平点亮。

## 构建

GCC：

```bash
cd Exp/Lab02_GPIO_Out
make
```

产物在 `build/`（`.elf/.hex/.bin/.map`）。

Keil：

打开 `MDK-ARM/Lab02_GPIO_Out.uvprojx`，Rebuild → Download；
产物在 `MDK-ARM/Objects/`。

## 现象

BG_LED 按 `01→02→04→02→03→06→05→07` 的掩码循环，每 250 ms 一步；
串口输出 `[Lab02] mask=0x..`。掩码 bit0/1/2 对应 BG_LED1/2/3。

## 硬件

- MCP23017 #1：0x26，PB8=SCL、PB7=SDA（4.7 kΩ 上拉）；
- BG_LED1~3：GPA0~GPA2 → 1 kΩ → DS1~DS3 → VCC3V3（低电平点亮）。
