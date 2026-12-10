# Lab28 USB FS CDC：设备枚举测试（验证核心板 FS 口）

让 STM32H743 以 **USB FS CDC ACM 设备**身份枚举到 PC，PC 上出现一个虚拟
COM 口；在串口终端输入的字符会被回显。**PC 作为主机提供 5 V VBUS**，所以
这个测试不需要 Lab24 FS Host 所需的外部 5 V，专门用来验证：

- 核心板 USB_FS 的 Type-C 口与 PA11/PA12 数据通路；
- USB FS 内嵌 PHY 与 48 MHz 时钟；
- 设备栈（PCD + USBD + CDC 类）是否正常。

## 关键配置

| 项 | 值 |
|---|---|
| USB | OTG_FS 设备模式，PA11 DM / PA12 DP，内嵌 PHY |
| 48 MHz | PLL3Q：25/5 × 96/10 = 48 MHz（`RCC_USBCLKSOURCE_PLL3`） |
| 设备栈 | `Libraries/STM32_USB_Device_Library`（Core + CDC 类） |
| VID/PID | 0x0483 / 0x5740（ST 虚拟串口） |
| 端点 | EP0 控制；EP1 IN/OUT（CDC 数据） |
| 供电 | PC 通过 USB 提供 5 V VBUS |

## 实验流程

1. 配置 48 MHz 与 USB FS 设备；
2. `USBD_Init` → 注册 CDC 类 → 注册 CDC 接口 → `USBD_Start`；
3. PC 枚举后出现 COM 口，串口工具打开（115200 8N1）；
4. 输入任意字符，设备原样回显；
5. 串口日志打印 `enumerated` / `disconnected` 与 3 s 状态。

## 现象

```text
[Lab28] USB FS CDC ACM enumeration test
[Lab28] PA11/PA12, PC supplies VBUS; open the new COM port and type
[Lab28] waiting for enumeration (plug USB into PC)
[Lab28] enumerated: CDC configured (COM port should appear on the PC)
[Lab28] state=4 configured=1
```

PC 设备管理器出现 `USB 串行设备 (COMx)`；用串口助手打开后输入字符应回显。

## 说明与限制

- 本实验只验证**设备枚举与数据通路**，不涉及 Host/MSC；
- 若 PC 无 COM 口：检查 Type-C 线是否含数据线、驱动（Windows 10+ 自带 CDC）、
  PA11/PA12 焊接、48 MHz；
- `USBD_malloc` 使用 512 B 静态池，Keil 启动堆小也没问题；
- 与 Lab24 FS Host 使用同一组 PA11/PA12，二者不能同时运行。

## 构建

```bash
cd Exp/Lab28_USB_CDC
make
```

Keil：`MDK-ARM/Lab28_USB_CDC.uvprojx`；CubeIDE：`STM32CubeIDE`
（`python Exp/ci/scaffold_lab28.py` 生成）。
