# Lab19 SD 卡与 FAT：扇区与目录解析

板载 TF 卡座走 **SDMMC1 4 位**：PC8–PC11 = D0–D3、PC12 = CK、PD2 = CMD
（AF12）。本实验不用文件系统库，而是**逐层手工解析卡上的结构**：

```text
CID/CSD → 扇区 0（MBR）→ 启动扇区（BPB）→ 根目录（FAT 链）
```

## 为什么不用 FatFS

把 `ff.c` 引进来只会看到"挂载成功/列出文件"；手工解析能让学生看清
文件系统就是**几个固定偏移的结构体 + 一条 FAT 链**。这也是本课
Lab19 的教学目标（目录、簇、链）。

## 实验流程

1. `HAL_SD_Init`（识别阶段 400 kHz，数据阶段 25 MHz 分频 4）；
2. 读 CID / CSD：厂商、OEM、产品名、序列号、生产日期、容量；
3. 读 LBA 0：有 `0x55AA` 且分区表非空 → 按 MBR 取分区起始 LBA，
   否则按"超级软盘"处理（0 号扇区就是启动扇区）；
4. 解析 BPB：每扇区字节、每簇扇区、保留扇区、FAT 个数/大小、
   根目录簇、文件系统类型字符串、数据区起始 LBA；
5. 遍历根目录：按 32 字节目录项解析 8.3 文件名、属性（VOL/DIR/FILE）、
   大小、起始簇；跨簇时读 FAT 取下一个簇。

## 现象

```text
[Lab19] SD card on SDMMC1 (PC8-12 D0-3/CK, PD2 CMD)
[Lab19] card initialised
[Lab19] CID: mfr=0x03 oem=0x5344 name=SD32G rev=8.0 sn=0x... date=2020-01-01
[Lab19] card: type=0x... blocks=... x 512 B = 30436 MB
[Lab19] bus: 4-bit, clock divider 4
[Lab19] MBR: partition 1 type=0x0C start LBA=8192
[Lab19] BPB: 512 B/sector, 64 sec/cluster (32768 B), reserved=32, FATs=2 x 8192 sec, root=2
[Lab19] fs  : FAT32   , data starts at LBA 24576
[Lab19] root directory:
[Lab19]  VOL  NO NAME
[Lab19]  FILE TEST.TXT  size=13 cluster=5
[Lab19]  DIR  PHOTOS  size=0 cluster=6
[Lab19] (end of directory)
[Lab19] done, LED heartbeat
```

## 关键点

- **卡类型决定地址单位**：SDSC 用字节地址，SDHC/SDXC 用块地址；
  `HAL_SD_ReadBlocks` 已封装，LBA 直接就是块号；
- **识别阶段必须降速**（HAL 固定用 0xFA 分频 ≈400 kHz），初始化完成
  后才切到 25/50 MHz；
- **MBR 不一定存在**：小卡常被格式化成"超级软盘"，0 号扇区直接是
  启动扇区，代码两种都处理；
- **只处理 FAT32**（`root_cluster != 0`）；FAT16 的根目录是固定区域，
  逻辑不同，留作选做；
- **exFAT / NTFS 不识别**，会打印签名缺失或 BPB 异常——这是预期行为。

## 构建

```bash
cd Exp/Lab19_SD_FatFS
make
```

Keil：`MDK-ARM/Lab19_SD_FatFS.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab19.py` 生成，脚本会补
`hal_sd.c / hal_sd_ex.c / ll_sdmmc.c`）。
