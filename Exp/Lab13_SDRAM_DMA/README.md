# Lab13 DMA：SDRAM 大块读写与速度显示

在 SDRAM 内部搬运 1 MB，比较 **CPU 逐字拷贝** 与 **DMA1 内存到内存** 的
吞吐；再用 8 KB 块演示打开 D-Cache 后必须做的 clean / invalidate。

## 前置

- Lab12 的 SDRAM 初始化与 `walk_probe()`；
- 板载 W9825G6KH 32 MB @0xC0000000。

## 关键点

| 项 | 说明 |
|---|---|
| 时钟 | 先 100 MHz，用**走查模式**探测；有错自动降到 **67 MHz**（与 Lab12 一致：插着扩展板时 100 MHz 边沿余量不足） |
| CPU 拷贝 | `dst[i] = src[i]`，每次 2 次 SDRAM 访问 |
| DMA 拷贝 | `DMA1_Stream0`，`DMA_REQUEST_MEM2MEM`，32 位、普通模式、`HAL_DMA_Start` + `HAL_DMA_PollForTransfer` |
| 计时 | DWT CYCCNT（400 MHz），换算 µs 与 MB/s |
| Cache | 演示段把 0xC0000000 的 MPU 区临时改成 write-back 再打开 D-Cache |

## 现象（2026-11-20 实测）

```text
[Lab13] SDRAM block transfer: CPU vs DMA (1 MB)
[Lab13] extension FPGA isolated (PC6 low, PH8 high)
[Lab13] 118/256 errors at 100 MHz, retry at 67 MHz
[Lab13] SDRAM ready, SDCLK=67 MHz, walk_err=0/256
[Lab13] part B: CPU copy 1 MB (SDRAM -> SDRAM)
[Lab13]  CPU: 90829 us, 11 MB/s, err=0
[Lab13] part C: DMA copy 1 MB (DMA1 memory-to-memory)
[Lab13]  DMA: 87116 us, 11 MB/s, err=0
[Lab13] summary: CPU=11 MB/s DMA=11 MB/s (SDCLK=67 MHz)
[Lab13] part D: D-Cache ON, SDRAM region write-back
[Lab13]  no maintenance  dst_err=2048/2048  (expected: stale)
[Lab13]  clean+invalidate dst_err=0/2048  PASS
[Lab13] done
```

## 结论：这里 DMA 不比 CPU 快，为什么

两者都是 **11 MB/s**，因为瓶颈是**同一条 16 位 FMC 总线**，不是 CPU：

- 拷贝要"读一个字 + 写一个字"，总线必须反复切换方向，
  每次切换都有 turn-around 开销；
- Lab12 的纯写 38 MB/s、纯读 21 MB/s，一旦读写交替就掉到 11 MB/s，
  正好说明瓶颈在总线转向，而不是指令开销；
- DMA 的价值在这里是**释放 CPU**（可与其它任务并行），不是提高吞吐；
  要更高吞吐得减少转向（如按大块读、再大块写）或提高总线位宽/频率。

**实测提醒**：不要想当然写"DMA 一定更快"——在总线受限的系统里，
先测再下结论，这正是本实验要训练的判断。

## Cache 演示为什么要这样做

1. 8 KB 小于 32 KB D-Cache，CPU 写入 `SRC` 后数据仍**脏在缓存里**；
2. DMA 直接从 SDRAM 读，看不到缓存中的新值 → `DST` 是旧数据
   （`no maintenance` 必然失败，这是**预期**）；
3. 正确顺序：DMA 读之前 `SCB_CleanDCache_by_Addr(SRC)`，
   DMA 写之后、CPU 读之前 `SCB_InvalidateDCache_by_Addr(DST)`。

真实工程里 0xC0000000 通常直接配成 non-cacheable（Lab12/13 的主流程就是），
代价是放弃缓存加速；要两者兼得就必须严格遵守上面的 clean/invalidate 规则。

## 构建

```bash
cd Exp/Lab13_SDRAM_DMA
make
```

Keil：`MDK-ARM/Lab13_SDRAM_DMA.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab13.py` 生成）。
