/**
 * @file dso_module_upload.c
 * @brief module_telemetry 各模块周期/事件上报（spec-00 信封，自持 TCP 客户端）。
 *
 * 本模块自带一条 TCP 客户端连接（服务器 IP/端口见 fmc16_conf.h，
 * 默认 192.168.100.100:5005），不依赖 dso_fmc_telemetry 的连接状态。
 *
 * 已接入：
 *  - sht40      1s 周期 data + sensor_lost 事件（读 dso_sht40 缓存）
 *  - ina226_u10 1s 周期 data + overcurrent/recovered 事件（读 dso_ina226 缓存）
 * 后续模块（pcal6524/ina226_u44/bgm_x/watchdog）在本任务扩展，模式相同。
 */
#include "dso_module_upload.h"
#include "dso_sht40.h"
#include "dso_ina226.h"
#include "dso_ina226_u44.h"
#include "dso_switch_panel.h"
#include "dso_switch_cmd.h"
#include "dso_freq_meter.h"
#include "dso_acq.h"
#include "dso_watchdog.h"
#include "dso_atecc608b.h"
#include "dso_config.h"
#include "dso_auth_soft.h"
#include "bsp_pcal6524.h"
#include "fmc16_conf.h"
#include "lwip/sockets.h"
#include "lwip/netif.h"
#include "lwip/errno.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "bsp.h"
#include <string.h>
#include <stdio.h>

#define MUP_TASK_STACK    1024
#define MUP_RECONNECT_MS  500U
#define MUP_PERIOD_MS     1000U

static int s_fd = -1;
static SemaphoreHandle_t s_mtx;
static uint32_t s_seq = 0;

static void up_lock(void)
{
    if (s_mtx != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        (void)xSemaphoreTake(s_mtx, portMAX_DELAY);
    }
}

static void up_unlock(void)
{
    if (s_mtx != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        (void)xSemaphoreGive(s_mtx);
    }
}

static void up_disconnect(void)
{
    if (s_fd >= 0) {
        lwip_close(s_fd);
        s_fd = -1;
    }
}

static uint32_t s_fail_cnt = 0;

static void up_connect(void)
{
    struct sockaddr_in a;
    ip4_addr_t ip;

    up_disconnect();
    s_fd = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (s_fd < 0) {
        if ((++s_fail_cnt % 20u) == 1u) {
            printf("[MUPL] socket fail errno=%d\r\n", errno);
        }
        return;
    }
    IP4_ADDR(&ip, FMC_TEL_SERVER_IP0, FMC_TEL_SERVER_IP1,
             FMC_TEL_SERVER_IP2, FMC_TEL_SERVER_IP3);
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = ip4_addr_get_u32(&ip);
    a.sin_port = lwip_htons(FMC_TEL_SERVER_PORT);
    if (lwip_connect(s_fd, (struct sockaddr *)&a, sizeof(a)) < 0) {
        if ((++s_fail_cnt % 20u) == 1u) {
            printf("[MUPL] connect fail errno=%d\r\n", errno);
        }
        up_disconnect();
        return;
    }
    s_fail_cnt = 0u;
    printf("[MUPL] connected to server\r\n");
}

/* 发一行（自动补 CRLF；断连即断开重连由主循环负责） */
static void up_send_line(const char *line)
{
    int n, off = 0;

    if (s_fd < 0 || line == NULL) {
        return;
    }
    up_lock();
    n = (int)strlen(line);
    while (off < n) {
        int w = lwip_send(s_fd, line + off, (size_t)(n - off), 0);
        if (w <= 0) {
            up_disconnect();
            break;
        }
        off += w;
    }
    if (off > 0 && s_fd >= 0) {
        (void)lwip_send(s_fd, "\r\n", 2, 0);
    }
    up_unlock();
}

/* YDS1-5 逻辑点亮掩码（2026-11-24 重新分配；硬件低电平点亮，本处 1=亮）：
 *   YDS1 红 = 报警灯：max(温度, U10, U44) 的等级 1/2/3
 *             → 500/250/100 ms 半周期闪烁（温/流同时告警取更高一级）
 *   YDS2 绿 = 温度正常常亮（SHT40 有效且 level=0）
 *   YDS3 蓝 = 电流正常常亮（至少一路电流传感器有效，且有效通道都 level=0）
 *   YDS4 橙 = 心跳灯 1 Hz（500 ms 亮 / 500 ms 灭）
 *   YDS5 青 = USB 活动（5 s 内收到过串口行）
 * 传感器全部无效时对应的"正常"灯熄灭：无法确认正常，不亮绿/蓝。
 */
static uint8_t mup_yds_state(void)
{
    uint32_t t = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint8_t cur_lv = DSO_Ina226_GetLevel();
    uint8_t u44_lv = DSO_Ina226U44_GetLevel();
    uint8_t tmp_lv = DSO_Sht40_GetLevel();
    uint8_t lv;
    uint8_t m = 0u;
    uint32_t half;

    if (u44_lv > cur_lv) {
        cur_lv = u44_lv;
    }
    lv = (tmp_lv > cur_lv) ? tmp_lv : cur_lv;

    /* YDS1 红：报警闪烁，温度与电流取最高等级 */
    if (lv > 0u) {
        half = (lv == 1u) ? 500u : (lv == 2u) ? 250u : 100u;
        if (((t / half) & 1u) == 0u) {
            m |= 0x01u;
        }
    }
    /* YDS2 绿：温度正常 */
    if (DSO_Sht40_IsValid() && tmp_lv == 0u) {
        m |= 0x02u;
    }
    /* YDS3 蓝：电流正常（至少一路有效；只有全部无效才熄灭） */
    if ((DSO_Ina226_IsValid() || DSO_Ina226U44_IsValid()) && cur_lv == 0u) {
        m |= 0x04u;
    }
    /* YDS4 橙：心跳灯 1 Hz */
    if (((t / 500u) & 1u) == 0u) {
        m |= 0x08u;
    }
    /* YDS5 青：USB 活动 */
    if (DSO_Switch_UsbActive()) {
        m |= 0x10u;
    }
    return m;
}

/* spec-00 信封组装并发一行（type: module.data / module.event） */
static void mup_send(const char *module, const char *type, const char *data_json)
{
    char buf[512];
    int n;

    n = snprintf(buf, sizeof(buf),
                 "{\"ver\":\"1.0\",\"type\":\"%s\",\"module\":\"%s\","
                 "\"seq\":%lu,\"ts_ms\":%lu,\"data\":%s}",
                 type, module, (unsigned long)(++s_seq),
                 (unsigned long)(xTaskGetTickCount() * portTICK_PERIOD_MS),
                 data_json);
    if (n > 0 && n < (int)sizeof(buf)) {
        up_send_line(buf);
    }
}

/* ---- 主循环：连接维护 + 每 1s 周期上报 + 边沿事件 ---- */

static void mup_task(void *pv)
{
    uint8_t prev_sht_ok = 1u;
    uint8_t prev_over = 0u;
    uint8_t prev_atecc_fail = 0u;
    uint8_t last_state = 0u;   /* 0=未连接 1=已连接 */
    (void)pv;

    printf("[MUPL] task start\r\n");
    for (;;) {
        uint8_t state;
        /* 等 LwIP netif 出现即可（MX_LWIP_Init 后）；link-up 标志本固件未必置位，
         * 故不依赖它——connect 失败会每 500ms 重试直到服务器就绪 */
        if (netif_default == NULL) {
            vTaskDelay(pdMS_TO_TICKS(MUP_RECONNECT_MS));
            continue;
        }
        state = (s_fd >= 0) ? 1u : 0u;
        if (state != last_state) {
            if (state == 1u) {
                printf("[MUPL] link up\r\n");
            }
            last_state = state;
        }
        if (s_fd < 0) {
            up_connect();
            vTaskDelay(pdMS_TO_TICKS(MUP_RECONNECT_MS));
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(MUP_PERIOD_MS));
        if (s_fd < 0) {
            continue;
        }

        /* 模块 1：atecc608b（密码芯片身份/授权状态；只读） */
        {
            char js[288];
            char did[DSO_DEVICE_ID_LEN + 1u];
            char ser4[9];
            DSO_Atecc608b_Status ast;
#if DSO_AUTH_DEV_SOFTKEY
            /* DEV 软件后端在设备侧验过 License 后上报 AUTHORIZED（只上报，不拦截操作） */
            const char *login = DSO_AuthSoft_LoginState();
#else
            const char *login = "LOGGED_OUT";
#endif

            DSO_Atecc608b_GetStatus(&ast);
            (void)DSO_Atecc608b_DeviceId16(did);
            /* serial4 = SN[0..3]，spec 要求 ≤8 字符小写 hex */
            (void)snprintf(ser4, sizeof(ser4), "%02x%02x%02x%02x",
                           (unsigned)ast.serial4[0], (unsigned)ast.serial4[1],
                           (unsigned)ast.serial4[2], (unsigned)ast.serial4[3]);
            if (ast.present != 0u) {
                snprintf(js, sizeof(js),
                         "{\"present\":1,\"comm_ok\":%u,\"device_id\":\"%s\","
                         "\"chip_info\":{\"serial4\":\"%s\",\"part\":\"608B\","
                         "\"rev\":\"%02x%02x%02x%02x\",\"lock_config\":%u,\"lock_data\":%u},"
                         "\"login_state\":\"%s\",\"fail_cnt\":%u}",
                         (unsigned)ast.comm_ok, did, ser4,
                         (unsigned)ast.rev[0], (unsigned)ast.rev[1],
                         (unsigned)ast.rev[2], (unsigned)ast.rev[3],
                         (unsigned)ast.lock_config, (unsigned)ast.lock_data,
                         login, (unsigned)ast.fail_cnt);
            } else {
                snprintf(js, sizeof(js),
                         "{\"present\":0,\"comm_ok\":%u,\"device_id\":\"%s\","
                         "\"login_state\":\"%s\",\"fail_cnt\":%u}",
                         (unsigned)ast.comm_ok, did, login, (unsigned)ast.fail_cnt);
            }
            mup_send("atecc608b", "module.data", js);
            /* tamper 事件：连续读失败越过阈值才报（单次抖动不误报） */
            if (prev_atecc_fail < DSO_ATECC_TAMPER_FAIL &&
                ast.fail_cnt >= DSO_ATECC_TAMPER_FAIL) {
                mup_send("atecc608b", "module.event",
                         "{\"event\":\"tamper\",\"level\":\"warning\","
                         "\"detail\":\"ATECC consecutive comm failures\"}");
            }
            prev_atecc_fail = ast.fail_cnt;
        }

        /* 模块 3：sht40（温度 + 湿度） */
        {
            char js[192];
            uint8_t ok = DSO_Sht40_IsValid();
            snprintf(js, sizeof(js),
                     "{\"temp_dezi\":%ld,\"rh_centi\":%ld,\"temp_ok\":%u,"
                     "\"hi_alarm\":%u,\"level\":%u,"
                     "\"warn_dezi\":%d,\"alert_dezi\":%d,\"emerg_dezi\":%d}",
                     (long)DSO_Sht40_GetTempDezi(),
                     (long)DSO_Sht40_GetRhCenti(),
                     (unsigned)ok,
                     (unsigned)DSO_Sht40_HiAlarm(),
                     (unsigned)DSO_Sht40_GetLevel(),
                     (int)(DSO_SHT40_WARN_CENTI / 10),
                     (int)(DSO_SHT40_ALARM_HI_CENTI / 10),
                     (int)(DSO_SHT40_EMERG_CENTI / 10));
            mup_send("sht40", "module.data", js);
            if (prev_sht_ok && !ok) {
                mup_send("sht40", "module.event",
                         "{\"event\":\"sensor_lost\",\"level\":\"warning\","
                         "\"detail\":\"10 consecutive read fails\"}");
            }
            prev_sht_ok = ok;
        }

        /* 模块 4：ina226_u10（测量 + 运行时阈值，便于后端算余量） */
        {
            char js[192];
            uint8_t ok = DSO_Ina226_PowerOk();
            uint8_t over = (ok == 0u) ? 1u : 0u;
            uint8_t valid = DSO_Ina226_IsValid();
            int warn_ma = 0;
            int alert_ma = 0;
            int emerg_ma = 0;

            DSO_Ina226_GetLevelsMa(&warn_ma, &alert_ma, &emerg_ma);
            snprintf(js, sizeof(js),
                     "{\"cur_ma\":%ld,\"over_cur\":%u,\"valid\":%u,"
                     "\"level\":%u,\"bus_mv\":%lu,"
                     "\"warn_ma\":%d,\"alert_ma\":%d,\"emerg_ma\":%d,"
                     "\"restore_ma\":%d}",
                     (long)DSO_Ina226_GetCurMa(), (unsigned)over,
                     (unsigned)valid,
                     (unsigned)DSO_Ina226_GetLevel(),
                     (unsigned long)DSO_Ina226_GetBusMv(),
                     warn_ma, alert_ma, emerg_ma,
                     alert_ma * 4 / 5);
            mup_send("ina226_u10", "module.data", js);
            if (!prev_over && over) {
                mup_send("ina226_u10", "module.event",
                         "{\"event\":\"overcurrent\",\"level\":\"warning\","
                         "\"detail\":\"shunt over limit\"}");
            } else if (prev_over && !over) {
                mup_send("ina226_u10", "module.event",
                         "{\"event\":\"recovered\",\"level\":\"info\","
                         "\"detail\":\"current back to normal\"}");
            }
            prev_over = over;
        }

        /* 模块 5：ina226_u44（核心板 U44，0x40/20mΩ） */
        {
            char js[192];
            uint8_t ok44 = DSO_Ina226U44_PowerOk();
            uint8_t over44 = (ok44 == 0u) ? 1u : 0u;
            uint8_t valid44 = DSO_Ina226U44_IsValid();
            snprintf(js, sizeof(js),
                     "{\"cur_ma\":%ld,\"over_cur\":%u,\"valid\":%u,"
                     "\"level\":%u,\"bus_mv\":%lu,"
                     "\"warn_ma\":%d,\"alert_ma\":%d,\"emerg_ma\":%d,"
                     "\"restore_ma\":%d}",
                     (long)DSO_Ina226U44_GetCurMa(), (unsigned)over44,
                     (unsigned)valid44,
                     (unsigned)DSO_Ina226U44_GetLevel(),
                     (unsigned long)DSO_Ina226U44_GetBusMv(),
                     (int)(DSO_INA226U44_WARN_LSB / DSO_INA226U44_CUR_DIV),
                     (int)(DSO_INA226U44_ALERT_LSB / DSO_INA226U44_CUR_DIV),
                     (int)(DSO_INA226U44_EMERG_LSB / DSO_INA226U44_CUR_DIV),
                     (int)((DSO_INA226U44_ALERT_LSB * 4 / 5) /
                           DSO_INA226U44_CUR_DIV));
            mup_send("ina226_u44", "module.data", js);
        }

        /* 模块 6：bgm_adc_dac（频率计快照 + 采样运行态） */
        {
            char js[320];
            DSO_FreqMeterSnapshot fs;
            if (DSO_FreqMeter_GetSnapshot(&fs)) {
                snprintf(js, sizeof(js),
                         "{\"freq_valid\":%u,\"freq_state\":%u,"
                         "\"freq_millihz\":%lu,\"gate_us\":%lu,"
                         "\"edge_count\":%lu,\"ref_ticks\":%lu,"
                         "\"overflow_count\":%lu,\"last_edge_age_ms\":%lu,"
                         "\"overrange\":%u,\"sample_format\":%u,"
                         "\"sample_rate\":%lu,\"overrun_count\":%lu}",
                         (unsigned)(fs.valid ? 1u : 0u), (unsigned)fs.state,
                         (unsigned long)fs.freq_millihz,
                         (unsigned long)fs.gate_us,
                         (unsigned long)fs.edge_count,
                         (unsigned long)fs.ref_ticks,
                         (unsigned long)fs.overflow_count,
                         (unsigned long)fs.last_edge_age_ms,
                         (unsigned)(fs.overrange ? 1u : 0u),
                         (unsigned)DSO_Acq_GetSampleFormat(),
                         (unsigned long)DSO_Acq_GetSampleRate(),
                         (unsigned long)DSO_Acq_GetOverrunCount());
            } else {
                snprintf(js, sizeof(js),
                         "{\"freq_valid\":0,\"freq_state\":0,\"freq_millihz\":0,"
                         "\"gate_us\":0,\"edge_count\":0,\"ref_ticks\":0,"
                         "\"overflow_count\":0,\"last_edge_age_ms\":0,"
                         "\"overrange\":0,\"sample_format\":%u,"
                         "\"sample_rate\":%lu,\"overrun_count\":%lu}",
                         (unsigned)DSO_Acq_GetSampleFormat(),
                         (unsigned long)DSO_Acq_GetSampleRate(),
                         (unsigned long)DSO_Acq_GetOverrunCount());
            }
            mup_send("bgm_adc_dac", "module.data", js);
        }

        /* 模块 8：watchdog（SP706T 喂狗/复位原因） */
        {
            char js[192];
            snprintf(js, sizeof(js),
                     "{\"feed_en\":%u,\"kick_count\":%lu,\"pfo\":%u,"
                     "\"reset_cause\":%u,\"uptime_ms\":%lu}",
                     (unsigned)DSO_WDOG_FEED_PB9,
                     (unsigned long)DSO_Watchdog_GetKickCount(),
                     (unsigned)DSO_Watchdog_Pfo(),
                     (unsigned)DSO_Watchdog_ResetCause(),
                     (unsigned long)(xTaskGetTickCount() * portTICK_PERIOD_MS));
            mup_send("watchdog", "module.data", js);
        }

        /* 模块 2：pcal6524（开关位图 + YDS 实际状态 + 心跳 + 静音/总等级） */
        {
            char js[192];
            uint16_t sw = DSO_Switch_GetBitmap();
            uint8_t yds = mup_yds_state();
            uint8_t eth = (netif_default != NULL &&
                           netif_is_up(netif_default)) ? 1u : 0u;
            uint8_t al = DSO_Ina226_GetLevel();
            uint8_t lv44 = DSO_Ina226U44_GetLevel();
            uint8_t lvT = DSO_Sht40_GetLevel();

            if (lv44 > al) {
                al = lv44;
            }
            if (lvT > al) {
                al = lvT;
            }
            snprintf(js, sizeof(js),
                     "{\"sw\":%u,\"yds\":%u,\"eth_link\":%u,\"usb_active\":%u,"
                     "\"hb_tick\":%lu,\"buzzer_mute\":%u,\"alarm_level\":%u}",
                     (unsigned)sw, (unsigned)yds, (unsigned)eth,
                     (unsigned)((yds & 0x10u) ? 1u : 0u),
                     (unsigned long)(((uint32_t)xTaskGetTickCount() *
                                      portTICK_PERIOD_MS) / 500u),
                     (unsigned)DSO_Switch_BuzzerMute(), (unsigned)al);
            mup_send("pcal6524", "module.data", js);
        }
    }
}

/* YDS 硬件点灯任务（100ms 刷新：爆闪 100ms 半周期需 ≥100ms 粒度） */
static void mup_yds_task(void *pv)
{
    (void)pv;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100u));
        (void)BSP_PCAL6524_WriteP2Leds(mup_yds_state());
    }
}

/* 蜂鸣器节奏引擎（100ms 粒度，驱动 U10 ALERT 通断）：
 *   等级 = max(U10 电流, U44 电流, SHT40 温度) —— 温度报警与电流报警
 *   同级联动、不同级取更严重者（温度报警也走同一蜂鸣硬件）。
 *   level0/静音: 停（限值=0x7FFF 抑制）
 *   level1 预警: 响 250ms → 停 1750ms（2s 周期）
 *   level2 告警: 响 250ms → 停 250ms（500ms 周期，与快闪同步）
 *   level3 紧急: 响 100ms → 停 100ms（200ms 周期，与爆闪同步）
 * 响窗口把 U10 ALERT_LIMIT 压到 200 LSB 强制触发；停窗口置 0x7FFF 并清锁存。
 */
#define BUZ_TRIG_LSB   200u
#define BUZ_SUPPRESS   0x7FFFu

static void mup_buz_task(void *pv)
{
    (void)pv;
    for (;;) {
        uint32_t t = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
        uint8_t lv = DSO_Ina226_GetLevel();
        uint8_t lv44 = DSO_Ina226U44_GetLevel();
        uint8_t lvT = DSO_Sht40_GetLevel();
        uint8_t on = 0u;
        if (lv44 > lv) {
            lv = lv44;
        }
        if (lvT > lv) {
            lv = lvT;
        }
        if (!DSO_Switch_BuzzerMute()) {
            if (lv == 1u) {
                on = ((t % 2000u) < 250u) ? 1u : 0u;
            } else if (lv == 2u) {
                on = ((t % 500u) < 250u) ? 1u : 0u;
            } else if (lv == 3u) {
                on = ((t % 200u) < 100u) ? 1u : 0u;
            }
        }
        if (on) {
            DSO_Ina226_SetAlertLimit(BUZ_TRIG_LSB);
        } else {
            DSO_Ina226_SetAlertLimit(BUZ_SUPPRESS);
            DSO_Ina226_ClearAlertLatch();
        }
        vTaskDelay(pdMS_TO_TICKS(100u));
    }
}

void DSO_ModuleUpload_Init(void)
{
    if (s_mtx == NULL) {
        s_mtx = xSemaphoreCreateMutex();
    }
    if (xTaskCreate(mup_task, "MUpTcp", MUP_TASK_STACK, NULL, 3, NULL) != pdPASS) {
        printf("[BOOT] FAIL MUpTcp\r\n");
    }
    if (xTaskCreate(mup_yds_task, "MUpYds", 512, NULL, 3, NULL) != pdPASS) {
        printf("[BOOT] FAIL MUpYds\r\n");
    }
    if (xTaskCreate(mup_buz_task, "MUpBuz", 512, NULL, 3, NULL) != pdPASS) {
        printf("[BOOT] FAIL MUpBuz\r\n");
    }
}
