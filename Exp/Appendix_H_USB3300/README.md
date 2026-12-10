# 附录 H：USB3300 高速主机工具（3.2" UI & PC Qt UI）

在 Lab15 的 3.2" RGB/LTDC 与字库基础上，复用 Lab24 已验证的
**OTG_HS + USB3300 ULPI（480 Mbps）** 主机栈，把 U 盘枚举、FAT32 解析
与扇区读取做成可交互工具，并通过 USART1 提供命令协议，PC 端用
PySide6 做状态/诊断/目录/扇区界面。

## 功能

- 启动时探测 ULPI 60 MHz 时钟、GSNPSID、GUSBCFG/HPRT0，并处理
  CSRST 卡死的手动复位兜底；
- 枚举 Mass Storage U 盘：INQUIRY（厂商/型号/版本）、容量；
- 手工解析 MBR/BPB/根目录（FAT32，与 Lab19/Lab24 相同路径，只读）；
- LCD 显示：PHY 时钟、主机状态、设备型号、容量、最近操作；
- 串口命令（一行一条）：

| 命令 | 说明 |
|---|---|
| `S` | 状态：主机状态、ready、速度、块数/容量、GSNPSID、ULPI kHz |
| `P` | PHY/控制器诊断：GSNPSID/GUSBCFG/HPRT0/GRSTCTL/CMOD |
| `D` | 设备信息：INQUIRY + 容量 |
| `M` | 重新解析 MBR/BPB，输出分区/FAT/数据区 LBA |
| `L` | 列根目录：`USB dir name=... size=... cluster=... attr=...` |
| `R <lba>` | 读一个 512 B 扇区，hex 输出 |
| `T [blocks]` | 顺序读吞吐测试（默认 256 块，每 32 块打印进度） |

- LBA 支持十进制或 `0x` 十六进制；所有操作只读，不写 U 盘。

## 构建

Keil：`MDK-ARM/Appendix_H_USB3300.uvprojx`（Target Flash，AC6）；
CubeIDE：导入 `STM32CubeIDE`（`make_env.bat` → make）；
GCC：`make`。

## PC 端（PySide6）

```bat
cd Exp\Appendix_H_USB3300\pc
run.bat COM5
```

界面提供 LBA/块数输入，以及 Status/PHY/Device/MBR/List/Read Sector/Speed
按钮；扇区数据以十六进制 dump 显示，目录项按行显示。

## 现象

```text
[Appendix H] USB3300 HS host tool + 3.2" LCD + PC UI
[H] SDRAM ready, SDCLK=100 MHz, walk_err=0/256
[H] GSNPSID=0x... (0/0xFFFFFFFF = core not clocked)
[H] ULPI CLK probe: 600000 edges/10ms = 60000 kHz (PHY running)
[USBH] ...
[H] GUSBCFG=0x... HPRT0=0x...
[H] U-disk ready
USB dev vendor=... product=... blocks=... size_mb=...
[H] MBR: partition 1 type=0x0C start LBA=...
[H] BPB: 512 B/sector, ... sec/cluster ...
> S
USB ok cmd=status state=CLASS ready=1 speed=0 blocks=... size_mb=... gsnpsid=0x... ulpi_khz=60000
> L
USB dir name=TEST.TXT size=13 cluster=5 attr=file
USB ok cmd=list entries=1
> R 0
USB data lba=0 len=512 hex=...
> T 256
USB speed progress=1/256
...
USB ok cmd=speed blocks=256 good=256 ms=... kbps=...
```

## 注意

- 需要底板 **USB HS（USB3300-EZK）** 口与外部 VBUS（MIC2025 使能）；
  PHY 的 60 MHz 必须正常，`P` 会给出 `ulpi_khz`；
- U 盘必须为 **FAT32**；NTFS/exFAT 时 `M/L` 返回错误，但 `R/T` 仍可读扇区；
- 只解析 8.3 短文件名，长文件名目录项被跳过；
- 12-01/12-03 的调试结论仍适用：USB OTG 口接触不良会造成枚举卡住，
  插紧后再上电；
- 与 Lab24 相同，`USBH_LL_ResetPort` 后的 100 ms 恢复延时不可省略。
