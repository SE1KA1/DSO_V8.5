/**
 * @file main.c
 * @brief Lab21: SPI4 master to the XO2 FPGA link (STM32 side).
 *
 * Pin map (control board, schematic nets):
 *   PE2  SPI4_SCK   AF5   -> XO2 SCK
 *   PE3  SPI4_INT0  GPIO in, pull-up <- XO2 interrupt / ready
 *   PE4  SPI4_NSS   GPIO out, active low -> XO2 CS#
 *   PE5  SPI4_MISO  AF5   <- XO2 DO
 *   PE6  SPI4_MOSI  AF5   -> XO2 DI
 *
 * IMPORTANT
 *   - PE2..PE6 are shared with the FMC16 data bus used by Lab22.  Never
 *     enable FMC16 and SPI4 at the same time (see the pin-conflict table).
 *   - The XO2 SPI-slave bitstream is NOT part of this lab.  Without it the
 *     lab validates the STM32 side with a PE5<->PE6 loopback jumper and
 *     exercises the command/register protocol the XO2 side can implement
 *     later.
 *
 * Protocol frame (one SPI transaction, full duplex):
 *   request : A5 cmd addr len  data[len]  crc8
 *   response: 5A cmd addr len  data[len]  crc8
 *   crc8    : poly 0x07, init 0x00, MSB first, covers all preceding bytes.
 */

#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_uart.h"
#include "bsp_delay.h"

#include <stdio.h>
#include <string.h>

#define LAB21_SCK_PORT      GPIOE
#define LAB21_SCK_PIN       GPIO_PIN_2
#define LAB21_INT_PORT      GPIOE
#define LAB21_INT_PIN       GPIO_PIN_3
#define LAB21_NSS_PORT      GPIOE
#define LAB21_NSS_PIN       GPIO_PIN_4
#define LAB21_MISO_PORT     GPIOE
#define LAB21_MISO_PIN      GPIO_PIN_5
#define LAB21_MOSI_PORT     GPIOE
#define LAB21_MOSI_PIN      GPIO_PIN_6
#define LAB21_AF            GPIO_AF5_SPI4

#define LAB21_FRAME_REQ     0xA5u
#define LAB21_FRAME_RSP     0x5Au
#define LAB21_CMD_READ      0x01u
#define LAB21_CMD_WRITE     0x02u
#define LAB21_TX_TIMEOUT_MS 100u
/* Every register transaction clocks a fixed 16-byte window: the request
 * frame first, then 0xFF filler.  A slave that answers late (after decoding
 * the request) puts its 5A response at offset >= request length. */
#define LAB21_XFER_LEN      16u

SPI_HandleTypeDef hspi4;

static uint32_t s_xfer_count;
static uint32_t s_echo_ok;
static uint32_t s_echo_bad;

/* ---- SPI helpers ------------------------------------------------------ */
static void spi4_gpio_init(void)
{
    GPIO_InitTypeDef g;

    __HAL_RCC_GPIOE_CLK_ENABLE();

    /* NSS: software controlled GPIO, idle high (CS# inactive). */
    HAL_GPIO_WritePin(LAB21_NSS_PORT, LAB21_NSS_PIN, GPIO_PIN_SET);
    (void)memset(&g, 0, sizeof(g));
    g.Pin = LAB21_NSS_PIN;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(LAB21_NSS_PORT, &g);

    /* INT0: input from the XO2, pull-up (idle high when the FPGA is quiet). */
    (void)memset(&g, 0, sizeof(g));
    g.Pin = LAB21_INT_PIN;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(LAB21_INT_PORT, &g);

    /* SCK / MISO / MOSI: SPI4 alternate function. */
    (void)memset(&g, 0, sizeof(g));
    g.Pin = LAB21_SCK_PIN | LAB21_MISO_PIN | LAB21_MOSI_PIN;
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = LAB21_AF;
    HAL_GPIO_Init(LAB21_SCK_PORT, &g);
}

static int spi4_init(void)
{
    __HAL_RCC_SPI4_CLK_ENABLE();   /* no MspInit override in the Exp common BSP */

    hspi4.Instance = SPI4;
    hspi4.Init.Mode = SPI_MODE_MASTER;
    hspi4.Init.Direction = SPI_DIRECTION_2LINES;
    hspi4.Init.DataSize = SPI_DATASIZE_8BIT;
    hspi4.Init.CLKPolarity = SPI_POLARITY_LOW;      /* mode 0 */
    hspi4.Init.CLKPhase = SPI_PHASE_1EDGE;
    hspi4.Init.NSS = SPI_NSS_SOFT;
    hspi4.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_64; /* D2PCLK1 100/64=1.56 MHz */
    hspi4.Init.FirstBit = SPI_FIRSTBIT_MSB;
    hspi4.Init.TIMode = SPI_TIMODE_DISABLE;
    hspi4.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
    hspi4.Init.CRCPolynomial = 7u;
    hspi4.Init.CRCLength = SPI_CRC_LENGTH_DATASIZE;
    hspi4.Init.NSSPMode = SPI_NSS_PULSE_DISABLE;
    return (HAL_SPI_Init(&hspi4) == HAL_OK) ? 0 : -1;
}

/* Re-arm the SPI state machine after touching its pins as GPIO.  Direct
 * SPE toggling leaves HAL's internal state inconsistent (the next multi-byte
 * transfer can return HAL_TIMEOUT), so do a clean DeInit/Init instead. */
static void spi4_reinit(void)
{
    (void)HAL_SPI_DeInit(&hspi4);
    (void)spi4_init();
}

static int spi_xfer(const uint8_t *tx, uint8_t *rx, uint16_t n)
{
    HAL_StatusTypeDef st;

    HAL_GPIO_WritePin(LAB21_NSS_PORT, LAB21_NSS_PIN, GPIO_PIN_RESET);
    st = HAL_SPI_TransmitReceive(&hspi4, (uint8_t *)tx, rx, n,
                                 LAB21_TX_TIMEOUT_MS);
    HAL_GPIO_WritePin(LAB21_NSS_PORT, LAB21_NSS_PIN, GPIO_PIN_SET);

    s_xfer_count++;
    return (st == HAL_OK) ? 0 : -1;
}

/* ---- protocol --------------------------------------------------------- */
static uint8_t crc8(const uint8_t *d, size_t n)
{
    uint8_t c = 0u;
    size_t i;
    uint8_t b;

    for (i = 0u; i < n; i++) {
        c ^= d[i];
        for (b = 0u; b < 8u; b++) {
            c = (uint8_t)((c & 0x80u) ? ((c << 1) ^ 0x07u) : (c << 1));
        }
    }
    return c;
}

static size_t frame_build(uint8_t *buf, uint8_t cmd, uint8_t addr,
                          const uint8_t *data, uint8_t len)
{
    size_t i = 0u;

    buf[i++] = LAB21_FRAME_REQ;
    buf[i++] = cmd;
    buf[i++] = addr;
    buf[i++] = len;
    if (len > 0u && data != NULL) {
        (void)memcpy(&buf[i], data, len);
        i += len;
    }
    buf[i] = crc8(buf, i);
    return i + 1u;
}

static void print_hex(const char *tag, const uint8_t *d, size_t n)
{
    size_t i;
    BSP_UART_SendString(tag);
    for (i = 0u; i < n; i++) {
        BSP_UART_Printf(" %02X", (unsigned)d[i]);
    }
    BSP_UART_SendString("\r\n");
}

/* ---- demos ------------------------------------------------------------ */
static int demo_loopback(void)
{
    static const uint8_t pat[] = {
        0x00u, 0xFFu, 0x55u, 0xAAu, 0x01u, 0x80u, 0x7Fu, 0xFEu,
        0x0Fu, 0xF0u, 0x3Cu, 0xC3u, 0xA5u, 0x5Au, 0x11u, 0xEEu
    };
    uint8_t tx;
    uint8_t rx;
    size_t i;
    int pass = 0;
    int fail = 0;

    BSP_UART_SendString("[Lab21] loopback test (fit a PE5<->PE6 jumper)\r\n");
    for (i = 0u; i < sizeof(pat); i++) {
        tx = pat[i];
        rx = 0u;
        if (spi_xfer(&tx, &rx, 1u) != 0) {
            BSP_UART_Printf("[Lab21]   pattern %02X: SPI timeout\r\n",
                            (unsigned)tx);
            fail++;
        } else if (rx == tx) {
            pass++;
        } else {
            BSP_UART_Printf("[Lab21]   pattern %02X: got %02X\r\n",
                            (unsigned)tx, (unsigned)rx);
            fail++;
        }
    }
    BSP_UART_Printf("[Lab21] loopback: %d/%d PASS, %d FAIL\r\n",
                    pass, (int)sizeof(pat), fail);
    if (fail != 0) {
        BSP_UART_SendString("[Lab21] hint: no echo -> check PE5<->PE6 jumper, "
                            "XO2 bitstream absent is expected\r\n");
    }
    return pass;
}

/* Look for a valid 5A response starting at offset >= min_off.  Returns the
 * offset or -1. */
static int find_response(const uint8_t *rx, size_t n, size_t min_off)
{
    size_t off;
    size_t len;

    for (off = min_off; off + 5u <= n; off++) {
        if (rx[off] != LAB21_FRAME_RSP) {
            continue;
        }
        len = (size_t)rx[off + 3u];
        if (off + 5u + len > n) {
            continue;
        }
        if (crc8(&rx[off], 4u + len) == rx[off + 4u + len]) {
            return (int)off;
        }
    }
    return -1;
}

static void demo_register(void)
{
    uint8_t tx[LAB21_XFER_LEN];
    uint8_t rx[LAB21_XFER_LEN];
    uint8_t val[2] = { 0x12u, 0x34u };
    size_t n;
    int off;

    BSP_UART_SendString("[Lab21] register write/read demo (addr 0x10)\r\n");

    /* Write 0x1234 to register 0x10. */
    (void)memset(tx, 0xFF, sizeof(tx));
    n = frame_build(tx, LAB21_CMD_WRITE, 0x10u, val, 2u);
    (void)memset(rx, 0, sizeof(rx));
    if (spi_xfer(tx, rx, LAB21_XFER_LEN) != 0) {
        BSP_UART_SendString("[Lab21]   write: SPI timeout\r\n");
        return;
    }
    print_hex("[Lab21]   TX write:", tx, n);
    print_hex("[Lab21]   RX 16B  :", rx, LAB21_XFER_LEN);

    off = find_response(rx, LAB21_XFER_LEN, n);
    if (off >= 0) {
        BSP_UART_Printf("[Lab21]   valid XO2 write ack at offset %d\r\n", off);
    } else if (memcmp(tx, rx, LAB21_XFER_LEN) == 0) {
        BSP_UART_SendString("[Lab21]   echo (loopback): protocol frame OK\r\n");
    } else {
        BSP_UART_SendString("[Lab21]   no valid response / no loopback\r\n");
    }

    /* Read register 0x10. */
    (void)memset(tx, 0xFF, sizeof(tx));
    n = frame_build(tx, LAB21_CMD_READ, 0x10u, NULL, 0u);
    (void)memset(rx, 0, sizeof(rx));
    if (spi_xfer(tx, rx, LAB21_XFER_LEN) != 0) {
        BSP_UART_SendString("[Lab21]   read : SPI timeout\r\n");
        return;
    }
    print_hex("[Lab21]   TX read :", tx, n);
    print_hex("[Lab21]   RX 16B  :", rx, LAB21_XFER_LEN);

    off = find_response(rx, LAB21_XFER_LEN, n);
    if (off >= 0) {
        n = (size_t)rx[off + 3u];
        BSP_UART_Printf("[Lab21]   XO2 reg[0x10] = %02X %02X\r\n",
                        (unsigned)rx[off + 4u],
                        (unsigned)rx[off + 4u + (n ? n - 1u : 0u)]);
    } else if (memcmp(tx, rx, LAB21_XFER_LEN) == 0) {
        BSP_UART_SendString("[Lab21]   echo (loopback): read frame OK\r\n");
    } else {
        BSP_UART_SendString("[Lab21]   (no XO2 slave: loopback only)\r\n");
    }
}

/* Continuity probe for the PE5<->PE6 jumper: drive MOSI low/high as GPIO and
 * read MISO.  Returns 1 when MISO follows MOSI, 0 when the path is open.
 * This separates "loose jumper / open wire" from "something else drives MISO". */
static int loopback_probe(void)
{
    GPIO_InitTypeDef g;
    int lo;
    int hi;

    (void)HAL_SPI_DeInit(&hspi4);

    (void)memset(&g, 0, sizeof(g));
    g.Pin = LAB21_MOSI_PIN;
    g.Mode = GPIO_MODE_OUTPUT_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(LAB21_MOSI_PORT, &g);

    (void)memset(&g, 0, sizeof(g));
    g.Pin = LAB21_MISO_PIN;
    g.Mode = GPIO_MODE_INPUT;
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(LAB21_MISO_PORT, &g);

    HAL_GPIO_WritePin(LAB21_MOSI_PORT, LAB21_MOSI_PIN, GPIO_PIN_RESET);
    BSP_DelayUs(5u);
    lo = (HAL_GPIO_ReadPin(LAB21_MISO_PORT, LAB21_MISO_PIN) ==
          GPIO_PIN_SET) ? 1 : 0;

    HAL_GPIO_WritePin(LAB21_MOSI_PORT, LAB21_MOSI_PIN, GPIO_PIN_SET);
    BSP_DelayUs(5u);
    hi = (HAL_GPIO_ReadPin(LAB21_MISO_PORT, LAB21_MISO_PIN) ==
          GPIO_PIN_SET) ? 1 : 0;

    /* Back to SPI4 alternate function. */
    (void)memset(&g, 0, sizeof(g));
    g.Pin = LAB21_MISO_PIN | LAB21_MOSI_PIN;
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = LAB21_AF;
    HAL_GPIO_Init(LAB21_MISO_PORT, &g);

    spi4_reinit();
    return (lo == 0 && hi == 1) ? 1 : 0;
}

/* No-jumper fallback: verify the SPI receive sampling path using the MISO
 * pin's internal pull-up / pull-down.  Expected RX: 0xFF with pull-up,
 * 0x00 with pull-down.  The MOSI/SCK path needs a scope/logic analyzer or the
 * real XO2 slave, but no wire is required for this RX check. */
static void demo_rx_pull_selftest(void)
{
    GPIO_InitTypeDef g;
    uint8_t tx = 0x00u;
    uint8_t rx = 0u;
    int up_ok;
    int dn_ok;

    BSP_UART_SendString("[Lab21] no loopback -> RX pull-up/down self-test\r\n");

    (void)HAL_SPI_DeInit(&hspi4);
    (void)memset(&g, 0, sizeof(g));
    g.Pin = LAB21_MISO_PIN;
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = LAB21_AF;
    HAL_GPIO_Init(LAB21_MISO_PORT, &g);
    spi4_reinit();
    (void)spi_xfer(&tx, &rx, 1u);
    up_ok = (rx == 0xFFu) ? 1 : 0;

    (void)HAL_SPI_DeInit(&hspi4);
    g.Pull = GPIO_PULLDOWN;
    HAL_GPIO_Init(LAB21_MISO_PORT, &g);
    spi4_reinit();
    (void)spi_xfer(&tx, &rx, 1u);
    dn_ok = (rx == 0x00u) ? 1 : 0;

    (void)HAL_SPI_DeInit(&hspi4);
    g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(LAB21_MISO_PORT, &g);
    spi4_reinit();

    BSP_UART_Printf("[Lab21] RX self-test: pull-up=%s pull-down=%s\r\n",
                    up_ok ? "PASS" : "FAIL", dn_ok ? "PASS" : "FAIL");
    BSP_UART_SendString("[Lab21] TX/SCK: check with a scope/analyzer or the "
                        "XO2 slave; this path needs no jumper\r\n");
}

static void demo_counter(void)
{
    uint8_t tx;
    uint8_t rx;
    static uint8_t seq;
    int int_level;
    int jumper;

    jumper = loopback_probe();
    tx = seq++;
    rx = 0u;
    (void)spi_xfer(&tx, &rx, 1u);
    if (rx == tx) {
        s_echo_ok++;
    } else {
        s_echo_bad++;
    }

    int_level = (HAL_GPIO_ReadPin(LAB21_INT_PORT, LAB21_INT_PIN) ==
                 GPIO_PIN_SET) ? 1 : 0;
    BSP_UART_Printf("[Lab21] echo %02X -> %02X %s | jumper=%s | INT0=%d | "
                    "xfer=%lu ok=%lu bad=%lu\r\n",
                    (unsigned)tx, (unsigned)rx,
                    (rx == tx) ? "OK" : "BAD",
                    jumper ? "OK" : "OPEN",
                    int_level, (unsigned long)s_xfer_count,
                    (unsigned long)s_echo_ok, (unsigned long)s_echo_bad);
}

int main(void)
{
    int loop_pass;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab21] SPI4 master -> XO2 link (STM32 side)\r\n");
    BSP_UART_SendString("[Lab21] pins: PE2 SCK / PE3 INT0 / PE4 NSS / "
                        "PE5 MISO / PE6 MOSI\r\n");
    BSP_UART_SendString("[Lab21] mode 0, 8-bit, MSB first, D2PCLK1 100MHz/64 = "
                        "1.56 MHz, NSS software\r\n");

    spi4_gpio_init();
    if (spi4_init() != 0) {
        BSP_UART_SendString("[Lab21] SPI4 init FAILED\r\n");
        for (;;) {
            HAL_Delay(1000u);
        }
    }

    loop_pass = demo_loopback();
    if (loop_pass == 16) {
        BSP_UART_SendString("[Lab21] loopback OK: PE5<->PE6 jumper detected\r\n");
    }
    demo_register();
    if (loop_pass != 16) {
        demo_rx_pull_selftest();
    }

    for (;;) {
        demo_counter();
        HAL_Delay(1000u);
    }
}
