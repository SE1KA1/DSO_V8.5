# Lab16 QSPI Flash：W25Q256JVEIQ 读写

板载 **W25Q256JVEIQ（256 Mbit = 32 MB）** 挂在 QUADSPI_BK1。本实验完成
JEDEC ID 识别、扇区擦除、页编程、回读校验和四线（Quad）读取。

## 引脚（按原理图确认）

| 信号 | 引脚 | AF |
|---|---|---|
| CS# | **PB6** | AF10 |
| CLK | **PB2** | AF9 |
| DI / IO0 | **PF8** | AF10 |
| DO / IO1 | **PF9** | AF10 |
| WP# / IO2 | **PF7** | AF9 |
| HOLD#/RESET# / IO3 | **PF6** | AF9 |

这是一组**混排**：片选与时钟在 PB 口，四根数据线在 PF 口。仓库里原有的
两份映射（PB2/PB6 + PD11-13/PE2、PF10/PG6 + PF6-9）各对一半，所以早期
版本读到的 ID 都是 `FF FF FF`。

固件仍保留三组映射的探测（按上述顺序，读 JEDEC ID 判定），这样换板或
换版本时不必改代码；第 1 组就是本板确认可用的那一组。

## 实验流程

1. 探测映射并读 JEDEC ID（W25Q256 应为 `EF 40 19`）；
2. 读状态寄存器 SR1/SR2（含 QE 位）；
3. 擦除一个 4 KB 扇区（`0x00FFF000`，16 MB 以内最后一个扇区），
   校验读出全为 `0xFF`；
4. 页编程 256 字节（`0x5A + i`），回读校验；
5. 置 SR2 的 QE 位，用 `0x6B` 四线快速读再次校验。

> 擦除地址固定为 `0x00FFF000`。若这颗 Flash 里存着其它数据，请改
> `FLASH_SECTOR_ADDR` 宏。3 字节地址模式只能寻址低 16 MB，32 MB 全片
> 需要先发 `0xB7` 进入 4 字节地址模式（选做）。

## 现象

```text
[Lab16] W25Q256JVEIQ 32 MB QSPI NOR flash
[Lab16] trying map PB2/PB6/PF6-9 (schematic)
[Lab16]   ID = EF 40 19
[Lab16] mapping : PB2/PB6/PF6-9 (schematic)
[Lab16] JEDEC ID: EF 40 19 (Winbond)
[Lab16] SR1=0x00 SR2=0x02 (QE=1)
[Lab16] erase sector @0x0FFF000
[Lab16] erased check: PASS (0/32 not 0xFF)
[Lab16] program 256 bytes @0x0FFF000
[Lab16] program check: PASS (0/256 wrong)
[Lab16] quad read : PASS (SR2 QE=1, 0 wrong)
[Lab16] done, LED heartbeat
```

若第一组映射打印 `ID = 00 00 00`，会自动再试第二组；两组都无有效 ID 时
打印 `no usable QSPI mapping` 并停住。

## 关键点

- **FLASH 只有 6 根线**：CS#/CLK 在 PB 口、IO0–3 在 PF 口，别被"常见映射"
  带偏（本板实测两组常见映射都读 `FF FF FF`）；
- **写使能（0x06）必须在每次擦除/编程之前发**，并等 WEL 置位；
- 擦除/编程后轮询 SR1 的 BUSY 位，不要用固定延时；
- QSPI 时钟 = HCLK 200 MHz / (3+1) = **50 MHz**，`FlashSize = 24`
  对应 `2^(24+1) = 32 MB`；
- 四线读 `0x6B` 需要 8 个 dummy cycles，且先把 SR2 的 QE 质位置 1。

## 构建

```bash
cd Exp/Lab16_QSPI_Flash
make
```

Keil：`MDK-ARM/Lab16_QSPI_Flash.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab16.py` 生成）。
