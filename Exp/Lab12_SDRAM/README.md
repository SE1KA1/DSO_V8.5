# Lab12 SDRAM：FMC 读写与带宽

板载 W9825G6KH-6I（256 Mbit = 32 MB，16 位）挂在 FMC bank 1，
映射到 **0xC0000000**。本实验完成控制器初始化、四项自检和带宽测量。

## 硬件与关键参数

| 项 | 值 |
|---|---|
| 器件 | W9825G6KH-6I，32 MB，16-bit |
| 地址 | 0xC0000000（FMC_SDRAM_BANK1 / SDNE0） |
| 组织 | 13 行 × 9 列 × 4 bank = 8192×512×4 单元 |
| SDCLK | HCLK(200 MHz) / 2 = **100 MHz** |
| CAS | 3 |
| 刷新 | 每 761 个 SDCLK 一次（64 ms / 8192 行，含开销） |

FMC 引脚：`D0–D15`、`A0–A12`、`BA0/1`、`SDNWE`(PH5)、`SDNE0`(PH3)、
`SDCKE0`(PH2)、`SDCLK`(PG8)、`SDNRAS`(PF11)、`SDNCAS`(PG15)。

> **与 Lab03/06 的关系**：XO2 的 FMC16 用 NE1=PC7，与本实验的
> SDNE0=PH3 是不同片选，可共存；但两者共享 D0–D15 与地址线，
> 本实验不初始化 XO2，XO2 侧保持不动。

## 过桥板必须隔离（实测）

过桥板上的 FPGA 也挂在 **FMC_DB[15:0]** 上，不做隔离就会和 SDRAM 抢总线。
实测同一块板、同一固件：

| 条件 | 结果 |
|---|---|
| 插着过桥板、未隔离 | 数据总线 2 组模式错、地址窗口 1628 错、全片 5 418 197 错、保持 711 错 |
| 取下过桥板 | 四项全 PASS（写 881 ms/36 MB/s、读 1185 ms/27 MB/s） |
| 插着过桥板 + `EXP_FpgaBusIsolate()` | 仍然错（全片 5 447 442） |

进一步用诊断把原因定位到了**时序余量**，不是数据线争用：

```text
[Lab12]  SDCLK=100M <各种引脚组合>  err=0/1024 zero=0x0000 ones=0xFFFF
[Lab12] diag decay: 1ms=125 10ms=126 100ms=124 1s=130 3s=129 (of 256)
[Lab12] data bus errors=2 first want=0x01234567 got=0x01230527
```

- 恒值模式（0x00/0xFF/0xAA/0x55）1024 次访问全对 → 数据线没有被人驱动；
- 错误在写入 1 ms 后就已出现、到 3 s 不再增长 → **不是刷新、不是衰减**；
- 只有"每个字都不同"的模式才错，且丢的都是 1→0 的个别位
  （want/got 只差 bit6/bit14）→ 典型的**建立/保持余量不足**：
  桥板带来的容性负载使边沿变慢，恒值时总线不翻转所以看不出来。

因此 Lab12 增加**时序扫描**（`LAB12_TIMING_SCAN`）：用"每字都翻转"的走查
模式，分别试 100 MHz / 67 MHz 与基础/加 1 个 SDCLK 周期的时序余量，
取第一种 0 错的组合。另有 `LAB12_ISOLATION_SCAN` 的引脚组合扫描
（结果证明与本问题无关，保留作为排查工具）。

**2026-11-20 实测结论**：

```text
[Lab12]  100M base    walk_err=106/256
[Lab12]   67M base    walk_err=  0/256
[Lab12]  100M +1cy    walk_err=106/256
[Lab12]   67M +1cy    walk_err=  0/256
[Lab12] config:  67M base (walk_err=0)
[Lab12] full 32 MB: errors=0 write=839 ms (38 MB/s) read=1522 ms (21 MB/s)
```

- **插着扩展板：只能跑 67 MHz（HCLK/3）**；
- `+1cy` 在 100 MHz 下无改善 ⇒ 不是内部 tRCD/tRP 参数，而是总线边沿速率；
- 拔掉扩展板时 100 MHz 也全对（写 881 ms/36 MB/s、读 1185 ms/27 MB/s）。
扫描会自动选到能跑通的组合，两种装配状态都不用手改代码。

代码在任何 FMC 访问之前调用 `EXP_FpgaBusIsolate()`（公共 BSP）：

```text
PC6  (nCONFIG)  LOW  -> FPGA 保持配置复位
PE3             LOW
PH6 / PH7       LOW
PH8 (Cloud_EN)  HIGH -> SN74LVC257 隔离 FMC_DB[15:0]
PC10..PC12      input + pull-up -> 静默 RISC-V JTAG
```

这正是 DSO 固件 `User/bsp/bsp.c: System_Init` 里验证过的序列。

## 构建

```bash
cd Exp/Lab12_SDRAM
make
```

Keil：`MDK-ARM/Lab12_SDRAM.uvprojx`；CubeIDE：`STM32CubeIDE` 工程。

## 自检顺序

1. **数据总线**：0x00000000 / 0xFFFFFFFF / 0x55555555 / 0xAAAAAAAA /
   0x01234567 / 0x89ABCDEF / 0x5A5A5A5A / 0xA5A5A5A5 八个模式；
2. **地址总线**：在 0 / 8 / 16 / 24 / 31 MB 五个 64 KB 窗口里，
   每个字写入"自己的地址"，回读比对 → 暴露短路、开路、地址混叠；
3. **全片 32 MB**：写入 `i`、回读 `i`，统计错误数并计时，
   给出写/读带宽（MB/s）；
4. **保持（刷新）**：写 1024 个字，等 3 s 再读，验证刷新正常。

## 现象

```text
[Lab12] external SDRAM W9825G6KH 32 MB @0xC0000000
[Lab12] FMC bank1, 16-bit, 13 row x 9 col x 4 bank, SDCLK 100 MHz
[Lab12] MPU: 0xC0000000 32 MB non-cacheable, D-Cache stays off
[Lab12] extension FPGA isolated (PC6 low, PH8 high)
[Lab12] init done (CLK_ENABLE/PALL/8xREF/MODE/refresh=761)
[Lab12] isolation scan: 4 patterns x 256 words on D0-D15
...
[Lab12] timing scan: walking pattern, 256 words
[Lab12]  100M base    walk_err=106/256
[Lab12]   67M base    walk_err=  0/256
[Lab12] config:  67M base (walk_err=0)
[Lab12] diag SDCR=... SDTR=... SDRTR=... SDSR=...
[Lab12] diag alias: 11111111 22222222 33333333 44444444
[Lab12] diag 32-addr walk: err=0/32
[Lab12] diag decay: 1ms=0 10ms=0 100ms=0 1s=0 3s=0 (of 256)
[Lab12] data bus : PASS (8 patterns)
[Lab12] address  : PASS (5 x 64 KB windows)
[Lab12] full 32 MB test running...
[Lab12] full 32 MB: errors=0 write=839 ms (38 MB/s) read=1522 ms (21 MB/s)
[Lab12] refresh 3 s: PASS
[Lab12] done
```

带宽为 CPU 逐字访问 32 MB 的结果。截图上表数据来自**插着扩展板、67 MHz**
的配置；拔掉扩展板时扫到 100 MHz（写 881 ms/36 MB/s、读 1185 ms/27 MB/s）。
理论上限：100 MHz × 2 B = 200 MB/s，逐字访问只有 13–18%，Lab13 用 DMA 对比。

## 说明

- **D-Cache 不打开**，且 0xC0000000 的 32 MB 在 MPU 里设为
  non-cacheable / non-bufferable：否则"写进去再读回来"可能命中缓存，
  测不出真实的地址/数据线故障。Lab13 会演示打开缓存后必须做的
  clean/invalidate；
- 带宽为 CPU 逐字访问的结果，不等同于 DMA 突发带宽（Lab13 对比）；
- 若全片测试报错，先看打印的首个错误地址：集中在低地址多为时序问题，
  高位地址错多为地址线/片选；再逐项降频（把 `SDClockPeriod` 改成
  `FMC_SDRAM_CLOCK_PERIOD_3`）判断是否为时序余量不足。
