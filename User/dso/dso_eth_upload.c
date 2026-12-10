#include "dso_eth_upload.h"
#include "dso_switch_cmd.h"
#include "dso_auth_soft.h"
#include "dso_config.h"
#include "dso_ui_bridge.h"
#include "UI_WaveformCtrl.h"
#include "lwip.h"
#include "ethernetif.h"
#include "lwip/sockets.h"
#include "lwip/netif.h"
#include "lwip/errno.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include <string.h>
#include <stdio.h>

#define ETH_UPLOAD_PORT 5005
#define UDP_TEST_PORT   5006
#define WAVE_STREAM_PORT 5016

static int s_cli=-1, s_srv=-1;
static SemaphoreHandle_t s_mtx;

/* 命令行缓冲：跨 lwip_recv 分片积累，遇 \n 触发一行分发 */
static char s_cmd_line[512];
static int  s_cmd_line_len;

/* ---- 大包回显模式（吞吐测试）：0xE0 0xA5 | <len:4 小端> | <payload len 字节> → 原样回显 ---- */
#define ETH_ECHO_MAGIC0     0xE0u
#define ETH_ECHO_MAGIC1     0xA5u
#define ETH_ECHO_MAX_LEN    (64u * 1024u * 1024u)   /* 64MB 防呆上限 */

typedef enum {
    ETH_ECHO_IDLE = 0,
    ETH_ECHO_MAGIC0_SEEN,
    ETH_ECHO_HEADER,
    ETH_ECHO_STREAM
} EthEchoState;

static EthEchoState s_echo_state = ETH_ECHO_IDLE;
static uint32_t     s_echo_remain = 0;
static uint8_t      s_echo_hdr[4];
static uint8_t      s_echo_hdr_idx = 0;
static uint32_t     s_echo_count = 0;

/* 发送全部字节（lwip_send 可能部分发送——窗口满时返回 < 请求数，必须循环发满）。
 * Stage B 后 socket 是非阻塞的：EWOULDBLOCK 时短暂等待后重试，避免回包被截断。 */
static int eth_send_all(int fd, const char *data, int len)
{
    int off = 0;
    uint32_t stalls = 0u;
    while (off < len) {
        int n = lwip_send(fd, &data[off], (size_t)(len - off), 0);
        if (n > 0) {
            off += n;
            stalls = 0u;
            continue;
        }
        if (n < 0 && (errno == EWOULDBLOCK || errno == EAGAIN)) {
            if (++stalls > 1000u) {
                return -1;   /* peer stopped reading; bound the stall */
            }
            vTaskDelay(pdMS_TO_TICKS(1));
            continue;
        }
        return -1;   /* n==0 无进展 / 真错误 → 中止，防死循环挂死 */
    }
    return 0;
}

static int echo_send_all(int fd, const uint8_t *data, int len)
{
    return eth_send_all(fd, (const char *)data, len);
}

/* 行式命令字节处理（供回显状态机回退调用）。
 * 应答缓冲为**文件级 static**：授权类命令的应答可达数百字节（签名 128 + 公钥 128
 * + DeviceID），放栈上会吃掉任务栈。本文件只有一个命令处理任务，无重入。 */
static char s_reply[DSO_SWITCH_CMD_REPLY_MAX];
#define ETH_LINE_BYTE(c) do { \
    if ((c) == '\n') { \
        char *reply = s_reply; \
        s_cmd_line[s_cmd_line_len] = '\0'; \
        if (DSO_Switch_Cmd_HandleLine(s_cmd_line, reply, sizeof(s_reply), \
                                      DSO_SW_CMD_CH_ETH)) { \
            printf("[SWC] %s -> %s\r\n", s_cmd_line, reply); \
            DSO_ETH_Upload_SendLine(reply); \
        } else { \
            DSO_ETH_Upload_SendLine(s_cmd_line); \
        } \
        s_cmd_line_len = 0; \
    } else if ((c) != '\r') { \
        if (s_cmd_line_len < (int)sizeof(s_cmd_line) - 1) s_cmd_line[s_cmd_line_len++] = (uint8_t)(c); \
    } \
} while (0)

void DSO_ETH_Upload_Init(void){ s_mtx=xSemaphoreCreateMutex(); }

void DSO_ETH_Upload_SendLine(const char *t)
{
    if(s_cli<0||!t) return;
    if(xSemaphoreTake(s_mtx,pdMS_TO_TICKS(10))!=pdTRUE) return;
    size_t n=strlen(t);
    (void)eth_send_all(s_cli,t,(int)n);
    if(n<2||t[n-2]!='\r'||t[n-1]!='\n') (void)eth_send_all(s_cli,"\r\n",2);
    xSemaphoreGive(s_mtx);
}

void DSO_ETH_Upload_Task(void *pv)
{
    (void)pv;
    printf("[ETH] task enter\r\n");
    /* Flash backlight to confirm task entry */
    *(volatile uint32_t*)0x40020418 = (1U<<14); /* PB14 ON */
    for(volatile uint32_t d=0; d<5000000U; d++){}
    *(volatile uint32_t*)0x40020428 = (1U<<14); /* PB14 OFF */
    struct sockaddr_in a,c; socklen_t cl; int r;

    printf("[ETH] LwIP init...\r\n");
    /* PHY needs time to complete auto-negotiation:
     * reference project has 3s osDelay before MX_LWIP_Init. */
    vTaskDelay(pdMS_TO_TICKS(3000));
    MX_LWIP_Init();
    /* RMII pin audit: AF11 must survive the other init modules. */
    printf("[ETH] GPIOA MODER=%08lX AFR0=%08lX AFR1=%08lX\r\n",
           (unsigned long)GPIOA->MODER, (unsigned long)GPIOA->AFR[0],
           (unsigned long)GPIOA->AFR[1]);
    printf("[ETH] GPIOC MODER=%08lX AFR0=%08lX GPIOG MODER=%08lX "
           "AFR1=%08lX\r\n",
           (unsigned long)GPIOC->MODER, (unsigned long)GPIOC->AFR[0],
           (unsigned long)GPIOG->MODER, (unsigned long)GPIOG->AFR[1]);
    {
        struct netif *nf = netif_default;
        printf("[ETH] netif_def=%p up=%d ip=0x%lX\r\n",
               (void*)nf, (int)(nf?netif_is_up(nf):0),
               (unsigned long)(nf?ip4_addr_get_u32(netif_ip4_addr(nf)):0));
    }
    /* 链路诊断：立即查 PHY 应答与 REF_CLK；3s 后（自动协商期）再查 link 状态 */
    ETH_DebugDumpStatus();
    vTaskDelay(pdMS_TO_TICKS(3000));
    printf("[ETH] +3s GPIOA MODER=%08lX AFR0=%08lX AFR1=%08lX "
           "GPIOC MODER=%08lX AFR0=%08lX GPIOG MODER=%08lX AFR1=%08lX\r\n",
           (unsigned long)GPIOA->MODER, (unsigned long)GPIOA->AFR[0],
           (unsigned long)GPIOA->AFR[1],
           (unsigned long)GPIOC->MODER, (unsigned long)GPIOC->AFR[0],
           (unsigned long)GPIOG->MODER, (unsigned long)GPIOG->AFR[1]);
    ETH_DebugDumpStatus();
    vTaskDelay(pdMS_TO_TICKS(2000));

    /* UDP test: send to PC */
//    {
//        struct sockaddr_in dst;
//        memset(&dst,0,sizeof(dst));
//        dst.sin_family=AF_INET;
//        dst.sin_addr.s_addr = PP_HTONL(0xC0A86464U); /* 192.168.100.100 */
//        dst.sin_port = lwip_htons(5005);
//        s_srv=lwip_socket(AF_INET,SOCK_DGRAM,0);
//        printf("[ETH] UDP socket=%d\r\n",s_srv);
//        const char *msg="DSO_UDP_TEST";
//        for(int i=0;i<10;i++){
//            int n=lwip_sendto(s_srv,msg,strlen(msg),0,(struct sockaddr*)&dst,sizeof(dst));
//            printf("[ETH] UDP send#%d ret=%d errno=%d\r\n",i,n,errno);
//            vTaskDelay(pdMS_TO_TICKS(2000));
//        }
//        lwip_close(s_srv);
//    }
    /* TCP server on port 5005 */
    s_srv = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (s_srv < 0) { printf("[ETH] TCP socket fail errno=%d\r\n", errno); goto idle; }
    memset(&a,0,sizeof(a));
    a.sin_family=AF_INET; a.sin_addr.s_addr=INADDR_ANY;
    a.sin_port=lwip_htons(ETH_UPLOAD_PORT);
    if(lwip_bind(s_srv,(struct sockaddr*)&a,sizeof(a))<0){printf("[ETH] bind fail errno=%d\r\n",errno);lwip_close(s_srv);s_srv=-1;goto idle;}
    printf("[ETH] bind :%d OK\r\n",ETH_UPLOAD_PORT);
    if(lwip_listen(s_srv,1)<0){printf("[ETH] listen fail errno=%d\r\n",errno);lwip_close(s_srv);s_srv=-1;goto idle;}
    printf("[ETH] listening :%d\r\n",ETH_UPLOAD_PORT);

#if DSO_AUTH_DEV_SOFTKEY
    /* 上线主动恢复：监听器就绪后，在 ETH_Up 任务上触发一次惰性 EEPROM
     * License 恢复（与 atecc.get_license 同一栈/同一任务，不新增任务/堆）。
     * 有持久化 License 时，模块帧首轮即可为 AUTHORIZED，而不是等平台查询。 */
    {
        DSO_AuthLicense lic;
        (void)DSO_AuthSoft_GetLicense(&lic);
        printf("[ETH] proactive license restore done\r\n");
    }
#endif

    {
        unsigned long nb = 1ul;
        (void)lwip_ioctl(s_srv, FIONBIO, &nb);
    }

    for(;;){
        cl=sizeof(c);
        r=lwip_accept(s_srv,(struct sockaddr*)&c,&cl);
        if(r<0){
            if(errno==EWOULDBLOCK || errno==EAGAIN){
                vTaskDelay(pdMS_TO_TICKS(50));
                continue;
            }
            {
                static int acnt=0;
                if(++acnt%25==0)printf("[ETH] acc errno=%d #%d\r\n",errno,acnt);
            }
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        s_cli=r;
        {
            unsigned long nb = 1ul;
            (void)lwip_ioctl(s_cli, FIONBIO, &nb);
        }
        printf("[ETH] client connected\r\n");
        s_cmd_line_len = 0;
        s_echo_state = ETH_ECHO_IDLE;
        s_echo_remain = 0;
        s_echo_hdr_idx = 0;
        s_echo_count = 0;
        {
          char buf[2048]; int n;
          int echo_err = 0;
          uint32_t last_rx = xTaskGetTickCount();
          for(;;){
            n=lwip_recv(s_cli,buf,sizeof(buf),MSG_DONTWAIT);
            if(n==0) break;                 /* peer FIN */
            if(n<0){
                if(errno==EWOULDBLOCK || errno==EAGAIN){
                    if((xTaskGetTickCount() - last_rx) > pdMS_TO_TICKS(60000u)){
                        printf("[ETH] client idle timeout\r\n");
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(10));
                    continue;
                }
                break;                      /* reset / real error */
            }
            last_rx = xTaskGetTickCount();
            int i = 0;
            while(i < n){
              uint8_t b = (uint8_t)buf[i];

              /* 回显流：整段 bulk 回显，边收边回（发送必须发满，防部分发送丢字节） */
              if(s_echo_state == ETH_ECHO_STREAM){
                uint32_t take = ((uint32_t)(n - i) < s_echo_remain) ? (uint32_t)(n - i) : s_echo_remain;
                if(take > 0){
                  if(echo_send_all(s_cli, (const uint8_t *)&buf[i], (int)take) < 0){ echo_err = 1; break; }
                  i += (int)take;
                  s_echo_remain -= take;
                }
                if(s_echo_remain == 0){
                  s_echo_state = ETH_ECHO_IDLE;
                  /* 诊断：每 25 包打印一次剩余堆，观察内存是否随测试下降 */
                  if((++s_echo_count % 25) == 0){
                    printf("[ETH] echo#%lu heap_free=%lu\r\n",
                           (unsigned long)s_echo_count,
                           (unsigned long)xPortGetFreeHeapSize());
                  }
                }
                continue;
              }

              /* 回显头：收 4 字节 len（小端），回显 magic+len 后进流 */
              if(s_echo_state == ETH_ECHO_HEADER){
                s_echo_hdr[s_echo_hdr_idx++] = b;
                if(s_echo_hdr_idx == 4){
                  static const uint8_t echo_magic[2] = {ETH_ECHO_MAGIC0, ETH_ECHO_MAGIC1};
                  uint32_t len = (uint32_t)s_echo_hdr[0]
                               | ((uint32_t)s_echo_hdr[1] << 8)
                               | ((uint32_t)s_echo_hdr[2] << 16)
                               | ((uint32_t)s_echo_hdr[3] << 24);
                  if(echo_send_all(s_cli, echo_magic, 2) < 0 ||
                     echo_send_all(s_cli, s_echo_hdr, 4) < 0){ echo_err = 1; break; }
                  s_echo_remain = (len <= ETH_ECHO_MAX_LEN) ? len : 0;
                  s_echo_state = ETH_ECHO_STREAM;
                  if(s_echo_remain == 0) s_echo_state = ETH_ECHO_IDLE;
                }
                i++;
                continue;
              }

              /* 已见 0xE0：下字节是 0xA5 → 进头；否则 0xE0 按行式处理 */
              if(s_echo_state == ETH_ECHO_MAGIC0_SEEN){
                if(b == ETH_ECHO_MAGIC1){
                  s_echo_state = ETH_ECHO_HEADER;
                  s_echo_hdr_idx = 0;
                  i++;
                  continue;
                }
                s_echo_state = ETH_ECHO_IDLE;
                ETH_LINE_BYTE(ETH_ECHO_MAGIC0);
                /* fall through：当前字节 b 继续行式 */
              } else if(b == ETH_ECHO_MAGIC0){
                s_echo_state = ETH_ECHO_MAGIC0_SEEN;
                i++;
                continue;
              }

              /* 行式命令处理 */
              ETH_LINE_BYTE(b);
              i++;
            }
            if(echo_err) break;
          }
        }
        printf("[ETH] client disconnected\r\n");
        lwip_close(s_cli); s_cli=-1; vTaskDelay(pdMS_TO_TICKS(100));
    }
idle: for(;;) vTaskDelay(pdMS_TO_TICKS(1000));
}

/* ---- 裸 UDP 带宽测试接收端（PC→STM32，端口 5006）---- */

void DSO_ETH_UDP_RX_Task(void *pv)
{
    struct sockaddr_in laddr;
    struct sockaddr_in raddr;
    socklen_t rl;
    char buf[1472];
    int s;
    uint32_t count = 0;
    uint32_t bytes = 0;
    uint32_t last_status = 0;
    (void)pv;

    /* 等待 LwIP netif up */
    while (netif_default == NULL || !netif_is_link_up(netif_default)) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    s = lwip_socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) {
        printf("[UDP] socket fail errno=%d\r\n", errno);
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    memset(&laddr, 0, sizeof(laddr));
    laddr.sin_family      = AF_INET;
    laddr.sin_addr.s_addr = INADDR_ANY;
    laddr.sin_port        = lwip_htons(UDP_TEST_PORT);
    if (lwip_bind(s, (struct sockaddr *)&laddr, sizeof(laddr)) < 0) {
        printf("[UDP] bind %d fail errno=%d\r\n", UDP_TEST_PORT, errno);
        lwip_close(s);
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    printf("[UDP] RX listening :%d\r\n", UDP_TEST_PORT);

    rl = sizeof(raddr);
    for (;;) {
        int n = lwip_recvfrom(s, buf, sizeof(buf), 0,
                              (struct sockaddr *)&raddr, &rl);
        if (n > 0) {
            /* RST: 复位计数器（每用例开始前由 PC 发送）；GET: 立即回当前计数 */
            if (n >= 3 && memcmp(buf, "RST", 3) == 0) {
                count = 0;
                bytes = 0;
            } else if (n >= 3 && memcmp(buf, "GET", 3) == 0) {
                char sbuf[40];
                int sn = snprintf(sbuf, sizeof(sbuf), "UDP:%lu:%lu\r\n",
                                  (unsigned long)count, (unsigned long)bytes);
                (void)lwip_sendto(s, sbuf, (size_t)sn, 0,
                                  (struct sockaddr *)&raddr, sizeof(raddr));
            } else {
                count++;
                bytes += (uint32_t)n;
            }
        }
        /* 每 1s 向最后发送方回传已收计数（PC 据此算丢包） */
        if ((HAL_GetTick() - last_status) >= 1000) {
            char sbuf[40];
            int sn;
            last_status = HAL_GetTick();
            sn = snprintf(sbuf, sizeof(sbuf), "UDP:%lu:%lu\r\n",
                          (unsigned long)count, (unsigned long)bytes);
            (void)lwip_sendto(s, sbuf, (size_t)sn, 0,
                              (struct sockaddr *)&raddr, sizeof(raddr));
        }
    }
}

void DSO_ETH_UDP_RX_Init(void)
{
    if (xTaskCreate(DSO_ETH_UDP_RX_Task, "UDP_RX", 1024, NULL, 1, NULL) != pdPASS) {
        printf("[BOOT] FAIL UDP_RX\r\n");
    }
}

/* ---- DSOW waveform stream (TCP 5016, Appendix C) -----------------------
 * Encodes the current LCD display frame (UI_Waveform_ReadDisplayUIFrame)
 * into the DSOW binary format used by dsosim/PC clients:
 *   header 38 B | uint16 y_coords[DSO_DISPLAY_WIDTH] | 6 x float32 trailer
 * The PC draws y_coords directly (screen column coordinates).
 */
#define WAVE_HDR_SIZE   38u
#define WAVE_TRL_SIZE   24u
#define WAVE_POINTS     DSO_DISPLAY_WIDTH

static uint32_t wave_crc32_update(uint32_t crc, const uint8_t *data,
                                  uint32_t len)
{
    uint32_t i;
    int k;

    for (i = 0; i < len; i++) {
        crc ^= data[i];
        for (k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

static void wave_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void wave_put_f32(uint8_t *p, float f)
{
    uint32_t v;

    memcpy(&v, &f, sizeof(v));
    wave_put_u32(p, v);
}

static int wave_send_all(int fd, const uint8_t *data, int len)
{
    int off = 0;

    while (off < len) {
        int n = lwip_send(fd, &data[off], (size_t)(len - off), 0);
        if (n <= 0) {
            return -1;
        }
        off += n;
    }
    return 0;
}

static int wave_build(const DSO_UI_Frame *f, uint8_t *buf)
{
    uint32_t n = WAVE_POINTS;
    uint8_t *p = buf;
    uint16_t *samples = (uint16_t *)(buf + WAVE_HDR_SIZE);
    uint8_t *meas = buf + WAVE_HDR_SIZE + n * 2u;
    float lsb = DSO_UI_FrameAdcLsbV(f);
    uint32_t crc;
    uint32_t i;

    memcpy(p, "DSOW", 4u);
    p[4] = 1u;                    /* version */
    p[5] = 0u;                    /* RAW */
    p[6] = 0u;                    /* CH1 */
    p[7] = 8u;                    /* bit width (screen coords) */
    p[8] = 0u;
    p[9] = 0u;
    wave_put_u32(p + 10, (f->sample_rate != 0u) ? f->sample_rate
                                                : (uint32_t)f->effective_sample_rate_hz);
    wave_put_u32(p + 14, f->tb_sec_div_ns);
    wave_put_f32(p + 18, f->tb_time_per_pixel_ns);
    wave_put_u32(p + 22, 0u);     /* trigger index */
    wave_put_u32(p + 26, n);
    wave_put_u32(p + 30, n * 2u);

    for (i = 0; i < n; i++) {
        int16_t y = f->y_coords[i];
        samples[i] = (uint16_t)((y < 0) ? 0 : y);
    }

    wave_put_f32(meas + 0,  f->freq_valid ? f->freq_hz : 0.0f);
    wave_put_f32(meas + 4,  (float)f->vpp * lsb);
    wave_put_f32(meas + 8,  f->vrms * lsb);
    wave_put_f32(meas + 12, f->duty_cycle);
    wave_put_f32(meas + 16, (float)f->vmin * lsb);
    wave_put_f32(meas + 20, (float)f->vmax * lsb);

    crc = 0xFFFFFFFFu;
    crc = wave_crc32_update(crc, p, 34u);
    crc = wave_crc32_update(crc, p + WAVE_HDR_SIZE, n * 2u + WAVE_TRL_SIZE);
    crc ^= 0xFFFFFFFFu;
    wave_put_u32(p + 34, crc);

    return (int)(WAVE_HDR_SIZE + n * 2u + WAVE_TRL_SIZE);
}

static void DSO_ETH_WaveStream_Task(void *pv)
{
    struct sockaddr_in addr;
    /* DSO_UI_Frame is ~6 KB; keep it and the frame buffer out of the task
     * stack (the original 8 KB stack overflowed and also disturbed the
     * control channel). */
    static DSO_UI_Frame s_wave_frame;
    static uint8_t s_wave_buf[WAVE_HDR_SIZE + WAVE_POINTS * 2u +
                              WAVE_TRL_SIZE];
    uint8_t *buf = s_wave_buf;
    DSO_UI_Frame *frame = &s_wave_frame;
    int srv;
    (void)pv;

    while (netif_default == NULL || !netif_is_link_up(netif_default)) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }

    srv = lwip_socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) {
        printf("[WAVE] socket fail errno=%d\r\n", errno);
        vTaskDelete(NULL);
        return;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = lwip_htons(WAVE_STREAM_PORT);
    if (lwip_bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        lwip_listen(srv, 1) < 0) {
        printf("[WAVE] bind/listen %d fail errno=%d\r\n", WAVE_STREAM_PORT, errno);
        lwip_close(srv);
        vTaskDelete(NULL);
        return;
    }
    printf("[WAVE] DSOW stream listening :%d\r\n", WAVE_STREAM_PORT);

    for (;;) {
        int cli = lwip_accept(srv, NULL, NULL);
        if (cli < 0) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        printf("[WAVE] PC connected\r\n");
        for (;;) {
            int len;

            UI_Waveform_ReadDisplayUIFrame(frame);
            len = wave_build(frame, buf);
            if (wave_send_all(cli, buf, len) != 0) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        printf("[WAVE] PC disconnected\r\n");
        lwip_close(cli);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

void DSO_ETH_WaveStream_Init(void)
{
    if (xTaskCreate(DSO_ETH_WaveStream_Task, "WaveTx", 1024, NULL, 2, NULL)
            != pdPASS) {
        printf("[BOOT] FAIL WaveTx\r\n");
    }
}
