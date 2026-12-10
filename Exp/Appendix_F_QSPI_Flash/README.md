# 附录 F：QSPI Flash 工具（3.2" UI & PC Qt UI）

在 Lab15 的 3.2" RGB/LTDC 与字库基础上，加入 Lab16 的 **W25Q256JVEIQ**
（32 MB QSPI NOR，QSPI_BK1，PB6/PB2/PF8/PF9/PF7/PF6）读写工具，并通过
USART1 提供命令协议，PC 端用 PySide6 做读写/擦除/校验界面。

## 功能

- 启动时探测 JEDEC ID、SR1/SR2、QE，并进入 **4 字节地址模式**，
  整片 32 MB 均可寻址；
- LCD 显示：地址、长度、最近操作、结果、启动计数、器件 ID/状态；
- 串口命令（一行一条，十六进制地址、十进制长度、十六进制数据）：

| 命令 | 说明 |
|---|---|
| `S` | 状态：JEDEC/容量/页/扇区/SR1/SR2/QE/地址模式 |
| `R <addr> <len>` | 读，返回 `FLASH data addr=... hex=...`（单次 ≤256 B） |
| `W <addr> <hexbytes>` | 写：先擦除覆盖的 4 KB 扇区，再按 256 B 页编程 |
| `E <addr> <len>` | 扇区擦除（单次 ≤1 MB） |
| `V <addr> <len> <hexbytes>` | 校验，返回 `bad=N` |
| `Q <addr> <len>` | 四线读（0x6C，需 QE=1），用于对照单线读 |

- 启动计数保存在**最后一个 4 KB 扇区**（0x01FFF000），掉电保持；
  每次上电会擦写该扇区，注意 NOR 写寿命。

## 构建

Keil：`MDK-ARM/Appendix_F_QSPI_Flash.uvprojx`（Target Flash，AC6）；
CubeIDE：导入 `STM32CubeIDE`（`make_env.bat` → make）；
GCC：`make`。

## PC 端（PySide6）

```bat
cd Exp\Appendix_F_QSPI_Flash\pc
run.bat COM5
```

界面提供地址/长度/数据输入，以及 Status/Read/Write/Erase/Verify/Quad Read
按钮；读回数据显示十六进制 dump。串口 115200，与固件 `EXP_UART_BAUD` 一致。

## 现象

```text
[Appendix F] W25Q256 32 MB QSPI flash tool + 3.2" LCD + PC UI
[F] trying QSPI map PB2/PB6/PF6-9 (schematic)
[F]   ID = EF 40 19
[F] QSPI map PB2/PB6/PF6-9 (schematic), ID EF 40 19
[F] Winbond W25Q256 detected, 32 MB, page 256, sector 4 KB
[F] SR1=0x00 SR2=0x02 (QE=1)
[F] boot counter=5 (last 4 KB sector)
> S
FLASH ok cmd=status jedec=EF4019 size=33554432 page=256 sector=4096 sr1=0x00 sr2=0x02 qe=1 addr=4byte
> W 0x00010000 00112233
FLASH ok cmd=write addr=0x00010000 len=4 sectors=1
> R 0x00010000 4
FLASH data addr=0x00010000 len=4 hex=00112233
> V 0x00010000 4 00112233
FLASH ok cmd=verify addr=0x00010000 len=4 bad=0
> E 0x00010000 4
FLASH ok cmd=erase addr=0x00010000 len=4 sectors=1
> R 0x00010000 4
FLASH data addr=0x00010000 len=4 hex=FFFFFFFF
```

## 注意

- **NOR 不能覆盖写**：`W` 会先擦除覆盖到的整个 4 KB 扇区，扇区内其他
  数据会一起丢失；需要保留时请先读出、改写后再写回；
- 只有 0xFF 才能被编程成任意值，写 0 后再写 1 必须重新擦除；
- `E` 单次最多 1 MB（256 个扇区），整片擦除请分多次执行；
- QSPI 与 RGB 屏的厂商映射（PF10/PG6）冲突，本工具只探测
  PB2/PB6/PF6–9 与 PD11-13/PE2 两种 LCD 安全映射；
- 启动计数占用最后 4 KB 扇区，频繁复位会消耗该扇区寿命。
