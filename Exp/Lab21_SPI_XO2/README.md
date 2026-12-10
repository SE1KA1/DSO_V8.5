# Lab21 SPI 与 XO2 通信（STM32 侧）

用 **SPI4 主机**（PE2–PE6）验证 STM32 → XO2 FPGA 的串行链路：SPI 时序、
软件片选、中断线、命令/寄存器协议与回环校验。**不含 XO2 侧位流/工具链**；
XO2 侧实现同协议 SPI 从机后，本实验代码可直接读写其寄存器。

> ⚠️ **PE2–PE6 与 Lab22 的 FMC16 数据总线复用**：本实验与 Lab22 **二选一**，
> 不能同时初始化 FMC16 和 SPI4。

## 关键配置

| 项 | 值 |
|---|---|
| 实例 | SPI4（内核时钟 D2PCLK1 = APB1 100 MHz） |
| 引脚 | PE2 SCK / PE3 INT0（输入）/ PE4 NSS（GPIO）/ PE5 MISO / PE6 MOSI |
| 模式 | 主机、模式 0（CPOL=0, CPHA=1EDGE）、8 位、MSB first |
| 速率 | 100 MHz / 64 = **1.56 MHz**（跳线回环足够稳） |
| 片选 | 软件 NSS：PE4 低有效，每次事务前拉低、后拉高 |
| 中断 | PE3 输入上拉，读 XO2 的 INT0/READY（本实验只观测电平） |
| 协议 | `A5 cmd addr len data[len] crc8`（请求）/ `5A …`（应答），CRC-8 poly 0x07 |

## 验收口径（仅 STM32 侧）

本实验**不要求**数据回环：STM32 侧的验收以

1. `RX self-test: pull-up=PASS pull-down=PASS`（接收采样通路）；
2. 打印出正确的 16 字节 TX 帧与 CRC（`A5 02 10 02 12 34 DE` 等）；
3. 每秒计数器事务正常完成、无 timeout；

为准。PE5↔PE6 回环仅作为可选的加分项，XO2 SPI 从机也不在本实验范围。

## 实验流程

1. 打印引脚/模式信息，初始化 SPI4 与 GPIO；
2. **回环测试**：短接 PE5↔PE6，发 16 组固定图样（00/FF/55/AA/走位等），
   比较回读；统计 PASS/FAIL；
3. **寄存器协议演示**：
   - 写 `reg[0x10] = 0x1234`，打印完整 16 字节事务；
   - 读 `reg[0x10]`，若收到合法 `5A` 应答则解析，否则提示"回环/无从机"；
4. **持续计数器测试**：每秒发 1 字节递增序列并回读，打印 OK/BAD、INT0 电平、
   累计事务数。

## 现象（已短接 PE5↔PE6）

```text
[Lab21] SPI4 master -> XO2 link (STM32 side)
[Lab21] pins: PE2 SCK / PE3 INT0 / PE4 NSS / PE5 MISO / PE6 MOSI
[Lab21] mode 0, 8-bit, MSB first, 100MHz/64 = 1.56 MHz, NSS software
[Lab21] loopback test (fit a PE5<->PE6 jumper)
[Lab21] loopback: 1/16 PASS, 15 FAIL          ← 未接跳线，符合预期
[Lab21] hint: no echo -> check PE5<->PE6 jumper ...
[Lab21] register write/read demo (addr 0x10)
[Lab21]   TX write: A5 02 10 02 12 34 DE
[Lab21]   no valid response / no loopback
[Lab21]   TX read : A5 01 10 00 8D
[Lab21] no loopback -> RX pull-up/down self-test
[Lab21] RX self-test: pull-up=PASS pull-down=PASS
[Lab21] echo 00 -> 00 OK | jumper=OPEN | INT0=1 | xfer=21 ok=1 bad=0
...
```

不上跳线时，回读通常是 `00`/`FF`，串口会提示
`hint: no echo -> check PE5<->PE6 jumper, XO2 bitstream absent is expected`。

## 说明与限制

- **XO2 侧从机不在本实验范围**：需要 FPGA 同事实现“收 `A5` 帧 → 回 `5A` 帧”，
  本实验的时序/CRC/帧格式即为其接口约定；
- 回环测试必须**短接 PE5 与 PE6**（排针或 X2 IO 端），否则 MISO 悬空；
- **不接跳线的验证路径**（PE5/PE6 不方便短接时）：
  1. 回环失败后固件自动做 **RX 内部上拉/下拉自检**：MISO 上拉时应读 `0xFF`、
     下拉时应读 `0x00`，两项 PASS 即证明 SPI 接收采样通路正常；
  2. TX/SCK 用示波器或逻辑分析仪看波形（SCK 1.56 MHz、MOSI 帧 `A5…`）；
  3. 最终端到端验证留给 **XO2 SPI 从机**（把 `A5` 帧回成 `5A` 帧）。
  这样不需要在 PE5/PE6 之间加导线，也能覆盖 SPI 的接收与发送通路；
- 若板上 PE5/PE6 之间有串联电阻到 FPGA，需在**靠近 MCU 的排针**上短接；
- INT0（PE3）只做电平观测；XO2 拉低表示"有数据/就绪"，具体语义由 XO2 侧定义；
- 本实验不调用 `EXP_FpgaBusIsolate()`，也不初始化 FMC；
- 与 Lab22（FMC16）互斥：同一时刻只能启用一个。

## 构建

```bash
cd Exp/Lab21_SPI_XO2
make
```

Keil：`MDK-ARM/Lab21_SPI_XO2.uvprojx`；CubeIDE：`STM32CubeIDE`
（`python Exp/ci/scaffold_lab21.py` 生成）。
