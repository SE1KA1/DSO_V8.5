# STM32 过桥板以太网协议交接（服务器集成 / 拨码开关映射）

> 交接对象：负责 STM32 ↔ XO2 通信、并把这套以太网协议整合进服务器的同事
> 版本：2026-11-11，固件分支 `feat/u44-calibration-telemetry`
> 相关提交：`f840685`（U44/INA 遥测）、`f83cb02`（Stage B/授权）、
> `e0ed4e7`（pcal.get/PFO）、`a363343`（ATECC Slot8/9 helper）

本文只覆盖 STM32 的**以太网对外协议**：两条数据面（A1/A2）、一条控制面
（v0.9），以及拨码开关位图与功能映射的对接点。USB/串口/LCD/ATECC 片内
细节不在本文范围。

---

## 1. 拓扑与端口

```text
                    ┌─ A1: module.data / module.event ─┐
STM32 192.168.100.50 ├─ A2: device.status / telemetry.* ─┤──▶ 服务器 192.168.100.100:5005
                    └─ 控制面: 服务器主动连 .50:5005 ◀──┘
```

| 链路 | 发起方 | 端口 | 方向 | 频率/时机 |
|---|---|---|---|---|
| A1 spec-00 模块遥测 | STM32 | 服务器 `.100:5005` | STM32 → 服务器 | 7 帧/s（每模块 1 帧/s） |
| A2 legacy v1.0 | STM32 | 服务器 `.100:5005` | STM32 → 服务器 | `device.status` 1 帧/s；`telemetry.io`、`telemetry.mode` 各 2 帧/s |
| 控制面 v0.9 | 服务器 | STM32 `.50:5005` | 双向 | 按需；单客户端 |

要点：

- **同一台设备会向 `.100:5005` 建立两条独立的 TCP 连接**（A1 和 A2）。
  服务器接收端必须同时接受两条连接，不能假设“一台设备一条连接”。
- 两条数据面都是**单向**的：设备只发，不读服务器。
- 控制面是**服务器主动连设备**，与数据面端口号相同但方向相反，别混在一起。
- 当前服务器 `.100:5005` 被 `gx-remotelab-backend.service`（uvicorn）占用；
  机架测试用测试固件把**遥测目标端口**改到 `5015`，控制口仍是 `5005`。
  生产源码的遥测端口是 `5005`（`User/dso/fmc16/fmc16_conf.h`）。
- 设备 IP 固定 `192.168.100.50`（`User/dso/fmc16/fmc16_conf.h` 与 LwIP 配置）。

---

## 2. 数据面 A1：spec-00 模块遥测（建议主用）

### 2.1 帧格式与分帧

一行一个 JSON，CRLF 结尾，UTF-8/ASCII；单帧缓冲 512 字节。

```json
{"ver":"1.0","type":"module.data","module":"sht40","seq":12,"ts_ms":120345,"data":{"temp_dezi":277,"rh_centi":3120,"temp_ok":1,"hi_alarm":0,"level":0}}
```

| 字段 | 类型 | 说明 |
|---|---|---|
| `ver` | string | 固定 `"1.0"` |
| `type` | string | `module.data` 或 `module.event` |
| `module` | string | 见 2.2 |
| `seq` | uint32 | 设备上电后全局递增，**复位归零**；可用来查丢帧/重启 |
| `ts_ms` | uint32 | 设备 uptime（ms），**不是 Unix 时间**；设备无 RTC |
| `data` | object | 模块字段 |

节奏：任务每 1s 跑一遍，7 个模块各发 1 帧 → 约 **7 帧/s**；连接失败每
500ms 重连。

### 2.2 模块与字段

#### `atecc608b`（密码芯片身份/授权状态，只读）

| 字段 | 类型 | 说明 |
|---|---|---|
| `present` | 0/1 | 地址应答且 Info 成功 |
| `comm_ok` | 0/1 | 最近一次访问通信成功（芯片“已答复”即算成功） |
| `device_id` | string | 16 字符设备 ID，例 `Eep21025E2AE127A` |
| `chip_info.serial4` | string | 芯片 SN 低 4 字节（hex） |
| `chip_info.part` | string | `"608B"` |
| `chip_info.rev` | string | 8 hex |
| `chip_info.lock_config` / `lock_data` | 0/1 | 锁定状态；当前调试片都是 0 |
| `login_state` | string | `AUTHORIZED` / `NO_LICENSE` / `LOGGED_OUT` |
| `fail_cnt` | uint | 连续访问失败次数；≥10 会另发 `tamper` 事件 |

示例：

```json
{"ver":"1.0","type":"module.data","module":"atecc608b","seq":1,"ts_ms":1000,"data":{"present":1,"comm_ok":1,"device_id":"Eep21025E2AE127A","chip_info":{"serial4":"01232916","part":"608B","rev":"00006000","lock_config":0,"lock_data":0},"login_state":"AUTHORIZED","fail_cnt":0}}
```

> `serial4`/`rev` 是示例值，实际以现场帧为准；`device_id` 是平台主键。

#### `sht40`（板边温湿度）

| 字段 | 类型 | 说明 |
|---|---|---|
| `temp_dezi` | int | 十分之一 ℃；277 = 27.7℃ |
| `rh_centi` | int | 百分之一 %RH；3120 = 31.20% |
| `temp_ok` | 0/1 | 最近测量有效 |
| `hi_alarm` | 0/1 | 温度严格 >60.00℃ |
| `level` | 0–3 | 0 正常、1 >58.0℃、2 >60.0℃、3 >65.0℃ |

注意：传感器在板边，读数约 26–28℃，是**局部空气温度**，不是房间温度；
固件没有加固定偏移。

#### `ina226_u10`（过桥板供电电流，0x41/100mΩ）

| 字段 | 类型 | 说明 |
|---|---|---|
| `cur_ma` | int | 有符号 mA |
| `over_cur` | 0/1 | 过流布尔位 |
| `valid` | 0/1 | 1=最近一次读成功；0=通信失效，`cur_ma` 是旧值 |
| `level` | 0–3 | 0 正常、1 >59.5mA、2 >70mA、3 >105mA |
| `bus_mv` | int | 母线电压 mV；0=未知 |

正常负载约 **10–23mA**（不是早期的 55mA）；恢复线 56mA 连续 3 周期。

#### `ina226_u44`（FPGA 核心板总电流，0x40/20mΩ）

字段同上。正常约 **1.26–1.37A**；分级 1 >1615mA、2 >1900mA、
3 >2850mA；恢复线 1520mA。

注意：本板 U44 的 IN+/IN- 接反，固件已在输出上取反；
`cur_ma` 为正，原始芯片 shunt 可能是负数。

#### `bgm_adc_dac`（频率计/采样快照）

| 字段 | 说明 |
|---|---|
| `freq_valid` / `freq_state` | 频率测量有效/状态 |
| `freq_millihz` | mHz |
| `gate_us` / `edge_count` / `ref_ticks` | 门控/计数 |
| `overflow_count` / `overrange` / `last_edge_age_ms` | 异常指示 |
| `sample_format` / `sample_rate` / `overrun_count` | 采样运行态 |

无外部激励时 `freq_valid=0` 属正常，不代表 FPGA 坏。

#### `watchdog`（SP706T）

| 字段 | 说明 |
|---|---|
| `feed_en` | 固定 1（本构建喂狗） |
| `kick_count` | 每 500ms +1 |
| `pfo` | PG10 电平；**1=正常/未断言**（PFO# 低有效），0=电源故障 |
| `reset_cause` | RCC CSR 低 8 位 |
| `uptime_ms` | 同 `ts_ms` |

#### `pcal6524`（开关位图 + YDS LED）

| 字段 | 说明 |
|---|---|
| `sw` | 14 位开关位图（软件模型，见 §5） |
| `yds` | 5 位 LED 掩码：bit0 YDS1 红=电流告警闪、bit1 YDS2 绿=电流正常、bit2 YDS3 蓝=温度正常、bit3 YDS4 橙=温度告警闪、bit4 YDS5=USB 活动 |
| `eth_link` | **当前有缺陷**：实际取的是 `yds` bit3（YDS4 温度告警），不是真实以太网 link；真实 link 见控制面 `get_switch.eth_link` |
| `usb_active` | `yds` bit4 |

### 2.3 模块事件（`module.event`）

同一信封，`data` 里是：

| 模块 | event | 触发 |
|---|---|---|
| `ina226_u10` | `overcurrent` / `recovered` | `over_cur` 0↔1 |
| `sht40` | `sensor_lost` | 连续 10 次读失败 |
| `atecc608b` | `tamper` | `fail_cnt` 跨过 10 |

示例：

```json
{"ver":"1.0","type":"module.event","module":"ina226_u10","seq":99,"ts_ms":99000,"data":{"event":"overcurrent","level":"warning","detail":"shunt over limit"}}
```

---

## 3. 数据面 A2：legacy v1.0（去留待定）

> 这是较早的“STM32 与服务器设备协议 v1.0”客户端，目前生产固件仍启用；
> 机架测试构建 `DSO_RACK_TEST_BUILD=1` 会关闭它。
> **建议新服务器只整合 A1**，A2 是否保留见问题 Q2。

信封：

```json
{"protocolVersion":"1.0","messageType":"device.status","deviceId":"board-001","sessionId":"","bootId":1,"seq":5,"timestampMs":5000,"payload":{...}}
```

上行帧：

| messageType | 周期 | payload 主要字段 |
|---|---|---|
| `device.status` | 1s | `online`, `buildId`(`v0.9.1`), `fmcReady`, `bootId`, `uptimeMs`, `lastError` |
| `telemetry.io` | 500ms | `pi`, `po`, `pio`, 三个 generation, `validity`, `timestampMs` |
| `telemetry.mode` | 500ms | `mode`, `experimentId`, `clockProfile`(`PLL_50M`/`PLL_25M`), `hz`, `keyState`, `generation` |
| `event.key` | 事件 | `keyState`, `changedMask`, `pressMask`, `source`, `generation`, `eventTs`, `data[]` |
| `command.result` | 下行应答 | `status`, `detail`, `appliedGeneration`, `fmcTransactionId` |

下行 `command.execute`（服务器 → 设备，同一 A2 连接）：

```json
{"type":"set_sw","commandId":"c-1","sw":3,"on":1}
```

支持 `set_sw`、`get_status`；其它回 `NOT_SUPPORTED`。

A2 已知问题：

- `deviceId` 固定 `"board-001"`，不是真实 16 字符 DeviceID；
- `bootId` 固定 1，不能当启动次数；
- 旧实现 `MSG_DONTWAIT` 处理不当时会出现 ~50ms 连断风暴、占 LwIP PCB
  （`DSO_RACK_TEST_BUILD=1` 已规避）；
- 与 A1 是两条独立连接，服务器要分别处理。

---

## 4. 控制面 v0.9（服务器 → 设备）

### 4.1 连接与分帧

- 服务器作为 TCP 客户端连 `192.168.100.50:5005`；
- **单客户端**：同一时间只接受一个控制连接；已有客户端时新连接可能被拒/卡住；
- 客户端 60s 不发数据，设备主动关闭（Stage B 空闲回收）；
- 请求/应答都是一行 JSON + CRLF；固件行缓冲 512 字节，请求不要超过；
- 应答缓冲 768 字节。

请求：

```json
{"cmd":"get_switch","params":{},"seq":1}
```

应答：

```json
{"ver":"0.9","type":"ack","seq":1,"cmd":"get_switch","result":"ok","error":"","data":{...}}
```

`seq` 由服务器自增，设备原样回显；服务器要按 `seq`+`cmd` 匹配。
未知命令设备会把原行**回显**回来（不是 ack），客户端应判为“不支持”。

### 4.2 命令表

| cmd | params | 返回/说明 |
|---|---|---|
| `get_switch` | `{}` | `sw`, `led`, `temp`, `temp_ok`, `eth_link`, `usb_active`, `buzzer_mute` |
| `set_sw` | `{"sw":0..13,"on":0/1}` | ack；`sw=9` 是空操作（B10 悬空） |
| `set_buzzer` | `{"on":0/1}` | **on=1 是静音**（`buzzer_mute=1`），不是响 |
| `reboot` | `{"mode":"soft"}` | ack 后约 300ms 软复位；`hard` 未实现 |
| `atecc.get_devid` | `{}` | `device_id`, `label8`, `uid_hex`（后两者是 STM32 UID 派生，不是 ATECC 片内 ID） |
| `atecc.get_pubkey` | `{}` | DEV softkey 下是软件测试公钥，不证明芯片 |
| `atecc.auth_start` | `{"challenge_hex":"64 hex"}` | 返回签名/公钥/`self_verify`；仅 TCP |
| `atecc.auth_verify` | `{"token":"..."}` | 校验 License；DEV softkey 下软件验签 |
| `atecc.get_license` | `{}` | `device_id`, `login_state`, `restored`, `license{lic,user,dev,nb,na,perm}` |
| `atecc.license_clear` | `{}` | 清 EEPROM 持久化 License；**破坏性，服务器不要随便暴露** |
| `ina.get` | `{}` | 临时调试：U10/U44 寄存器快照；生产可能关闭 |
| `sht.get` | `{}` | 临时调试：SHT40 raw/换算；生产可能关闭 |
| `pcal.get` | `{}` | 临时调试：PCAL6524 OUT/IN/CFG + 写通路返回码；生产可能关闭 |

`get_switch` 的 `led`：bit0 LED1 心跳（1s 翻转）、bit1 LED2 温度告警、
bit2 LED3 电流告警。`temp` 是十分之一 ℃。

控制面报错：`result:"error"` + `error` 字符串（如 `bad_param`）。

### 4.3 控制面与数据面的关系

- 数据面 A1/A2 的设备客户端与控制监听器是不同 TCP 连接，互不影响；
- 控制口单客户端，**不要在服务器上同时开 GUI / 旧授权服务 / 诊断脚本**；
- 账号/授权相关的控制命令（`atecc.auth_*`、`license_clear`）走 TCP，
  串口任务栈不够，不要从串口发。

---

## 5. 拨码开关：协议位图与你的功能映射

### 5.1 我们这侧的电气/位映射（已确认）

- 控制芯片：PCAL6524，I2C 7 位地址 `0x22`；
- 4×SN74LVC257 多路复用器；开关 **ON=低电平、OFF=高电平**；
- PH7 = mux 使能 G#（低有效，固件每次写前置低）；PH8 = PCAL INT#（输入上拉）；
- 协议位图 14 位：`bit0=B1`、`bit1=B2`、…、`bit8=B9`、
  **`bit9=B10`（悬空，不可控，恒 0）**、`bit10=B11`、`bit11=B12`、
  `bit12=B13`、`bit13=B14`；
- 因此实际可控 **13 路**；`set_sw` 的 `sw` 取 0–13，其中 9 是 no-op；
- 服务器看到的是**软件模型位图**（`s_sw_bitmap`），不是 PCAL 硬件回读；
  需要硬件证明时用临时 `pcal.get`（OUT/IN/CFG 与写返回码）。

### 5.2 需要你补的“功能映射表”

你已实现拨码开关在 XO2/FPGA 侧的功能映射。请按下面格式给一张表，
服务器展示、脚本命名和联调都以它为准：

| bit | 面板丝印 | XO2/FPGA 信号名 | 功能/寄存器 | 有效电平 | 上电默认 | 备注 |
|---|---|---|---|---|---|---|
| 0 | B1 |  |  |  |  |  |
| 1 | B2 |  |  |  |  |  |
| … | … |  |  |  |  |  |
| 9 | B10 | — | 悬空 | — | — | 协议保留位 |
| 13 | B14 |  |  |  |  |  |

另外请确认：

- B10 在你的映射里是否确实不用；
- YDS1–YDS5 的最终语义是否与 §2.2 的 `yds` 位定义一致；
- 是否有“某位只有上电时采样、运行中改了无效”的开关（服务器要提示用户）。

---

## 6. 服务器集成建议

1. **主用 A1**：按 `module` 分流，保存最近一帧 + 事件；A2 视 Q2 决定。
2. **设备键**：A1 的 `atecc608b.device_id`（16 字符）作为主键；`uid_hex`
   只能通过控制面 `atecc.get_devid` 取（A1 帧里没有）。
3. **告警**：优先使用各模块的 `level`（固件已按阈值分级），不要用
   `cur_ma` 自己再设一套；`valid=0` 时不要当 0mA 展示。
4. **时间**：设备没有 RTC，`ts_ms` 是 uptime；服务器入库用**接收时间**，
   需要显示“设备运行时长”时用 `uptime_ms`。
5. **重连**：设备每 500ms 重连；`seq` 复位说明设备重启，服务器要允许
   同一 `device_id` 重复出现并重置连续性。
6. **端口**：确认 `.100:5005` 的归属（Q3）；若与平台并存，必须显式分配
   遥测端口和测试端口。
7. **License**：新固件在监听器就绪后会主动恢复一次 EEPROM License，
   模块帧首轮应为 `AUTHORIZED`；平台仍建议上线时查一次
   `atecc.get_license` 确认 `restored=1`。
8. **安全**：当前是 DEV softkey，ATECC 未 Lock，`login_state` 不是
   防篡改证明；生产强制授权要等 Slot0 预置 + Lock（另见 Runbook）。

---

## 7. 已知问题/坑（整合前必须知道）

| # | 问题 | 影响 | 建议 |
|---|---|---|---|
| 1 | `pcal6524.eth_link` 实际是 YDS4 温度告警位 | 服务器会把温度告警当断网 | 用 `get_switch.eth_link`；固件是否修正待 Q6 |
| 2 | `sw`/`pcal6524.sw` 是软件模型 | 看不到 PCAL 写失败 | 展示可用；硬件核对用 `pcal.get` |
| 3 | `sw` bit9 = B10 悬空 | `set_sw 9` 无效 | 服务器隐藏/标灰 B10 |
| 4 | A2 `deviceId` 固定 `board-001` | 多设备无法区分 | 若保留 A2 必须改（Q2） |
| 5 | A2 旧客户端有连断风暴历史 | 占 LwIP PCB、控制口不稳 | 新服务器只接 A1，或确认 A2 已修 |
| 6 | U44 原始 shunt 为负 | 直接看原始值会误判 | 用 `cur_ma`（已取反） |
| 7 | U10 正常电流 10–23mA | 旧文档写 55mA 会误判 | 按 `level`/`valid` 判 |
| 8 | SHT40 约 26–28℃ | 与房间温度不同 | 局部空气，不加偏移 |
| 9 | `set_buzzer on=1` 是静音 | 语义反直觉 | 服务器按钮写“静音”而不是“响” |
| 10 | 调试命令 `ina.get/sht.get/pcal.get` | 生产可能关闭 | 服务器不要依赖它们做常规功能 |
| 11 | 控制口单客户端、60s 空闲关闭 | 长连接需要 keepalive | 见 Q7 |
| 12 | 设备无 RTC | `nb/na` 只能服务器判时 | 服务器统一用接收时间 |

---

## 8. 需要你确认的问题清单

> 下面每条都请直接给结论/表格；确认后我再把协议侧补齐。

**Q1 开关功能映射表**
请按 §5.2 的格式提供 bit0–bit13 的 XO2/FPGA 信号、功能、有效电平、
上电默认值；并确认 B10 是否真的不用、YDS1–5 的最终语义。

**Q2 A1/A2 取舍**
新服务器是否只需要 A1（spec-00）？如果还需要 A2 的
`telemetry.io/mode/event.key`，这些 XO2 快照是否应该迁移成 A1 的新模块？
A2 的 `deviceId="board-001"` 是否需要改成真实 DeviceID？

**Q3 端口归属**
`.100:5005` 最终由谁监听：替换现有 `gx-remotelab-backend.service`，
还是并存/换端口？测试用 `5015` 是否可以长期保留？

**Q4 设备主键**
平台用 16 字符 `device_id`（`Eep...`）还是 24 hex `uid_hex`？
如果要用 `uid_hex`，是否需要我们在 A1 的 `atecc608b` 帧里增加该字段？

**Q5 告警来源**
服务器直接使用固件的 `level`（推荐），还是自己按 `cur_ma/temp_deci` 判？
阈值需要平台可配置吗？

**Q6 `pcal6524.eth_link` 缺陷**
这个字段当前是 YDS4 温度告警位。你希望我们：
(a) 改成真实 `netif` link；(b) 删掉该字段，只保留 `get_switch.eth_link`；
(c) 保持不动、由服务器忽略？

**Q7 控制连接模型**
服务器是“长连接 + keepalive”，还是“每条命令短连接”？
设备单客户端、60s 空闲会主动关闭；长连接需要多久发一次心跳？

**Q8 reboot / license_clear 暴露**
服务器是否要提供远程 `reboot`？`license_clear` 是否只允许管理员在
特定场景调用？权限和审计放哪一层？

**Q9 事件消费**
服务器是否需要 `overcurrent/recovered/sensor_lost/tamper` 事件，
还是只存 `module.data` 最新值？

**Q10 调试命令去留**
生产固件是否保留 `ina.get/sht.get/pcal.get`？如果保留，是否需要
加鉴权/只允许内网？

**Q11 YDS / bus_mv 展示**
服务器是否需要展示 YDS1–5 状态和 U10/U44 的 `bus_mv`？
`bus_mv` 预期约 3.3V（U10）/ 4.65V（U44），是否作为电源健康指标？

**Q12 A1 扩展**
是否需要我们在 A1 增加 `boot_id`（现在只有 `seq`/`ts_ms`，重启后
`seq` 归零）或其它 XO2/FMC 字段？如果需要，请给字段名和类型。

---

## 9. 参考

- `module_telemetry/packet_specs/`：各模块字段规范
- `Markdown/远程控制板遥测与平台绑定对接说明.md`：平台绑定/License 流程
- `tools/rack_test/README.md`：机架测试工具与 5015 端口约定
- `User/dso/dso_module_upload.c`：A1 帧实现
- `User/dso/dso_fmc_telemetry.c`：A2 帧实现
- `User/dso/dso_eth_upload.c`：控制面 v0.9 监听器
- `User/dso/dso_switch_cmd.c`：控制命令分发
- `User/dso/dso_switch_panel.c`：拨码开关位图/PCAL6524 写路径
