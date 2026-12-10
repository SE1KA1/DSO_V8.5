/**
 * @file dso_ina226_u44.c
 * @brief 核心板 U44-INA226 驱动（0x40/20mΩ），结构同 dso_ina226.c（U10 0x41/100mΩ）。
 *
 * 配置：Config 0x4527（AVG=16、1.1ms、连续 shunt+bus）；Alert Limit = DSO_INA226U44_ALERT_LSB(15200, 1.9A)；M/E = 0x8001（SOL + LEN 锁存）。
 * 判警：纯分流阈值分级（AFF 只进 power_ok 不强制等级）；恢复需连续 3 周期 ≤ 恢复线。
 * 每帧独立持锁、等待在锁外；prio3 防 GUI_Init spin 饿死。
 */
#include "dso_ina226_u44.h"
#include "bsp_i2c_ui.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>

#define U44_RETRY_MS   1u

static volatile int32_t s_shunt_lsb = 0;
static volatile uint32_t s_bus_mv = 0;  /* 最近母线电压（mV） */
static volatile uint8_t s_power_ok = 1;
static volatile uint8_t s_level = 0;   /* 分级：0正常 1预警 2告警 3紧急 */
static volatile uint8_t s_have_data = 0; /* 曾读到过有效样本 */
static uint8_t s_configured = 0;
static uint8_t s_normal_count = 0;
static uint16_t s_fail_streak = 0;
static uint8_t s_reported_first = 0;
static uint8_t s_reported_over = 0;

static int u44_wreg16(uint8_t reg, uint16_t val)
{
    uint8_t b[3];
    b[0] = reg;
    b[1] = (uint8_t)(val >> 8);
    b[2] = (uint8_t)(val & 0xFFu);
    return BSP_I2C_UI_WriteRaw(DSO_INA226U44_I2C_ADDR, b, 3u);
}

static int u44_rreg16(uint8_t reg, uint16_t *val)
{
    uint8_t p = reg;
    uint8_t d[2];
    if (val == NULL) return -1;
    if (BSP_I2C_UI_WriteRaw(DSO_INA226U44_I2C_ADDR, &p, 1u) != 0) return -1;
    if (BSP_I2C_UI_ReadRaw(DSO_INA226U44_I2C_ADDR, d, 2u) != 0) return -1;
    *val = (uint16_t)((d[0] << 8) | d[1]);
    return 0;
}

static int u44_read_alert_flag(uint8_t *aff)
{
    uint16_t me = 0;
    if (u44_rreg16(0x06u, &me) != 0) return -1;   /* 读 M/E 亦清锁存 */
    *aff = (me & 0x0010u) ? 1u : 0u;
    return 0;
}

static int u44_read_shunt(uint16_t *v)
{
    return u44_rreg16(0x01u, v);
}

static void u44_measure_once(void)
{
    uint16_t shunt = 0;
    uint16_t bus_raw = 0;
    uint8_t aff = 0u;
    int rc;
    int32_t lsb;
    int32_t mag;
    uint8_t alarm;

    if (!s_configured) {
        BSP_I2C_UI_Lock();
        rc  = u44_wreg16(0x00u, 0x4527u);
        rc |= u44_wreg16(0x07u, (uint16_t)DSO_INA226U44_ALERT_LSB);
        rc |= u44_wreg16(0x06u, 0x8001u);   /* SOL + LEN 锁存 */
        BSP_I2C_UI_Unlock();
        if (rc != 0) {
            ++s_fail_streak;
            return;
        }
        s_configured = 1u;
    }

    BSP_I2C_UI_Lock();
    rc = u44_read_alert_flag(&aff);
    if (rc == 0) {
        rc = u44_read_shunt(&shunt);
    }
    if (rc == 0) {
        rc = u44_rreg16(0x02u, &bus_raw);
    }
    BSP_I2C_UI_Unlock();
    if (rc != 0) {
        if (++s_fail_streak == 10u) {
            printf("[INA226U44] read fail streak=%u\r\n", (unsigned)s_fail_streak);
        }
        return;
    }
    s_fail_streak = 0u;

    lsb = (int32_t)(int16_t)shunt;
    s_shunt_lsb = lsb;
    s_bus_mv = (uint32_t)bus_raw * 5u / 4u;   /* 1 LSB = 1.25mV */
    s_have_data = 1u;
    /* 判警按绝对值：shunt 极性接反时 lsb 为负，若直接用 lsb 比较会
     * 永远不触发过流（U44 实测 -1.26A 仍 lvl=0）。电流方向仍保留在
     * GetCurMa()/遥测里，阈值只看幅值。 */
    mag = (lsb < 0) ? -lsb : lsb;
    /* 分级判警（纯分流阈值，四级，与 U10 一致）；AFF 只作"曾触发"参考不强制
     * 等级（芯片锁存可能残留，真实等级一律按当前分流值定）。
     * 恢复需连续 3 周期正常（软件锁存防抖）。 */
    alarm = (aff != 0u) || (mag > (int32_t)DSO_INA226U44_ALERT_LSB);
    if (mag > (int32_t)DSO_INA226U44_EMERG_LSB) {
        s_level = 3u;
    } else if (mag > (int32_t)DSO_INA226U44_ALERT_LSB) {
        s_level = 2u;
    } else if (mag > (int32_t)DSO_INA226U44_WARN_LSB) {
        s_level = 1u;
    } else {
        s_level = 0u;
    }
    if (alarm) {
        s_power_ok = 0u;
        s_normal_count = 0u;
    } else if (mag <= (int32_t)DSO_INA226U44_RESTORE_LSB) {
        if (++s_normal_count >= 3u) {
            s_power_ok = 1u;
        }
    }

    if (!s_reported_first) {
        s_reported_first = 1u;
        printf("[INA226U44] first ok cur=%ldmA\r\n",
               (long)DSO_Ina226U44_LsbToMa(lsb));
    }
    if (!s_power_ok && !s_reported_over) {
        s_reported_over = 1u;
        printf("[INA226U44] OVER-CURRENT cur=%ldmA\r\n",
               (long)DSO_Ina226U44_LsbToMa(lsb));
    } else if (s_power_ok && s_reported_over) {
        s_reported_over = 0u;
        printf("[INA226U44] current normal again\r\n");
    }
}

static void u44_task(void *pv)
{
    (void)pv;
    printf("[INA226U44] task start (addr=0x%02X, R=%umOhm)\r\n",
           (unsigned)DSO_INA226U44_I2C_ADDR,
           (unsigned)DSO_INA226U44_SHUNT_MOHM);
    for (;;) {
        u44_measure_once();
        vTaskDelay(pdMS_TO_TICKS(DSO_INA226U44_POLL_MS));
    }
}

void DSO_Ina226U44_Init(void)
{
    if (xTaskCreate(u44_task, "Ina44", 512, NULL, 3, NULL) != pdPASS) {
        printf("[BOOT] FAIL Ina44\r\n");
    }
}

uint8_t DSO_Ina226U44_PowerOk(void)
{
    return s_power_ok;
}

int32_t DSO_Ina226U44_LsbToMa(int32_t lsb)
{
    int32_t ma = lsb / (int32_t)DSO_INA226U44_CUR_DIV;
#if DSO_INA226U44_INVERT_SIGN
    ma = -ma;
#endif
    return ma;
}

int32_t DSO_Ina226U44_GetCurMa(void)
{
    return DSO_Ina226U44_LsbToMa(s_shunt_lsb);
}

uint32_t DSO_Ina226U44_GetBusMv(void)
{
    return s_bus_mv;
}

uint8_t DSO_Ina226U44_IsValid(void)
{
    return (s_have_data != 0u && s_fail_streak == 0u) ? 1u : 0u;
}

uint8_t DSO_Ina226U44_GetLevel(void)
{
    return s_level;
}

int DSO_Ina226U44_DebugRead(DSO_Ina226U44Debug *out)
{
    int rc = 0;

    if (out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->fail_reg = 0xFFu;

    BSP_I2C_UI_Lock();
    if (u44_rreg16(0x00u, &out->config) != 0) {
        if (out->fail_reg == 0xFFu) out->fail_reg = 0x00u;
        rc = -1;
    }
    if (u44_rreg16(0x01u, &out->shunt) != 0) {
        if (out->fail_reg == 0xFFu) out->fail_reg = 0x01u;
        rc = -1;
    }
    if (u44_rreg16(0x02u, &out->bus) != 0) {
        if (out->fail_reg == 0xFFu) out->fail_reg = 0x02u;
        rc = -1;
    }
    if (u44_rreg16(0x06u, &out->mask_en) != 0) {
        if (out->fail_reg == 0xFFu) out->fail_reg = 0x06u;
        rc = -1;
    }
    if (u44_rreg16(0x07u, &out->alert_limit) != 0) {
        if (out->fail_reg == 0xFFu) out->fail_reg = 0x07u;
        rc = -1;
    }
    BSP_I2C_UI_Unlock();

    out->read_ok = (rc == 0) ? 1u : 0u;
    out->cached_shunt_lsb = s_shunt_lsb;
    out->cached_cur_ma = DSO_Ina226U44_GetCurMa();
    out->fail_streak = s_fail_streak;
    out->configured = s_configured;
    out->have_data = s_have_data;
    return rc;
}
