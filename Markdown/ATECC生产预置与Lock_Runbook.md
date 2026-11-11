# ATECC608B Slot0 预置与 Config/Data Lock Runbook（生产专用）

> **不可逆警告**
>
> ATECC608B 的 `LockConfig`（0x57）和 `LockData`（0x56）是**单向、不可逆**的。
> 锁定后配置区/数据区只读，没有软件回滚；配置/Slot0 密钥错误只能换片。
> **当前调试板不执行本 Runbook。** 先在一颗可牺牲的备用 ATECC/板子上完成演练。

## 1. 适用范围

- 生产预置：把设备 P-256 私钥放入 Slot0，把 DeviceID 与 CA 公钥放入
  Slot8/Slot9，锁定 Config zone，再锁定 Data+OTP zone，使
  `atecc.auth_start/auth_verify` 使用片内 ECDSA。
- **本 Runbook 当前只是规划/演练文档；本阶段不执行任何写配置、写数据槽、
  Lock 或 OTP 操作。** 当前调试板继续 `DSO_AUTH_DEV_SOFTKEY=1` 软件链。
- 生产执行必须另建受控构建/脚本，并在可牺牲的备用片上先完整演练。

## 2. 当前代码护栏

| 宏/函数 | 默认 | 作用 |
|---|---|---|
| `DSO_ATECC_LOCK_ENABLE` | **0** | 为 0 时 `LockZone`/`ProvisionSlot0Locked` 直接拒绝 |
| `DSO_ATECC_LOCK_ONESHOT` | 0 | 预留；本仓库不创建自动 Lock 任务 |
| `DSO_ATECC_PROVISION_ONESHOT` | 0 | 旧的未锁 Slot0 预置实验，默认关闭 |
| `DSO_ATECC_PROV_GENKEY` | 0 | 旧 GenKey 实验，默认关闭 |
| `DSO_Atecc608b_LockZone()` | — | 显式 Lock Config/Data；默认被宏拒绝 |
| `DSO_Atecc608b_ProvisionSlot0Locked()` | — | Config 已锁、Data 未锁时写 Slot0 |
| `DSO_ATECC_SLOT89_WRITE_ENABLE` | **0** | 为 0 时 Slot8/9 写函数直接拒绝；读函数仍可用 |
| `DSO_Atecc608b_WriteDataSlot32()` | — | 生产专用：写 Slot8/9 block0/1，写后回读比对 |
| `DSO_Atecc608b_ProvisionDeviceIdSlot()` | — | Slot8 = DeviceID（16B ASCII） |
| `DSO_Atecc608b_ProvisionCaKeySlot()` | — | Slot9 = CA 公钥 64B 或 32B 指纹 |

**没有任何自动开机 Lock 任务，也没有串口入口。** 生产构建需要单独、
受控地调用上述函数；不要把它们接到默认启动路径。

## 3. 前置条件（缺一不可）

1. **可牺牲的备用 ATECC608B/板子**，先完成一次完整流程演练。
2. 已审查并冻结的 128 字节配置（golden config）：
   - I2C 地址 0x60；
   - Slot0 = ECC P-256 私钥/Sign-only，**SlotConfig[0] 必须从出厂
     `0x2083` 改为 `0x0083`**（见 3.1），否则 Write/GenKey 都会被
     WriteConfig=2 拒绝；
   - Slot8 = DeviceID，Slot9 = CA 公钥（或 32B 指纹）；
   - SlotConfig/KeyConfig/OTP 与数据手册/CryptoAuthLib 一致；
   - 生成配置哈希并归档。
3. 生产公钥/证书已登记到后端；私钥不进入固件/仓库。
4. 目标芯片 `Info rev[2]==0x60`、`LockValue/LockConfig=0x55/0x55`、
   `probe_done` 已置位、`s_addr` 已钉死到探测地址。
5. 操作人确认：**本操作不可逆**；失败处理是换片，不是回滚。

### 3.1 槽位分配（规划，不在本阶段执行）

ATECC608B 共 **16 个数据槽（Slot0–15）**；Slot0–7 为 36 B，Slot8–15
为 72 B。本方案只用 3 个槽：

| 槽 | 用途 | 容量 | 目标 SlotConfig | 目标 KeyConfig | 说明 |
|---|---|---|---|---|---|
| **0** | 设备 P-256 私钥（Sign-only） | 36 B | `0x0083` | `0x0004`（P-256） | 出厂 `0x2083` 的 WriteConfig=2 禁止写/GenKey，**必须先改**；IsSecret=1，不可读 |
| **8** | DeviceID（16 字节 ASCII，补 0） | 72 B | `0x0000` | `0x0000`（data） | 明文可读；Data lock 后只读 |
| **9** | CA 公钥 64 B（X‖Y）或 32 B SHA-256 指纹 | 72 B | `0x0000` | `0x0004`（片内验签）或 `0x0000`（仅存储） | 明文可读；Data lock 后只读 |
| 1/2 | **不用** | 36 B | — | — | 出厂 ECC 私钥槽，WriteConfig=2 不可写；Slot2 也放不下 72 B 公钥 |
| 5 | 仅写路径实验 | 36 B | `0x8F8F` | `0x0000` | 不存应用数据 |
| 3/4/6/7 | 不用 | 36 B | — | — | 出厂秘密/受限，需改配置才可用 |
| 10–14 | 空闲 | 72 B | `0x0000` | `0x0000` | 出厂明文可读写，可直接用 |
| 15 | 空闲但受限 | 72 B | `0x8FAF` | `0x0000` | 需改配置才可写 |

数量：总 16；本方案规划 **3 个**（0/8/9），其余 13 个未用（其中 Slot10–14
共 5 个可直接写）。当前调试片实际占用 **0 个**。

**golden config 相对出厂的必改项**（字节按小端）：

| 配置区偏移 | 字段 | 出厂值 | 目标值 | 说明 |
|---|---|---|---|---|
| `0x14–0x15` | SlotConfig[0] | `83 20`（`0x2083`） | `83 00`（`0x0083`） | WriteConfig 2(Never) → 0(Always)，否则 4.3 写 Slot0 必失败 |
| `0x72–0x73` | KeyConfig[9] | `00 00` | `04 00`（`0x0004`） | 仅“片内 Verify(Stored)”需要；只存公钥/指纹则保持 `00 00` |
| 其余 | — | — | 不变 | Slot8/9 的 SlotConfig 保持出厂 `0x0000` |

写入注意：

- 配置区 Write 是 **4 字节字**，`Param2` 是**字号**不是字节偏移；
- `0x14–0x17` 是 word 5，含 SlotConfig[0]（低半）和 SlotConfig[1]
  （高半 `87 20`）⇒ 必须**读-改-写**，目标 word = `83 00 87 20`；
- `0x70–0x73` 是 word 28，含 KeyConfig[8]（低半 `00 00`）和 KeyConfig[9]
  （高半）⇒ 目标 word = `00 00 04 00`；
- 写完整块回读 128 字节，与 golden **0 差异**后才允许进入 4.2。

## 4. 严格顺序

### 4.1 写配置（备用片先验证）

1. 只读复验：`Info rev[2]==0x60`、`0x56/0x57==0x55`、`probe_done=1`；
2. 读 128 字节配置区，计算并归档 SHA-256；
3. 按 3.1 的“必改项”做**读-改-写**：
   - word 5：`83 00 87 20`（SlotConfig[0]=0x0083，保留 SlotConfig[1]）；
   - word 28：`00 00 04 00`（KeyConfig[9]=0x0004；仅存储则跳过）；
4. 整块回读 128 字节，与 golden **0 差异**；有差异立即停止，不 Lock；
5. 不发送 Lock，不碰 OTP。

- 当前调试片不写配置。
- 配置区在 LockConfig 前仍可重写，但**一旦 4.2 执行就不可逆**；写错只能换片。

### 4.2 LockConfig

```c
/* 仅在生产构建、DSO_ATECC_LOCK_ENABLE=1 时调用 */
rc = DSO_Atecc608b_LockZone(ATECC_LOCK_MODE_CONFIG, golden_cfg, NULL);
```

- 函数先做：目标地址/Info 复验 → 读 config → 与 golden 比较 →
  确认 `0x56/0x57==0x55`；
- 通过后发送 `Lock(0x17, Mode 0x80)`；
- 回读 `0x57==0x00`、`0x56==0x55`；失败即停，不重试、不继续 Data lock。

### 4.3 预置 Slot0

```c
rc = DSO_Atecc608b_ProvisionSlot0Locked(priv32, pub_expect64);
```

- 要求 `0x57==0x00`（Config 已锁）、`0x56==0x55`（Data 未锁）、
  Slot0 未 slot-locked；
- **前置断言：SlotConfig[0] 必须是 `0x0083`**（读配置区 `0x14–0x15`
  核对）；仍是 `0x2083` 时直接停止，芯片会回 `0x0F` 且 Config 已锁；
- 写 Slot0 后读回公钥与 `pub_expect64` 比对；
- 不匹配时仍可在 Data lock 前重写/换钥匙；不要 LockData。

### 4.4 写 Slot8 / Slot9（DeviceID 与 CA 公钥）

> 写 helper 已实现但**默认关闭**：`DSO_ATECC_SLOT89_WRITE_ENABLE=0`
> 时 `WriteDataSlot32/ProvisionDeviceIdSlot/ProvisionCaKeySlot` 直接拒绝；
> 读函数（`ReadDataSlot32/ReadDeviceIdSlot/ReadCaKeySlot`）不受限制。
> 没有任何自动任务或串口/TCP 入口，只能由生产构建显式调用。
> 写前置检查：`probe_done` + 地址钉死、`0x57==0x00`（Config 已锁）、
> `0x56==0x55`（Data 未锁）、目标槽未 slot-locked、地址编码为 slot*8。

- Slot8：`DSO_Atecc608b_ProvisionDeviceIdSlot(id16)`，16 字节 ASCII + 补 0；
  写后读回 32B 比对；
- Slot9：`DSO_Atecc608b_ProvisionCaKeySlot(key, 64)`（X‖Y）或
  `(key, 32)`（SHA-256 指纹，block1 自动清零）；写后逐块读回比对；
  若 golden config 设了 `KeyConfig[9]=0x0004`，可在锁定后做一次
  `Verify(Stored)` 自测；
- 核对：`ReadDeviceIdSlot()` / `ReadCaKeySlot()`；
- 只写 Slot8/9，不动其它数据槽；不碰 OTP；
- 失败：Data lock 前可重写；连续失败则停止并换片。

### 4.5 签名验证

- `atecc.auth_start` 下发 32 字节挑战；
- `atecc.auth_verify`/本地验证签名；
- 公钥与后端登记值一致；
- 失败：在 Data lock 前修正；不要继续 LockData。

### 4.6 LockData + OTP

```c
rc = DSO_Atecc608b_LockZone(ATECC_LOCK_MODE_DATA, golden_cfg, pub_expect64);
```

- 要求 `0x57==0x00`、`0x56==0x55`，Slot0 公钥匹配；
- 发送 `Lock(0x17, Mode 0x81)`（Data + OTP）；
- 回读 `0x56==0x00`、`0x57==0x00`；
- 失败即停；换片，不尝试软件回滚。

## 5. 锁定后验证

- 断电/重启后：
  - `atecc.get_devid` 正常；
  - `atecc.get_pubkey` 与登记公钥一致；
  - `atecc.auth_start/auth_verify` 通过；
  - Slot8 读回 16 字节 DeviceID，与登记值一致；
  - Slot9 读回 CA 公钥/指纹，与登记值一致（若设了 `KeyConfig[9]=0x0004`，
    `Verify(Stored)` 自测通过）；
  - `get_license`/License 流程正常；
- 配置区写入/数据区写入被拒（预期）；
- 记录 serial4/UID/配置哈希/lock 字节/签名证据，归档到生产记录。

## 6. 失败处理

- Lock 命令返回错误、超时、回读锁字节不符合预期：
  - **停止**，不重试 Lock，不尝试写配置/数据；
  - 记录芯片 serial/锁字节/状态；
  - 视为该片不可用于当前生产配置，换片。
- 绝对不要用“再发一次 Lock”来修正不确定状态。

## 7. 当前调试板状态

- `lock_config=0/lock_data=0`（0x55/0x55）；
- Stage 1 只读；`DSO_AUTH_DEV_SOFTKEY=1`；
- `DSO_ATECC_LOCK_ENABLE=0`；
- 实际占用槽 = **0**；Slot0/8/9 只做了规划，未写入任何密钥/数据；
- Slot8/9 写 helper 已实现但 `DSO_ATECC_SLOT89_WRITE_ENABLE=0`，调用会直接拒绝；
- **本阶段只做文档/规划/代码准备：不写配置区、不写数据槽、不 Lock、不碰 OTP。**
- 只有另建的生产构建 + 可牺牲备用片 + golden config 冻结后，才按 4.1–4.6
  顺序执行；当前调试片永远不执行本 Runbook 的 Lock 步骤。

## 8. 参考

- `User/dso/dso_atecc608b.h`：Stage 2/锁护栏/函数声明；
- `User/dso/dso_atecc608b.c`：`DSO_Atecc608b_LockZone`、
  `DSO_Atecc608b_ProvisionSlot0Locked`；
- `Markdown/ATECC608B_TRNG随机源异常_分析和解决方案.md`：
  Lock 单向不可逆、Mode 0x80/0x81；
- `Markdown/ATECC608B-CRC异常_给供应商反馈.md`：
  锁定由我方在配置规划后决定。
