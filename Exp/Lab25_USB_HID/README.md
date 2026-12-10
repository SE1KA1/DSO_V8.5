# Lab25 USB Host：HID 键盘 / 鼠标

用 **USB_OTG_FS 内嵌 PHY（PA11/PA12）** 做主机的 HID 实验：插 USB 键盘
或鼠标，枚举成功后打印按键/鼠标事件，并用 BG LED 做状态指示。

## 硬件前提

- 核心板 **USB_FS Type-C**（不是 USB_UART）经 OTG 转接头接键盘/鼠标；
- **USB_FS 与 USB_UART 共用同一 VBUS 轨**：USB_UART 接 PC 时 VBUS
  一直存在，外设无需额外供电；只在完全不接 USB_UART 时才需要
  外部 5 V 注入；
- 只支持**单一 HID 接口**的设备（纯键盘或纯鼠标）；带复合接口的
  无线接收器可能只识别其中一个功能（本实验用的 HID 库只挂一个 class）。

## 时钟与初始化

- USB 48 MHz：PLL3Q = 25 MHz / 5 × 96 / 10；
- `USBH_Init` → `USBH_RegisterClass(USBH_HID_CLASS)` → `USBH_Start`；
- 主循环 5 ms 调 `USBH_Process`，在 `HOST_CLASS` 状态轮询
  `USBH_HID_GetKeybdInfo()` / `USBH_HID_GetMouseInfo()`，返回 NULL
  表示没有新报文。

## 串口输出

```text
[Lab25] USB Host FS + HID keyboard/mouse
[Lab25] GSNPSID=0x4F54330A (OTG core id)
[Lab25] waiting for a keyboard/mouse (plug into the USB_FS port)
[Lab25] USB device connected
[Lab25] HID class active: KEYBOARD, poll=10 ms
[Lab25] kbd mod=00 keys=04 00 00 00 00 00 ascii=0x61 a
[Lab25] kbd mod=00 keys=00 00 00 00 00 00 ascii=0x00 .
[Lab25] Caps Lock -> ON
[Lab25] mouse dx=-3 dy=2 buttons=0x00
[Lab25] host=CLASS class=HID keys=36 mouse=12 mask=0x80
```

## LED 指示

| LED | 含义 |
|---|---|
| BG_LED1 | 有按键按下 |
| BG_LED2 | Caps Lock（本实验自己跟踪） |
| BG_LED3 | Shift 按下 |
| BG_LED4 | 鼠标按键按下 |
| BG_LED5..7 | 最后一次按键码的低 3 位 |
| BG_LED8 | 1 Hz 心跳 |

## 关键点

- 键盘用 **boot protocol**（HID 类驱动会发 SET_PROTOCOL），报文固定
  8 字节：1 字节修饰键 + 1 字节保留 + 6 字节按键码；
- 按键码 0x39 是 Caps Lock；本实验只跟踪"按下沿"翻转自己的状态，
  不依赖键盘 LED 回读；
- `USBH_HID_GetASCIICode()` 只解码 `keys[0]`，组合键/多键同时按下时
  只显示第一个；
- 鼠标 x/y 是相对位移，库内以 `uint8_t` 存放，打印时要转 `int8_t`；
- 鼠标移动报文频率高，只在 dx/dy/按键变化时打印，避免串口被刷满。

## HCD 状态诊断（2026-12-01）

上电/每 2 s 打印主机侧寄存器，用于区分"核配置错误"和"FS 口硬件通路"：

```text
[Lab25] RCC_CR=... PLL3RDY=0 D2CCIP2R=... USBSEL=3
[Lab25] after start hcd=1 cmod=1 fhmod=1 fdmod=0 GINTSTS=... GRSTCTL=80000000
        CSRST=0 AHBIDL=1 GOTGCTL=... ASVLD=1 BSVLD=0 GCCFG=... VBDEN=1 PWRDWN=1
[Lab25] after start HPRT0=... PCSTS=1 PCDET=0 PENA=0 PENCHNG=0 PRES=0
        PLSTS=3 PPWR=1 PSPD=1
[Lab25] force A-session: ASVLD was 1
```

`USBSEL=3` = HSI48（诊断构建）；`CSRST` 必须为 0，`cmod` 必须为 **1**
（DWC OTG 的 `CMOD`：1=主机模式，0=设备模式）。
若 `CSRST=1`，说明核软复位没有结束（PLL3Q 和 HSI48 两个版本都观察到
第一次复位卡住）。程序会自动发第二次 CSRST 脉冲并重新执行
`HAL_HCD_Init`，日志会多出：

```text
[Lab25] CSRST still set -> manual reset pulse
[Lab25] after manual reset ... CSRST=0 ...
[Lab25] after reinit ... cmod=1 ...
[Lab25] PWR_CR3=... USBREGEN=0 USB33RDY=1 USB33DEN=1
```

若 `USB33RDY=0`，说明 VDD33USB 没被检测到，PHY 不工作，复位也不会完成。

另外两处针对性实验：

1. **预置主机模式 + PHY 上电再复位**：HAL 的 FS 初始化顺序是"先
   `USB_CoreReset`、后置 `GCCFG.PWRDWN`"，本板复位时 PHY 尚在掉电，
   `CSRST` 清不掉。代码在 `USBH_Init` 前先写 `GUSBCFG.FHMOD` 和
   `GCCFG.PWRDWN`，让 HAL 的复位发生在 PHY 已上电、模式已选主机之后；
2. **HAL 之前的复位测试**：在 `USBH_Init` 之前先清 `PCGCCTL`、置
   `GCCFG.PWRDWN`，直接发一次 `CSRST` 并打印结果。若这次也清不掉，
   说明 48 MHz 根本没到 USB 核（与 HAL 顺序无关）；
3. **设备模式脉冲对照**：主机模式失败时临时切 `FDMOD` 再脉冲一次；
4. **`USB_DevInit` 对照**：如果设备模式脉冲也失败，再调用 Lab28 用的
   完整设备初始化，看核是否还能复位：
   - 设备初始化能复位、主机不能 → 主机侧硬件通路（会话/CC）问题；
   - 两者都不能复位 → 核/时钟层面的硬件问题，软件无法绕过。

判读表：

| 字段 | 正常 | 异常含义 |
|---|---|---|
| `CSRST` | 0 | 1=核软复位未完成；首次复位可能卡住，代码会补一次脉冲 |
| `cmod` | **1** | DWC 定义：1=主机模式，0=设备模式（与早期文档的猜测相反） |
| `fhmod` | 1 | 0=未强制主机模式 |
| `PPWR` | 1 | 0=端口未上电（`HAL_HCD_Start` 未执行/被覆盖） |
| `ASVLD` | 1 | 0=未见 A-session（VBUS 检测/CC/会话问题）；代码已强制覆盖后再看 |
| `PCSTS` | 插设备后 1 | 恒 0=没检测到 D+ 上拉：PA11/PA12 通路或 Type-C CC 问题 |
| `PSPD` | 1（全速） | 2=低速、0=高速（FS 口不应出现 0） |
| `PLSTS` | 3（空闲） | 0/1/2 表示 D+/D- 被拉低，结合 PCSTS 判断 |

插拔时还会打印 `HCD connect/disconnect callback`、`HCD port enabled/disabled`。
若 `cmod=1`、`fhmod=1`、`PPWR=1` 但插着设备 `PCSTS` 始终 0，
则问题在 PA11/PA12 到 Type-C 的硬件通路（含 CC 是否按主机侧配置），
与 Lab28 设备模式 `state=4` 同属 FS 口硬件问题。

## 2026-12-01 实测结论（已枚举成功）

- **关键修复**：在 `USBH_Init` 之前预置 `GUSBCFG.FHMOD` 和
  `GCCFG.PWRDWN`（先选主机模式、先给 PHY 上电），HAL 的
  `USB_CoreReset()` 才能完成；之后 `CSRST=0`、`PPWR=1`、`cmod=1`；
- 插 Lenovo USB 键盘实测通过：
  ```text
  [Lab25] HCD connect callback HPRT0=0x00041803
  [Lab25] LL_ResetPort enter ... / done ...
  [USBH] USB Device Attached
  [USBH] PID: 6018h  VID: 17efh
  [USBH] Manufacturer : Lenovo
  [USBH] Product : Lenovo USB Keyboard
  [USBH] Enumeration done.
  [USBH] KeyBoard device found!
  [USBH] HID class started.
  [Lab25] mon HPRT0=00041805 PCSTS=1 PENA=1 PSPD=2 PLSTS=2
  ```
- `PSPD=2` 表示低速设备（该键盘本身就是低速），`PCSTS=1/PENA=1` 正常；
- `USBH_UsrLog` 已接到串口，插设备后可直接看到枚举进度；
- 未修复前的 `CSRST=1` 是 HAL"先复位、后给 PHY 上电"的顺序造成的，
  不是时钟源问题（HSI48/PLL3Q 都一样）。
- 键盘按键已验证：`kbd mod=00 keys=04 00 00 00 00 00 ascii=0x61 a`；
  `HID class active` 之前显示 `UNKNOWN` 是回调时机早于
  `gState=HOST_CLASS`，已改为直接读接口协议。

## 厂商库修正（HID 键盘报告长度）

`Libraries/STM32_USB_Host_Library/Class/HID/Src/usbh_hid_keybd.c` 原代码：

```c
if (HID_Handle->length > (sizeof(keybd_report_data) / sizeof(uint32_t))) {
    HID_Handle->length = sizeof(keybd_report_data) / sizeof(uint32_t);
}
```

`keybd_report_data` 是 2 个 `uint32_t`（8 字节），除法得到 **2**，把键盘
报告长度截成 2 字节；`GET_REPORT` 只要 2 字节，HID 状态机一直停在
`HID_INIT`，按键事件永远不上来。已改为按字节比较：

```c
if (HID_Handle->length > sizeof(keybd_report_data)) {
    HID_Handle->length = sizeof(keybd_report_data);   /* 8 */
}
```

（该库文件为公共库，只有 HID 类使用，不影响其他实验。）

### 厂商库修正（GET_REPORT 不支持时卡死）

`usbh_hid.c` 的 `HID_IDLE` 原来只在 `GET_REPORT` 返回 `USBH_OK` 时才进入
`HID_SYNC`；而不少 HID 设备（实测 PixArt USB Optical Mouse）会 **STALL**
这个控制请求，状态机就永远停在 `HID_INIT`，中断 IN 一次都不发。现改为：

```c
if (report_status == USBH_OK) {
    fifo_write(...); HID_Handle->state = HID_SYNC;
} else if (report_status != USBH_BUSY) {
    HID_Handle->state = HID_SYNC;   /* 无预读能力，直接进入中断轮询 */
}
```

### 厂商库修正（SET_IDLE / SET_PROTOCOL STALL）

`usbh_hid.c` 的类请求状态机原来只在 `USBH_OK` 时前进；实测第二只
鼠标（Lenovo/Logitech，PID 6019）对 `SET_PROTOCOL` 回 STALL，导致
`gState` 停在 `HOST_CLASS_REQUEST`，永远到不了 `HOST_CLASS`。现改为
**任何非 `USBH_BUSY` 的结果都继续**（含 `USBH_NOT_SUPPORTED`/`FAIL`），
保证设备仍能进入中断轮询。

## 调试日志开关

上板稳定后，寄存器级日志默认关闭，避免刷屏：

| 宏 | 默认 | 内容 |
|---|---|---|
| `LAB25_VERBOSE` | 0 | 每 2 s 的 `hcd_dump`、`st/hid/ctl/hc2/ep`、`hc2chg`、键盘 GET_REPORT 探针 |
| `LAB25_MOUSE_DIAG` | 1 | 鼠标专用：每 2 s `mouse st/len/fifo/urb/evt` |

正常课堂运行只需保留每 5 s 的
`[Lab25] host=... class=... keys=... mouse=...` 状态行。

> **OTG 接触问题（2026-12-01 实测）**：Type-C 与 OTG 转接头接触不良会
> 随机卡在 `HOST_ENUMERATION` 或收不到报文，用手加力抵住后键盘验收
> 通过。排查时先确保插头完全插到底、不松动。

## 构建

```bash
cd Exp/Lab25_USB_HID
make
```

Keil：`MDK-ARM/Lab25_USB_HID.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab25.py` 生成）。

## 依赖

- USB Host 库：Core + Class/HID（keybd/mouse/parser）；
- HAL：`stm32h7xx_hal_hcd.c`、`stm32h7xx_ll_usb.c`；
- VBUS：与 USB_UART 共用，接 PC 即存在（无需额外 5 V）；
- 注意：Lab24 的 FS 主机枚举尚未在板上验收，本实验同样依赖该通路。
