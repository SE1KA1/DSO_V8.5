/**
 * @file dso_sht40.h
 * @brief 过桥�? SHT40-AD1B-R2 温湿度传感器驱动（软�? I2C，PB7=SDA/PB8=SCL，与 PCAL6524 同总线）�?
 *
 * 1s 周期读一次温湿度，缓存最新值供协议应答；温度 > DSO_SHT40_ALARM_HI_CENTI 时
 * 通过 DSO_Sht40_HiAlarm() 置位 LED3(bit2) ALARM。湿度同帧读取并缓存，供上报使用。
 */
#ifndef DSO_SHT40_H
#define DSO_SHT40_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** SHT40 I2C 7-bit 地址 */
#define DSO_SHT40_I2C_ADDR          0x44u

/** 高精度测量命令：�? T+RH，t_meas typ 8.2ms（预�? 15ms�? */
#define DSO_SHT40_CMD_MEASURE_HIGH  0xFDu

/** 测量等待毫秒�?> SHT40 高精�? t_meas max�? */
#define DSO_SHT40_MEASURE_DELAY_MS  15u

/** 采样周期 */
#define DSO_SHT40_POLL_MS           1000u

/** 高温报警阈值（百分之一 ℃）�?6000 = 60.00 ℃。温度严格大于此值报警�? */
#define DSO_SHT40_ALARM_HI_CENTI    6000

/** 温度预警阈值：58.00℃（上限-2℃，声光联动文档语义） */
#define DSO_SHT40_WARN_CENTI        5800

/** 温度紧急阈值：65.00℃（上限+5℃，文档"超限5℃以上=高危"） */
#define DSO_SHT40_EMERG_CENTI       6500

/** 连续失败超过该次数标记无效（temp_ok=0），此后每次成功自动恢复 */
#define DSO_SHT40_FAIL_INVALID_N    10u

/**
 * 创建 1s 采样任务（须在调度器启动前调用，�? DSO_Switch_Cmd_Init 同级）�?
 */
void DSO_Sht40_Init(void);

/**
 * 最新温度（十分之一 ℃，如 245 = 24.5 ℃）。传感器从未成功时为 0。
 */
int32_t DSO_Sht40_GetTempDezi(void);

/**
 * 最新相对湿度（百分之一 %RH，如 4523 = 45.23 %RH）。已按器件规格钳位 0..100%。
 * 传感器从未成功时为 0（配合 DSO_Sht40_IsValid() 判读有效性）。
 */
int32_t DSO_Sht40_GetRhCenti(void);

/**
 * 传感器有效（最近一次读取成功且未超连续失败阈值）�?
 */
uint8_t DSO_Sht40_IsValid(void);

/**
 * 高温报警：有效且温度 > DSO_SHT40_ALARM_HI_CENTI。返�? 1=报警�?
 */
uint8_t DSO_Sht40_HiAlarm(void);

/**
 * 温度告警等级（声光联动四级）：
 *   0=正常(≤58℃) 1=预警(>58℃) 2=超限(>60℃) 3=紧急(>65℃)
 * 传感器无效时返回 0（避免误报）。
 */
uint8_t DSO_Sht40_GetLevel(void);

/**
 * 临时诊断快照（sht.get 命令用）：最近一次成功测量的原始 16 位值和换算值。
 * raw_t/raw_rh 为 SHT40 的 T/RH 原始计数；temp_centi/rh_centi 为换算结果。
 */
typedef struct {
    uint16_t raw_t;
    uint16_t raw_rh;
    int32_t  temp_centi;   /* 百分之一 ℃ */
    int32_t  temp_dezi;    /* 十分之一 ℃（上报值） */
    int32_t  rh_centi;     /* 百分之一 %RH */
    uint8_t  valid;        /* 最近一次有效 */
    uint8_t  fail_streak;  /* 连续失败次数 */
    uint8_t  have_data;    /* 上电后是否曾成功 */
} DSO_Sht40Debug;

/** 读取缓存快照（不触发 I2C 测量）；out 为空则忽略。 */
void DSO_Sht40_DebugRead(DSO_Sht40Debug *out);

#ifdef __cplusplus
}
#endif

#endif /* DSO_SHT40_H */
