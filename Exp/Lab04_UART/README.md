# Lab04 USART1 串口通信

USART1（PA9/PA10，115200 8N1）输出启动信息，回显 PC 发送的字符，
并用 BG_LED1（MCP23017 0x26 GPA0）指示收发活动。

## 构建

GCC：

```bash
cd Exp/Lab04_UART
make
```

产物在 `build/`（`.elf/.hex/.bin/.map`）。

Keil：

打开 `MDK-ARM/Lab04_UART.uvprojx`，Rebuild → Download；
产物在 `MDK-ARM/Objects/`。

## 现象

- 串口输出 `[Lab04] USART1 115200 8N1`；
- 发送任意字符被回显并打印计数；
- 发送 `R` 清零计数；
- 每次收到字符 BG_LED1 翻转。
