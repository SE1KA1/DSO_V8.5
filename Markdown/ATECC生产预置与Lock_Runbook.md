# ATECC608B Slot0 预置与 Config/Data Lock Runbook（生产专用）

> **不可逆警告**
>
> ATECC608B 的 `LockConfig`（0x57）和 `LockData`（0x56）是**单向、不可逆**的。
> 锁定后配置区/数据区只读，没有软件回滚；配置/Slot0 密钥错误只能换片。
> **当前调试板不执行本 Runbook。** 先在一颗可牺牲的备用 ATECC/板子上完成演练。

## 1. 适用范围

- 生产预置：把设备 P-256 私钥放入 Slot0，锁定 Config zone，再锁定
  Data+OTP zone，使 `atecc.auth_start/auth_verify` 使用片内 ECDSA。
- 不适用于当前未锁定的调试板；调试阶段继续使用
  `DSO_AUTH_DEV_SOFTKEY=1` 的软件 P-256 DEV 链。

## 2. 当前代码护栏

| 宏/函数 | 默认 | 作用 |
|---|---|---|
| `DSO_ATECC_LOCK_ENABLE` | **0** | 为 0 时 `LockZone`/`ProvisionSlot0Locked` 直接拒绝 |
| `DSO_ATECC_LOCK_ONESHOT` | 0 | 预留；本仓库不创建自动 Lock 任务 |
| `DSO_ATECC_PROVISION_ONESHOT` | 0 | 旧的未锁 Slot0 预置实验，默认关闭 |
| `DSO_ATECC_PROV_GENKEY` | 0 | 旧 GenKey 实验，默认关闭 |
| `DSO_Atecc608b_LockZone()` | — | 显式 Lock Config/Data；默认被宏拒绝 |
| `DSO_Atecc608b_ProvisionSlot0Locked()` | — | Config 已锁、Data 未锁时写 Slot0 |

**没有任何自动开机 Lock 任务，也没有串口入口。** 生产构建需要单独、
受控地调用上述函数；不要把它们接到默认启动路径。

## 3. 前置条件（缺一不可）

1. **可牺牲的备用 ATECC608B/板子**，先完成一次完整流程演练。
2. 已审查并冻结的 128 字节配置（golden config）：
   - I2C 地址 0x60；
   - Slot0 = ECC P-256 私钥/Sign-only；
   - SlotConfig/KeyConfig/OTP 与数据手册/CryptoAuthLib 一致；
   - 生成配置哈希并归档。
3. 生产公钥/证书已登记到后端；私钥不进入固件/仓库。
4. 目标芯片 `Info rev[2]==0x60`、`LockValue/LockConfig=0x55/0x55`、
   `probe_done` 已置位、`s_addr` 已钉死到探测地址。
5. 操作人确认：**本操作不可逆**；失败处理是换片，不是回滚。

## 4. 严格顺序

### 4.1 写配置（备用片先验证）

- 只用受控的生产配置写入路径；写后整块回读 128 字节，与 golden 0 差异。
- 当前调试片不写配置。
- 不发送 Lock。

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
- 写 Slot0 后读回公钥与 `pub_expect64` 比对；
- 不匹配时仍可在 Data lock 前重写/换钥匙；不要 LockData。

### 4.4 签名验证

- `atecc.auth_start` 下发 32 字节挑战；
- `atecc.auth_verify`/本地验证签名；
- 公钥与后端登记值一致；
- 失败：在 Data lock 前修正；不要继续 LockData。

### 4.5 LockData + OTP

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
- **不执行本 Runbook 的 Lock 步骤。**

## 8. 参考

- `User/dso/dso_atecc608b.h`：Stage 2/锁护栏/函数声明；
- `User/dso/dso_atecc608b.c`：`DSO_Atecc608b_LockZone`、
  `DSO_Atecc608b_ProvisionSlot0Locked`；
- `Markdown/ATECC608B_TRNG随机源异常_分析和解决方案.md`：
  Lock 单向不可逆、Mode 0x80/0x81；
- `Markdown/ATECC608B-CRC异常_给供应商反馈.md`：
  锁定由我方在配置规划后决定。
