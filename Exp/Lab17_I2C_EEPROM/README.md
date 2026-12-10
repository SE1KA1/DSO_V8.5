# Lab17 I2C EEPROM：AT24C128C 读写

板载 **AT24C128C（128 Kbit = 16 KB）**，7 位地址 **0x50**，与两颗
MCP23017（0x26/0x27）共用 PB8/PB7 的软件 I2C 总线。

## 器件要点

| 项 | 值 |
|---|---|
| 容量 | 16 KB（0x0000–0x3FFF） |
| 地址 | 0x50（A2A1A0 全 0），写 0xA0 / 读 0xA1 |
| 字地址 | **2 字节**（高字节在前） |
| 页大小 | **64 字节**，页写**在页内回卷** |
| 写周期 | 最长 5 ms，用 **ACK 轮询**等待，不要死等固定延时 |
| 寿命 | 100 万次写、40 年保存（数据手册） |

## 实验流程

1. **总线扫描**：打印 0x26 / 0x27 / 0x50 的应答情况；
2. **页写 + 回读**：0x0000 写 64 字节（0x30+i），ACK 轮询后回读校验，
   同时打印写周期耗时；
3. **单字节写/随机读**：0x0100 写 0xA5 读回；
4. **页回卷演示**：从 0x00BE 写 4 字节（跨页边界），预期
   `0xBE=AA, 0xBF=BB, 0x80=CC, 0x81=DD`——后两字节回到页首，
   这是 AT24Cxx 最经典的坑；
5. **掉电计数器**：0x0200 存 16 位计数，每次上电 +1，重新上电可见增长。

## 现象

```text
[Lab17] AT24C128C EEPROM on PB8/PB7 (0x50)
[Lab17] size 16384 bytes, page 64 bytes, 16-bit word address
[Lab17] scan: 0x26 ACK, 0x27 ACK, 0x50 ACK
[Lab17] page write 64 B @0x0000
[Lab17] page check: PASS (0/64 wrong, write cycle ~5 ms)
[Lab17] byte @0x0100 = 0xA5 (PASS)
[Lab17] page wrap: write 4 B @0x00BE (2 bytes before the page end)
[Lab17] read back: AA BB CC DD
[Lab17] wrap check: PASS (expect AA BB CC DD)
[Lab17] power-on counter = 1 (PASS)
[Lab17] done, LED heartbeat
```

重新上电/复位后 `power-on counter` 会变成 2、3……，说明数据真的掉电保存。

## 关键点

- **写之前不需要"写使能"**（与 QSPI Flash 不同），但写之后必须等
  内部写周期；用 ACK 轮询（器件忙时会 NACK）最稳；
- **16 位字地址**：先高字节再低字节；
- 读操作是"伪写"：先发设备地址+字地址，再用 **重复 START** 切到读方向；
- **页写跨界会回卷**，不会自动进下一页；跨页必须拆成多次写；
- 总线上还有 MCP23017，扫描同时打印 0x26/0x27 便于确认总线健康。

## 构建

```bash
cd Exp/Lab17_I2C_EEPROM
make
```

Keil：`MDK-ARM/Lab17_I2C_EEPROM.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab17.py` 生成）。
