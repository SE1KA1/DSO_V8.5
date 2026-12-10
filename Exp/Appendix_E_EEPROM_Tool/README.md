# 附录 E：I2C EEPROM 工具（3.2" UI & PC Qt UI）

在 Lab15 的 3.2" RGB/LTDC 与字库基础上，加入 Lab17 的 **AT24C128C**
（16 KB，0x50，PB8/PB7 软件 I2C）读写工具，并通过 USART1 提供一套
简单的命令协议，PC 端用 PySide6 做读写/擦除/校验界面。

## 功能

- LCD 显示：地址、长度、最近操作、结果、启动计数、器件信息；
- 串口命令（一行一条，十六进制地址、十进制长度、十六进制数据）：

| 命令 | 说明 |
|---|---|
| `S` | 状态：大小/页大小/启动计数 |
| `R <addr> <len>` | 读，返回 `EEPROM data addr=... hex=...` |
| `W <addr> <hexbytes>` | 写（自动按 64 字节页拆分） |
| `E <addr> <len>` | 擦除为 0xFF（按页） |
| `V <addr> <len> <hexbytes>` | 校验，返回 `bad=N` |

- 启动计数存于 0x0200，掉电保持；
- ACK 轮询等待 5–10 ms 内部写周期，不靠固定延时。

## 构建

Keil：`MDK-ARM/Appendix_E_EEPROM_Tool.uvprojx`（Target Flash，AC5）；
CubeIDE：`STM32CubeIDE`（`make_env.bat` → make）；
GCC：`make`。

> Keil 后处理若报 `CreateProcess failed` 是环境问题，手动复制
> `Objects/Appendix_E_EEPROM_Tool.hex` 即可。

## PC 端（PySide6）

```bat
cd Exp\Appendix_E_EEPROM_Tool\pc
run.bat COM5
```

界面提供地址/长度/数据输入，以及 Status/Read/Write/Erase/Verify 按钮；
读回数据显示十六进制 dump。串口 115200，与固件 `EXP_UART_BAUD` 一致。

## 现象

```text
[Appendix E] AT24C128C EEPROM tool + 3.2" LCD + PC UI
[E] EEPROM 0x50 ACK, 16 KB, page 64
[E] boot counter=3
> S
EEPROM ok cmd=status size=16384 page=64 counter=3
> W 0x0000 00112233
EEPROM ok cmd=write addr=0x0000 len=4
> R 0x0000 4
EEPROM data addr=0x0000 len=4 hex=00112233
```

## 注意

- EEPROM 与两片 MCP23017（0x26/0x27）共用 PB8/PB7 总线；
- 页写跨页会回卷，本工具已自动按页拆分；
- 擦除是写 0xFF，会产生写寿命消耗，避免频繁全片擦除。
