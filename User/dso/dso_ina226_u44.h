/**
 * @file dso_ina226_u44.h
 * @brief 核心板 U44-INA226AIDGSR 电流监测（软件 I2C 0x40，20mΩ 检流电阻）。
 *
 * 与过桥板 U10(0x41/100mΩ, dso_ina226.c) 同型号第二实例：同一 PB7/PB8 总线，
 * 独立 1s 采样任务 + 过流判警（纯分流阈值分级，迟滞×4/5；AFF 只作触发参考）。
 * 数据面见 module_telemetry/packet_specs/05_ina226_u44.md。
 */
#ifndef DSO_INA226_U44_H
#define DSO_INA226_U44_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define DSO_INA226U44_I2C_ADDR      0x40u
#define DSO_INA226U44_SHUNT_MOHM    20u
/** 电流换算除数：1 LSB=2.5µV，cur[mA]=lsb/(R[mΩ]×2/5)。
 *  20mΩ→8；若硬件改 200mΩ→80（阈值 LSB 另需按电流重算）。 */
#define DSO_INA226U44_CUR_DIV       (DSO_INA226U44_SHUNT_MOHM * 2u / 5u)

/** 硬件 IN+/IN- 反接（实测 raw shunt 为负）：1=软件输出取反。
 *  只影响电流输出；原始寄存器/诊断仍保留负号。硬件修好后改 0。 */
#define DSO_INA226U44_INVERT_SIGN   1

/**
 * 过流告警分级阈值（分流 LSB，1 LSB=2.5µV）。
 * 20mΩ（原理图确认）：FPGA 核心板总电流实测约 1.26–1.37A。
 * 按旧 U44 160mA/118mA 的 1.36× 余量，额定取 1.9A（15200 LSB）：
 *   预警 85% = 1.615A = 12920 LSB；告警 100% = 1.9A = 15200 LSB；
 *   紧急 150% = 2.85A = 22800 LSB；恢复 80% = 1.52A = 12160 LSB。
 * ALERT 引脚芯片限值同告警线 15200。
 * 若 FPGA 核心板规格变化，按 0.125mA/LSB 重算这些 LSB。
 */
#define DSO_INA226U44_WARN_LSB      12920
#define DSO_INA226U44_ALERT_LSB     15200
#define DSO_INA226U44_EMERG_LSB     22800
/** 恢复迟滞下限 = 告警线×4/5（15200×4/5=12160 LSB=1.52A） */
#define DSO_INA226U44_RESTORE_LSB   (DSO_INA226U44_ALERT_LSB * 4 / 5)
#define DSO_INA226U44_POLL_MS       1000u

void DSO_Ina226U44_Init(void);          /* 创建 1s 采样任务（prio 3） */

/** 电源/电流正常（未过流）。过流→0。 */
uint8_t DSO_Ina226U44_PowerOk(void);

/** 最近电流（mA）。默认按 DSO_INA226U44_INVERT_SIGN 软件取反为正；
 *  原始寄存器值仍可用 DSO_Ina226U44_LsbToMa() 前的 shunt 查看。 */
int32_t DSO_Ina226U44_GetCurMa(void);

/** 最近母线电压（mV，INA226 0x02，1 LSB=1.25mV）；从未成功时为 0。 */
uint32_t DSO_Ina226U44_GetBusMv(void);

/** 真实有效标志：曾成功读取且最近一次也成功（have_data && fail_streak==0）。 */
uint8_t DSO_Ina226U44_IsValid(void);

/** 原始 shunt LSB → mA，并按 DSO_INA226U44_INVERT_SIGN 处理方向。 */
int32_t DSO_Ina226U44_LsbToMa(int32_t lsb);

/**
 * 电流告警等级（声光联动四级，按 |lsb|）：
 *   0=正常(≤1.615A) 1=预警(>1.615A) 2=告警(>1.9A) 3=紧急(>2.85A)
 * 读失败时保留上次判定。
 */
uint8_t DSO_Ina226U44_GetLevel(void);

/**
 * 临时诊断快照（ina.get 命令用）。
 * 前 5 个字段是本次直接读寄存器的实时值；其余是 1s 采样任务缓存。
 * 注意：读 0x06(MASK/ENABLE) 会清 ALERT 锁存。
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
    uint8_t  read_ok;         /* 1=以上 5 个寄存器全部读成功 */
    uint8_t  fail_reg;        /* 首个失败寄存器地址；0xFF=无 */
} DSO_Ina226U44Debug;

/** 直接读 U44 INA226 寄存器并填充快照；0=全部成功，-1=有失败（看 fail_reg）。 */
int DSO_Ina226U44_DebugRead(DSO_Ina226U44Debug *out);

#ifdef __cplusplus
}
#endif

#endif /* DSO_INA226_U44_H */
