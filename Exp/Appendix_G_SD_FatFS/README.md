# 附录 G：SD 卡 / FAT32 工具（3.2" UI & PC Qt UI）

在 Lab15 的 3.2" RGB/LTDC 与字库基础上，加入 Lab19 的 **SDMMC1 4 位**
SD 卡访问与手工 FAT32 解析，做成一个可交互的卡片工具，并通过 USART1
提供命令协议，PC 端用 PySide6 做目录/文件/扇区操作界面。

## 功能

- 启动时初始化 SD（识别 400 kHz → 数据 25 MHz、4 位总线），打印
  CID/CSD、容量、MBR/BPB；
- 手工解析 FAT32（不链接 FatFs，保持 Lab19 的教学路径）：
  根目录链、8.3 目录项、FAT 链；
- LCD 显示：卡容量/总线、文件系统、LBA/偏移/长度、最近操作、结果；
- 串口命令（一行一条）：

| 命令 | 说明 |
|---|---|
| `S` | 状态：块数/容量/总线/FAT32 簇大小/root/data LBA |
| `L` | 列根目录：`SD dir name=... size=... cluster=... attr=...` |
| `C <name> [max]` | 按 8.3 名读文件，hex 输出，默认/上限 1024 B |
| `R <lba>` | 读一个 512 B 扇区，hex 输出 |
| `W <lba> <off> <hex>` | 读出扇区→改指定偏移→写回（单扇区） |
| `V <lba> <off> <hex>` | 校验扇区中指定偏移的字节 |
| `T [blocks]` | 顺序读吞吐测试（默认 256 块，8 块/次多块读，每 64 块打印进度） |

- 吞吐测试输出 `SD ok cmd=speed blocks=... good=... ms=... kbps=...`；
- LBA 可写十进制（如 `R 8192`），也可写 `0x` 前缀的十六进制。

## 构建

Keil：`MDK-ARM/Appendix_G_SD_FatFS.uvprojx`（Target Flash，AC6）；
CubeIDE：导入 `STM32CubeIDE`（`make_env.bat` → make）；
GCC：`make`。

## PC 端（PySide6）

```bat
cd Exp\Appendix_G_SD_FatFS\pc
run.bat COM5
```

界面提供 LBA/偏移/长度/文件名/数据输入，以及
Status/List/Read File/Read Sector/Write/Verify/Speed 按钮；
目录项按行显示，文件与扇区数据以十六进制 dump 显示。

## 现象

```text
[Appendix G] SD card / FAT32 tool + 3.2" LCD + PC UI
[G] card initialised
[G] CID: mfr=0x03 oem=0x5344 name=SD32G rev=8.0 ...
[G] card: type=0x00000004 blocks=62333952 x 512 B = 30436 MB
[G] BPB: 512 B/sector, 64 sec/cluster (32768 B), reserved=32, FATs=2 x 8192 sec, root=2
[G] fs  : FAT32   , data starts at LBA 24576
> S
SD ok cmd=status blocks=62333952 size_mb=30436 bus=4-bit fat=FAT32 cluster=32768 root=2 data_lba=24576
> L
SD dir name=TEST.TXT size=13 cluster=5 attr=file
SD dir name=PHOTOS size=0 cluster=6 attr=dir
SD ok cmd=list entries=2
> C TEST.TXT 64
SD data name=TEST.TXT len=13 hex=48656C6C6F...
> R 8192
SD data lba=8192 len=512 hex=EB3C90...
> W 8192 16 00112233
SD ok cmd=write lba=8192 off=16 len=4
> V 8192 16 00112233
SD ok cmd=verify lba=8192 off=16 len=4 bad=0
> T 256
SD ok cmd=speed blocks=256 good=256 ms=...
```

## 注意

- **只处理 FAT32 + 8.3 短文件名**：长文件名（LFN）目录项被跳过，
  exFAT/NTFS 不识别，会给出 `nofat` 错误；`W` 仍可用；
- **`W` 直接改扇区**，可能破坏文件系统；请先备份卡，或只在测试卡上操作；
- 卡必须是 FAT32（大于 32 GB 的卡通常默认 exFAT，需要先格式化为 FAT32）；
- 读写吞吐受卡速、25 MHz 4 位总线和单块轮询影响，`T` 只作相对比较；
- 文件写入/创建/删除未实现：这需要 FAT 链与目录项分配，属于挑战任务
  （可移植 FatFs，或在 Lab19 解析基础上扩展）。
