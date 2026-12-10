# Lab24 USB Host：U 盘枚举与扇区级 FAT 解析（STM32 侧）

用 **底板 USB HS（USB3300-EZK，ULPI）主机口** 枚举 Mass Storage U 盘，
通过 MSC/BOT/SCSI 读扇区，并像 Lab19 一样**手工解析 FAT**（MBR/BPB/根目录）。
**只读**，不写用户 U 盘；不含 PC 端工具。

## 两种 USB 主机路径（编译期选择）

| 路径 | 宏（`App/usbh_conf.h`） | 说明 |
|---|---|---|
| **HS（默认，已验收）** | `LAB24_USE_HS_ULPI 1` | 底板 USB3300-EZK ULPI，480 Mbps；实测 60 MHz CLKOUT、MSC/FAT32 根目录通过 |
| FS（可选） | `LAB24_USE_HS_ULPI 0` | PA11/PA12 内嵌 PHY；同端口低速键盘/鼠标正常，但两只全速 U 盘均 `XACTERR`，判为全速信号/供电硬件问题，暂不用 |

HS 预期启动输出：

```text
[Lab24] USB Host HS + Mass Storage (U-disk)
[Lab24] ULPI CLK probe: 659672 edges/10ms = 65967 kHz (PHY running)
[Lab24] GUSBCFG=0x20101410 ULPIEVBUSD=1
[Lab24] HPRT0=0x00001000 PPWR=1 PCST=0
[Lab24] USB device connected
[USBH] MSC class started.
[Lab24] U-disk ready
[Lab24] capacity: ... blocks x 512 B = ... MB
[Lab24] MBR: partition 1 type=0x0C start LBA=...
[Lab24] BPB: 512 B/sector, ... sec/cluster, reserved=..., FATs=2 ...
[Lab24] root directory:
```

> **U 盘必须是 FAT32**：NTFS/exFAT 会打印
> `volume is NTFS/exFAT, not FAT32`（本实验只解析 FAT32）。

## 关键配置

| 项 | 值（默认 HS） |
|---|---|
| USB | OTG_HS + USB3300 ULPI（D0–D3=PA3/PB0/PB1/PB10，D4–D7=PB11/PB12/PB13/PB5，CLK/STP/DIR/NXT=PA5/PC0/PI11/PH4） |
| 48 MHz | PLL3Q：25/5 × 96/10 = **48 MHz**（`RCC_USBCLKSOURCE_PLL3`） |
| 协议栈 | `Libraries/STM32_USB_Host_Library`（Core + MSC），`usbh_conf.c` 做 HCD 适配 |
| 分配器 | 8 KB 静态池（**8 字节对齐**；Keil 启动堆只有 2 KB，避免 `malloc` 失败） |
| 中断 | `OTG_HS_IRQn`，SOF 1 kHz 驱动 `USBH_LL_IncTimer` |
| 文件系统 | 手工解析 FAT32（MBR → BPB → 根目录），不链接 FatFS |

> **FS 可选路径**：置 `LAB24_USE_HS_ULPI 0` 使用 OTG_FS 内嵌 PHY
> （PA11/PA12）。同端口低速键盘/鼠标正常，但全速 U 盘实测
> `XACTERR`，判为全速信号/供电硬件问题，暂不作为验收路径。

## 实验流程

1. 初始化 USB3300 ULPI（OTG_HS）与 PLL3Q 48 MHz，注册 MSC 类；
2. 主循环每 5 ms 调 `USBH_Process()` 推进枚举；
3. 设备连接后打印 vendor/product/revision 与容量（blocks × block size）；
4. 读扇区 0 → MBR 分区表 → 引导扇区 BPB；
5. 按 FAT 链遍历根目录，打印 8.3 名称/属性/大小；
6. 每 5 s 打印一次 host 状态。

## 现象

```text
[Lab24] USB Host FS + Mass Storage (U-disk)
[Lab24] USB clock: PLL3Q 48 MHz, FS embedded PHY
[Lab24] waiting for U-disk (plug into the USB-A port)
[Lab24] USB device connected
[Lab24] MSC class active
[Lab24] U-disk ready
[Lab24] MSC: vendor=SanDisk  product=Ultra           rev=1.00
[Lab24] capacity: 15138816 blocks x 512 B = 7392 MB
[Lab24] MBR: partition 1 type=0x0C start LBA=8192
[Lab24] BPB: 512 B/sector, 8 sec/cluster (4096 B), reserved=32, FATs=2 x 7800 sec, root=2
[Lab24] fs  : FAT32   , data starts at LBA 23832
[Lab24] root directory:
[Lab24]  DIR  SYSTEM~1  size=0 cluster=...
[Lab24]  FILE README.TXT size=... cluster=...
```

未插盘时只打印 `host=enum ready=0`；插拔会重新枚举。

## 说明与限制

- 只做 **STM32 侧**：USB Host 库、MSC 类、FAT 解析都在本实验内；
- **只读**：不提供写盘/格式化功能，避免损坏用户数据；
- 仅处理 **FAT32** 根目录；FAT12/16 会提示不支持；
- 枚举失败常见原因（FS）：U 盘 VBUS 未到 5 V（核心板口不供电）、D+/D- 接反、
  48 MHz 未就绪；
- 长文件名（LFN）条目被跳过，只显示 8.3 短名；
- 与其它实验无引脚冲突（PA11/PA12 仅本实验使用）。

## 2026-12-01 FS 主机修复记录

- USBH 枚举日志接到串口（`USBH_UsrLog`），并在状态行打印
  `gstate/enum/ctl/ctl_err/speed/HPRT0/URB`；
- 在 `USBH_Init` 前预置 `FHMOD + GCCFG.PWRDWN`（同 Lab25），保证
  HAL 的 `USB_CoreReset()` 在 PHY 已上电、主机模式已选时完成；
- U 盘在端口复位后需要恢复时间：`USBH_LL_ResetPort` 结束后延时 20 ms；
- `usbh_ctlreq.c` 的 `CTRL_SETUP_WAIT` 原来只等 `URB_DONE`，U 盘对首个
  SETUP 回 NAK（`URB_NOTREADY`）时会永久卡死；现改为**重发 SETUP**
  （上限 50 次，超过转 `CTRL_ERROR`）；
- 主机 `TRDT` 显式设置（HCD 不写该字段，复位值 1 对全速太短），
  5 和 9 都试过。

**结论（2026-12-01）**：两只 U 盘均为全速（`speed=1`、`PSPD=1`），
`HCFG=0x201`（48 MHz）、`HFIR=48000` 正确，但 SETUP 仍持续
`XACTERR`（`hc0st=6`、`hc0err` 增长）；同一端口上低速键盘/鼠标
（`PSPD=2`）枚举正常。因此软件侧（预置、复位延时、SETUP 重试、
TRDT）已到位，剩余问题指向**全速信号通路/供电/转接头接触**，
需换 OTG 头、自供电 HUB 或另一只低速兼容 U 盘交叉验证。

## 构建

```bash
cd Exp/Lab24_USB_Host
make
```

Keil：`MDK-ARM/Lab24_USB_Host.uvprojx`（gnu11）；CubeIDE：`STM32CubeIDE`
（`python Exp/ci/scaffold_lab24.py` 生成）。
