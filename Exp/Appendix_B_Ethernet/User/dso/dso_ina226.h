/**
 * @file dso_ina226.h
 * @brief 过桥板 INA226AIDGSR 电流监测（软件 I2C，PB7=SDA/PB8=SCL，与 PCAL6524/SHT40 同总线）。
 *
 * 每 1s 读一次分流电压，判过流：电流异常(>阈值)时 ①芯片 ALERT 引脚输出低
 * （SOL 告警 + 开漏低有效）；②DSO_Ina226_PowerOk() 返回 0 → get_switch 应答置
 * LED3(bit2) 电流报警（红）。
 */
#ifndef DSO_INA226_H
#define DSO_INA226_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** INA226 I2C 7-bit 地址 */
#define DSO_INA226_I2C_ADDR          0x41u

/** 检流电阻（mΩ） */
#define DSO_INA226_SHUNT_MOHM        100
/** 电流换算除数：1 LSB=2.5µV，cur[mA]=lsb/(R[mΩ]×2/5)。100mΩ→40。 */
#define DSO_INA226_CUR_DIV           (DSO_INA226_SHUNT_MOHM * 2u / 5u)

/**
 * 过流告警分级阈值（分流电压 LSB，1 LSB = 2.5µV；cur_ma = lsb/40，Rshunt 100mΩ）。
 * 声光联动：2026-10-10 实测正常工作 **50mA**（2000 LSB —— 全板模块都工作后的稳态；
 * 该通道额定值历史：23mA→35mA→50mA 随板子逐步"活"起来而上升）。
 * 额定取 **70mA**（2800 LSB）——正常态 50mA 落在额定 85% 预警线(59.5mA)之下，余量约 19%：
 *   预警 85% = 2380 LSB(59.5mA)；告警 100% = 2800 LSB(70mA)；
 *   紧急 150% = 4200 LSB(105mA)。
 * ALERT 引脚（蜂鸣器）芯片限值同告警线 2800；响窗口由节奏引擎临时压 200 LSB。
 */
#define DSO_INA226_WARN_LSB          2380
#define DSO_INA226_ALERT_LSB         2800
#define DSO_INA226_EMERG_LSB         4200

/** 恢复迟滞下限 = 告警线×4/5（**必须高于正常稳态**：2800×4/5=2240 LSB=56mA > 50mA ✓）。
 *  旧值 1120 LSB=28mA 低于正常 50mA —— 一旦过流将永远无法恢复，2026-10-10 一并修正。 */
#define DSO_INA226_RESTORE_LSB       (DSO_INA226_ALERT_LSB * 4 / 5)

/** 采样周期 */
#define DSO_INA226_POLL_MS           1000u

/** 连续失败超过该次数才当"无数据"处理（保留上次值，不影响 power_ok 判定） */
#define DSO_INA226_FAIL_MAX          50u

/** INA226 寄存器 */
#define DSO_INA226_REG_CONFIG        0x00u
#define DSO_INA226_REG_SHUNT         0x01u
#define DSO_INA226_REG_BUS           0x02u
#define DSO_INA226_REG_MASK_EN       0x06u
#define DSO_INA226_REG_ALERT_LIMIT   0x07u

/**
 * 创建 1s 采样任务（调度器启动前调用，与 DSO_Sht40_Init 同级）。
 * 任务须 prio 3：MainTask GUI_Init 卡死 spin 会饿死 prio-1 任务。
 */
void DSO_Ina226_Init(void);

/**
 * 运行时调整告警阈值（单位 mA；传 -1 表示该项不变）。
 * 只改 RAM 里的分级阈值，不持久化、不改芯片 ALERT 限值寄存器。
 * 主要用于台架验证：`{"cmd":"ina.thr","params":{"warn_ma":5},"seq":1}`。
 */
void DSO_Ina226_SetLevelsMa(int warn_ma, int alert_ma, int emerg_ma);

/** 读回当前生效的分级阈值（mA）。 */
void DSO_Ina226_GetLevelsMa(int *warn_ma, int *alert_ma, int *emerg_ma);

/**
 * 电源正常（未过流且最近样本有效）。过流→0，用于 LED2(POWER) 熄灭。
 * 无数据/读失败时返回 1（避免误灭）。
 */
uint8_t DSO_Ina226_PowerOk(void);

/**
 * 最近电流（mA，整数，正=顺向）。从未成功时为 0。供诊断/将来上报。
 */
int32_t DSO_Ina226_GetCurMa(void);

/** 最近母线电压（mV，INA226 0x02，1 LSB=1.25mV）；从未成功时为 0。 */
uint32_t DSO_Ina226_GetBusMv(void);

/** 真实有效标志：曾成功读取且最近一次也成功（have_data && fail_streak==0）。 */
uint8_t DSO_Ina226_IsValid(void);

/**
 * 电流告警等级（声光联动四级）：
 *   0=正常(≤59.5mA) 1=预警(>59.5) 2=告警(>70mA) 3=紧急(>105mA)
 * 读失败时保留上次判定。
 */
uint8_t DSO_Ina226_GetLevel(void);

/**
 * 蜂鸣器节奏引擎：写 ALERT LIMIT(0x07) 控制 U10 ALERT(蜂鸣器)通断。
 * @param lsb 0x7FFF=抑制(停)；小值(如 200)=强制触发(响)
 */
void DSO_Ina226_SetAlertLimit(uint16_t lsb);

/** 读 M/E(0x06) 清锁存，释放 ALERT（抑制后调用，立即停响）。 */
void DSO_Ina226_ClearAlertLatch(void);

/**
 * 临时诊断快照（ina.get 命令用）。
 * 前 5 个字段是本次直接读寄存器的实时值；其余是 1s 采样任务缓存。
 * 注意：读 0x06(MASK/ENABLE) 会清 ALERT 锁存，蜂鸣节奏窗口内慎用。
 */
typedef struct {
    uint16_t config;          /* 0x00 实时 */
    uint16_t shunt;           /* 0x01 实时，有符号原始 LSB */
    uint16_t bus;             /* 0x02 实时，1 LSB = 1.25mV */
    uint16_t mask_en;         /* 0x06 实时 */
    uint16_t alert_limit;     /* 0x07 实时 */
    int32_t  cached_shunt_lsb;
    int32_t  cached_cur_ma;
    uint16_t fail_streak;
    uint8_t  configured;
    uint8_t  have_data;
    uint8_t  alert_override;
    uint8_t  read_ok;         /* 1=以上 5 个寄存器全部读成功 */
    uint8_t  fail_reg;        /* 首个失败寄存器地址；0xFF=无 */
} DSO_Ina226Debug;

/** 直接读 U10 INA226 寄存器并填充快照；0=全部成功，-1=有失败（看 fail_reg）。 */
int DSO_Ina226_DebugRead(DSO_Ina226Debug *out);

#ifdef __cplusplus
}
#endif

#endif /* DSO_INA226_H */
