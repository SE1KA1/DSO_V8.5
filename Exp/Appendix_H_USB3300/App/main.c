/**
 * @file main.c
 * @brief Appendix H: USB3300 high-speed host tool on the 3.2" panel.
 *
 * Built on the Lab15 panel/text stack plus the Lab24/Lab25 USB host stack:
 *
 *   - OTG_HS + USB3300 ULPI (480 Mbps), 60 MHz PHY clock;
 *   - ULPI clock probe, GSNPSID / GUSBCFG / HPRT0 diagnostics;
 *   - MSC U-disk: INQUIRY, capacity, MBR/BPB, root directory, sector reads;
 *   - heatbeat/status mirrored on the 3.2" panel;
 *   - interactive commands over USART1 so the PC tool can drive it.
 *
 * Commands (one line each):
 *   S                        status (host state + capacity + PHY id)
 *   P                        PHY/controller diagnostics
 *   D                        device INQUIRY + capacity
 *   M                        re-parse MBR/BPB
 *   L                        list the root directory
 *   R <lba>                  read one 512 B sector (hex)
 *   T [blocks]               sequential read throughput (default 256)
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "bsp_delay.h"
#include "font_data.h"

#include "usbh_core.h"
#include "usbh_msc.h"
#include "usbh_conf.h"

#include <stdio.h>
#include <string.h>

/* ---- panel / LTDC (same as Lab14) ------------------------------------ */
#define PANEL_W   480u
#define PANEL_H   800u
#define LAB15_ROTATE   270

#if (LAB15_ROTATE == 0) || (LAB15_ROTATE == 180)
#define LCD_W     PANEL_W
#define LCD_H     PANEL_H
#else
#define LCD_W     PANEL_H
#define LCD_H     PANEL_W
#endif

#define FB0_ADDR  ((uint32_t)0xC0000000UL)
#define FB1_ADDR  ((uint32_t)0xC00C0000UL)

#define PANEL_CS_PORT   GPIOH
#define PANEL_CS_PIN    GPIO_PIN_6
#define PANEL_SCK_PORT  GPIOH
#define PANEL_SCK_PIN   GPIO_PIN_7
#define PANEL_SDA_PORT  GPIOH
#define PANEL_SDA_PIN   GPIO_PIN_8
#define PANEL_BL_PORT   GPIOB
#define PANEL_BL_PIN    GPIO_PIN_14

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8u) << 8) | (((g) & 0xFCu) << 3) | ((b) >> 3)))

#define COL_BLACK    RGB565(0u, 0u, 0u)
#define COL_WHITE    RGB565(255u, 255u, 255u)
#define COL_RED      RGB565(255u, 80u, 80u)
#define COL_GREEN    RGB565(80u, 255u, 120u)
#define COL_YELLOW   RGB565(255u, 220u, 60u)
#define COL_CYAN     RGB565(80u, 220u, 255u)
#define COL_BG       RGB565(16u, 20u, 28u)
#define COL_BAR      RGB565(40u, 60u, 90u)
#define COL_ACCENT   RGB565(255u, 160u, 0u)

/* 32 px glyphs + 8 px leading. */
#define LAB15_LINE_H   40u

/* ---- SDRAM ----------------------------------------------------------- */
#define SDRAM_MODEREG_BURST_LENGTH_1          ((uint16_t)0x0000U)
#define SDRAM_MODEREG_BURST_TYPE_SEQUENTIAL   ((uint16_t)0x0000U)
#define SDRAM_MODEREG_CAS_LATENCY_3           ((uint16_t)0x0030U)
#define SDRAM_MODEREG_OPERATING_MODE_STANDARD ((uint16_t)0x0000U)
#define SDRAM_MODEREG_WRITEBURST_MODE_SINGLE  ((uint16_t)0x0200U)

#define SDRAM_BASE_ADDR    ((uint32_t)0xC0000000UL)
#define SDRAM_CMD_TIMEOUT  (0xFFFFUL)

SDRAM_HandleTypeDef hsdram;
LTDC_HandleTypeDef hltdc;

static FMC_SDRAM_TimingTypeDef s_timing;

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

static void sdram_mpu_config(void)
{
    MPU_Region_InitTypeDef mpu = {0};

    HAL_MPU_Disable();
    mpu.Enable = MPU_REGION_ENABLE;
    mpu.Number = MPU_REGION_NUMBER3;
    mpu.BaseAddress = SDRAM_BASE_ADDR;
    mpu.Size = MPU_REGION_SIZE_32MB;
    mpu.SubRegionDisable = 0x0U;
    mpu.TypeExtField = MPU_TEX_LEVEL0;
    mpu.AccessPermission = MPU_REGION_FULL_ACCESS;
    mpu.DisableExec = MPU_INSTRUCTION_ACCESS_ENABLE;
    mpu.IsShareable = MPU_ACCESS_NOT_SHAREABLE;
    mpu.IsCacheable = MPU_ACCESS_NOT_CACHEABLE;
    mpu.IsBufferable = MPU_ACCESS_NOT_BUFFERABLE;
    HAL_MPU_ConfigRegion(&mpu);
    HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT);
    __DSB();
    __ISB();
}

static void sdram_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_FMC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();

    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF12_FMC;

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_8 | GPIO_PIN_9 |
               GPIO_PIN_10 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOD, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_7 | GPIO_PIN_8 |
               GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12 |
               GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOE, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_3 |
               GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_11 | GPIO_PIN_12 |
               GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOF, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 |
               GPIO_PIN_4 | GPIO_PIN_5 | GPIO_PIN_8 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOG, &gpio);

    gpio.Pin = GPIO_PIN_2 | GPIO_PIN_3 | GPIO_PIN_5;
    HAL_GPIO_Init(GPIOH, &gpio);
}

static void sdram_init_sequence(void)
{
    FMC_SDRAM_CommandTypeDef cmd;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.AutoRefreshNumber = 1;

    cmd.CommandMode = FMC_SDRAM_CMD_CLK_ENABLE;
    cmd.CommandTarget = FMC_SDRAM_CMD_TARGET_BANK1;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);
    HAL_Delay(1u);

    cmd.CommandMode = FMC_SDRAM_CMD_PALL;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    cmd.CommandMode = FMC_SDRAM_CMD_AUTOREFRESH_MODE;
    cmd.AutoRefreshNumber = 8;
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    cmd.CommandMode = FMC_SDRAM_CMD_LOAD_MODE;
    cmd.ModeRegisterDefinition =
        (SDRAM_MODEREG_BURST_LENGTH_1 |
         SDRAM_MODEREG_BURST_TYPE_SEQUENTIAL |
         SDRAM_MODEREG_CAS_LATENCY_3 |
         SDRAM_MODEREG_OPERATING_MODE_STANDARD |
         SDRAM_MODEREG_WRITEBURST_MODE_SINGLE);
    (void)HAL_SDRAM_SendCommand(&hsdram, &cmd, SDRAM_CMD_TIMEOUT);

    (void)HAL_SDRAM_ProgramRefreshRate(&hsdram, 761u);
}

static int sdram_apply(uint32_t clk_period)
{
    hsdram.Init.SDClockPeriod = clk_period;

    s_timing.LoadToActiveDelay = 2u;
    s_timing.ExitSelfRefreshDelay = 8u;
    s_timing.SelfRefreshTime = 6u;
    s_timing.RowCycleDelay = 6u;
    s_timing.WriteRecoveryTime = 2u;
    s_timing.RPDelay = 2u;
    s_timing.RCDDelay = 2u;

    if (HAL_SDRAM_Init(&hsdram, &s_timing) != HAL_OK) {
        return -1;
    }
    sdram_init_sequence();
    return 0;
}

static int sdram_init(void)
{
    sdram_mpu_config();
    sdram_gpio_init();

    (void)memset(&hsdram, 0, sizeof(hsdram));
    (void)memset(&s_timing, 0, sizeof(s_timing));

    hsdram.Instance = FMC_SDRAM_DEVICE;
    hsdram.Init.SDBank = FMC_SDRAM_BANK1;
    hsdram.Init.ColumnBitsNumber = FMC_SDRAM_COLUMN_BITS_NUM_9;
    hsdram.Init.RowBitsNumber = FMC_SDRAM_ROW_BITS_NUM_13;
    hsdram.Init.MemoryDataWidth = FMC_SDRAM_MEM_BUS_WIDTH_16;
    hsdram.Init.InternalBankNumber = FMC_SDRAM_INTERN_BANKS_NUM_4;
    hsdram.Init.CASLatency = FMC_SDRAM_CAS_LATENCY_3;
    hsdram.Init.WriteProtection = FMC_SDRAM_WRITE_PROTECTION_DISABLE;
    hsdram.Init.SDClockPeriod = FMC_SDRAM_CLOCK_PERIOD_2;
    hsdram.Init.ReadBurst = FMC_SDRAM_RBURST_ENABLE;
    hsdram.Init.ReadPipeDelay = FMC_SDRAM_RPIPE_DELAY_1;

    return sdram_apply(FMC_SDRAM_CLOCK_PERIOD_2);
}

static uint32_t walk_probe(void)
{
    volatile uint32_t *p = (volatile uint32_t *)SDRAM_BASE_ADDR;
    uint32_t err = 0u;
    uint32_t i;

    for (i = 0u; i < 256u; i++) {
        p[i] = (i * 0x01010101UL) ^ 0xA5A5A5A5UL;
    }
    for (i = 0u; i < 256u; i++) {
        if (p[i] != ((i * 0x01010101UL) ^ 0xA5A5A5A5UL)) {
            err++;
        }
    }
    return err;
}

/* ---- panel control interface ----------------------------------------- */
static void panel_cs(GPIO_PinState s)  { HAL_GPIO_WritePin(PANEL_CS_PORT, PANEL_CS_PIN, s); }
static void panel_sck(GPIO_PinState s) { HAL_GPIO_WritePin(PANEL_SCK_PORT, PANEL_SCK_PIN, s); }
static void panel_sda(GPIO_PinState s) { HAL_GPIO_WritePin(PANEL_SDA_PORT, PANEL_SDA_PIN, s); }

static void panel_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();

    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;

    gpio.Pin = PANEL_CS_PIN;
    HAL_GPIO_Init(PANEL_CS_PORT, &gpio);
    gpio.Pin = PANEL_SCK_PIN;
    HAL_GPIO_Init(PANEL_SCK_PORT, &gpio);
    gpio.Pin = PANEL_SDA_PIN;
    HAL_GPIO_Init(PANEL_SDA_PORT, &gpio);

    gpio.Pin = PANEL_BL_PIN;
    HAL_GPIO_Init(PANEL_BL_PORT, &gpio);
    HAL_GPIO_WritePin(PANEL_BL_PORT, PANEL_BL_PIN, GPIO_PIN_RESET);

    panel_cs(GPIO_PIN_SET);
    panel_sck(GPIO_PIN_SET);
    panel_sda(GPIO_PIN_SET);
}

static void panel_write_byte(uint8_t value)
{
    uint8_t i;

    for (i = 0u; i < 8u; i++) {
        panel_sck(GPIO_PIN_RESET);
        panel_sda((value & 0x80u) ? GPIO_PIN_SET : GPIO_PIN_RESET);
        BSP_DelayUs(1u);
        panel_sck(GPIO_PIN_SET);
        BSP_DelayUs(1u);
        value <<= 1u;
    }
}

static void panel_write_cmd(uint8_t cmd)
{
    panel_cs(GPIO_PIN_RESET);
    panel_write_byte(0x70u);
    panel_write_byte(cmd);
    panel_cs(GPIO_PIN_SET);
}

static void panel_write_data(uint8_t data)
{
    panel_cs(GPIO_PIN_RESET);
    panel_write_byte(0x72u);
    panel_write_byte(data);
    panel_cs(GPIO_PIN_SET);
}

static void panel_write_reg(uint8_t reg, const uint8_t *data, uint32_t len)
{
    uint32_t i;

    panel_write_cmd(reg);
    for (i = 0u; i < len; i++) {
        panel_write_data(data[i]);
    }
}

static void panel_init_registers(void)
{
    static const uint8_t reg_b0[] = {0x05u};
    static const uint8_t reg_b1[] = {0x00u, 0x14u, 0x06u};
    static const uint8_t reg_b2[] = {0x10u, 0xC8u};
    static const uint8_t reg_b3[] = {0x00u};
    static const uint8_t reg_b4[] = {0x04u};
    static const uint8_t reg_b5[] = {0x10u, 0x30u, 0x30u, 0x00u, 0x00u};
    static const uint8_t reg_b6[] = {0x01u, 0x18u, 0x02u, 0x40u, 0x10u, 0x00u};
    static const uint8_t reg_c0[] = {0x01u, 0x18u};
    static const uint8_t reg_c3[] = {0x03u, 0x04u, 0x03u, 0x03u, 0x03u};
    static const uint8_t reg_c4[] = {0x02u, 0x23u, 0x11u, 0x12u, 0x02u, 0x77u};
    static const uint8_t reg_c5[] = {0x73u};
    static const uint8_t reg_c6[] = {0x24u, 0x60u, 0x00u};
    static const uint8_t reg_d0[] = {0x14u, 0x01u, 0x53u, 0x25u, 0x02u, 0x02u, 0x66u, 0x14u, 0x03u};
    static const uint8_t reg_d1[] = {0x14u, 0x01u, 0x53u, 0x07u, 0x02u, 0x02u, 0x66u, 0x14u, 0x03u};

    BSP_DelayMs(20u);

    panel_write_cmd(0x01u);
    BSP_DelayMs(10u);
    panel_write_cmd(0x11u);
    BSP_DelayMs(120u);

    panel_write_reg(0xB0u, reg_b0, sizeof(reg_b0));
    panel_write_reg(0xB1u, reg_b1, sizeof(reg_b1));
    panel_write_reg(0xB2u, reg_b2, sizeof(reg_b2));
    panel_write_reg(0xB3u, reg_b3, sizeof(reg_b3));
    panel_write_reg(0xB4u, reg_b4, sizeof(reg_b4));
    panel_write_reg(0xB5u, reg_b5, sizeof(reg_b5));
    panel_write_reg(0xB6u, reg_b6, sizeof(reg_b6));
    panel_write_reg(0xC0u, reg_c0, sizeof(reg_c0));
    panel_write_reg(0xC3u, reg_c3, sizeof(reg_c3));
    BSP_DelayMs(10u);

    panel_write_reg(0xC4u, reg_c4, sizeof(reg_c4));
    BSP_DelayMs(10u);
    panel_write_reg(0xC5u, reg_c5, sizeof(reg_c5));
    BSP_DelayMs(10u);
    panel_write_reg(0xC6u, reg_c6, sizeof(reg_c6));
    BSP_DelayMs(10u);

    panel_write_reg(0xD0u, reg_d0, sizeof(reg_d0));
    panel_write_reg(0xD1u, reg_d1, sizeof(reg_d1));
    panel_write_reg(0xD2u, reg_d0, sizeof(reg_d0));
    panel_write_reg(0xD3u, reg_d1, sizeof(reg_d1));
    panel_write_reg(0xD4u, reg_d0, sizeof(reg_d0));
    panel_write_reg(0xD5u, reg_d1, sizeof(reg_d1));

    panel_write_cmd(0x3Au);
    panel_write_data(0x55u);
    panel_write_cmd(0x36u);
    panel_write_data(0x00u);
    BSP_DelayMs(10u);

    panel_write_cmd(0x29u);
    BSP_DelayMs(20u);
}

/* ---- LTDC ------------------------------------------------------------ */
static void ltdc_clock_init(void)
{
    RCC_PeriphCLKInitTypeDef periph = {0};

    periph.PeriphClockSelection = RCC_PERIPHCLK_LTDC;
    periph.PLL3.PLL3M = 5u;
    periph.PLL3.PLL3N = 88u;
    periph.PLL3.PLL3P = 2u;
    periph.PLL3.PLL3Q = 4u;
    periph.PLL3.PLL3R = 18u;
    periph.PLL3.PLL3RGE = RCC_PLL3VCIRANGE_2;
    periph.PLL3.PLL3VCOSEL = RCC_PLL3VCOWIDE;
    periph.PLL3.PLL3FRACN = 0u;

    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        fail_loop("[F] PLL3/LTDC clock FAILED\r\n");
    }
}

static void ltdc_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_GPIOI_CLK_ENABLE();

    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF14_LTDC;

    gpio.Pin = GPIO_PIN_10;
    HAL_GPIO_Init(GPIOF, &gpio);

    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7;
    HAL_GPIO_Init(GPIOG, &gpio);

    gpio.Pin = GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12 |
               GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOH, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_4 |
               GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7 | GPIO_PIN_9 |
               GPIO_PIN_10;
    HAL_GPIO_Init(GPIOI, &gpio);

    gpio.Pin = GPIO_PIN_8;
    HAL_GPIO_Init(GPIOA, &gpio);
}

static int ltdc_init(void)
{
    LTDC_LayerCfgTypeDef layer = {0};

    __HAL_RCC_LTDC_CLK_ENABLE();

    ltdc_clock_init();
    ltdc_gpio_init();

    (void)memset(&hltdc, 0, sizeof(hltdc));
    hltdc.Instance = LTDC;
    hltdc.Init.HSPolarity = LTDC_HSPOLARITY_AH;
    hltdc.Init.VSPolarity = LTDC_VSPOLARITY_AH;
    hltdc.Init.DEPolarity = LTDC_DEPOLARITY_AH;
    hltdc.Init.PCPolarity = LTDC_PCPOLARITY_IIPC;
    hltdc.Init.HorizontalSync = 0u;
    hltdc.Init.VerticalSync = 0u;
    hltdc.Init.AccumulatedHBP = 1u;
    hltdc.Init.AccumulatedVBP = 1u;
    hltdc.Init.AccumulatedActiveW = 2u + PANEL_W - 1u;
    hltdc.Init.AccumulatedActiveH = 2u + PANEL_H - 1u;
    hltdc.Init.TotalWidth = 2u + PANEL_W + 1u - 1u;
    hltdc.Init.TotalHeigh = 2u + PANEL_H + 1u - 1u;
    hltdc.Init.Backcolor.Red = 0u;
    hltdc.Init.Backcolor.Green = 0u;
    hltdc.Init.Backcolor.Blue = 0u;

    if (HAL_LTDC_Init(&hltdc) != HAL_OK) {
        return -1;
    }

    layer.WindowX0 = 0u;
    layer.WindowX1 = PANEL_W;
    layer.WindowY0 = 0u;
    layer.WindowY1 = PANEL_H;
    layer.PixelFormat = LTDC_PIXEL_FORMAT_RGB565;
    layer.FBStartAdress = FB0_ADDR;
    layer.Alpha = 255u;
    layer.Alpha0 = 0u;
    layer.Backcolor.Red = 0u;
    layer.Backcolor.Green = 0u;
    layer.Backcolor.Blue = 0u;
    layer.BlendingFactor1 = LTDC_BLENDING_FACTOR1_CA;
    layer.BlendingFactor2 = LTDC_BLENDING_FACTOR2_CA;
    layer.ImageWidth = PANEL_W;
    layer.ImageHeight = PANEL_H;

    return (HAL_LTDC_ConfigLayer(&hltdc, &layer, LTDC_LAYER_1) == HAL_OK) ? 0 : -1;
}

/* ---- framebuffer helpers --------------------------------------------- */
static uint32_t fb_index(uint16_t x, uint16_t y)
{
    uint16_t nx;
    uint16_t ny;

#if (LAB15_ROTATE == 0)
    nx = x;
    ny = y;
#elif (LAB15_ROTATE == 90)
    nx = (uint16_t)(PANEL_W - 1u - y);
    ny = x;
#elif (LAB15_ROTATE == 180)
    nx = (uint16_t)(PANEL_W - 1u - x);
    ny = (uint16_t)(PANEL_H - 1u - y);
#else
    nx = y;
    ny = (uint16_t)(PANEL_H - 1u - x);
#endif
    return (uint32_t)ny * PANEL_W + nx;
}

static void lcd_fill(uint16_t *fb, uint16_t color)
{
    uint32_t i;

    for (i = 0u; i < (uint32_t)PANEL_W * PANEL_H; i++) {
        fb[i] = color;
    }
}

static void lcd_rect(uint16_t *fb, uint16_t x, uint16_t y,
                     uint16_t w, uint16_t h, uint16_t color)
{
    uint16_t yy;
    uint16_t xx;

    for (yy = y; yy < (uint16_t)(y + h); yy++) {
        for (xx = x; xx < (uint16_t)(x + w); xx++) {
            fb[fb_index(xx, yy)] = color;
        }
    }
}

/* ---- text ------------------------------------------------------------ */
/* Decode one UTF-8 sequence; advances *s.  Invalid bytes become U+FFFD. */
static uint32_t utf8_next(const char **s)
{
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t cp;
    uint32_t extra;
    uint32_t i;

    if (*p == 0u) {
        return 0u;
    }
    if (p[0] < 0x80u) {
        *s += 1;
        return p[0];
    }
    if ((p[0] & 0xE0u) == 0xC0u) {
        cp = p[0] & 0x1Fu;
        extra = 1u;
    } else if ((p[0] & 0xF0u) == 0xE0u) {
        cp = p[0] & 0x0Fu;
        extra = 2u;
    } else if ((p[0] & 0xF8u) == 0xF0u) {
        cp = p[0] & 0x07u;
        extra = 3u;
    } else {
        *s += 1;
        return 0xFFFDu;
    }

    for (i = 1u; i <= extra; i++) {
        if ((p[i] & 0xC0u) != 0x80u) {
            *s += 1;
            return 0xFFFDu;
        }
        cp = (cp << 6) | (p[i] & 0x3Fu);
    }
    *s += (int)(extra + 1u);
    return cp;
}

/* Look up a code point.  ASCII lives in the 16x32 table, everything else
 * in the 32x32 table; returns 0 when the glyph is not embedded. */
static const uint8_t *font_lookup(uint32_t cp, uint8_t *w, uint8_t *h)
{
    uint32_t i;

    if (cp < 0x80u) {
        for (i = 0u; i < g_font_ascii_count; i++) {
            if (g_font_ascii[i].code == (uint16_t)cp) {
                *w = FONT_ASCII_W;
                *h = FONT_ASCII_H;
                return g_font_ascii[i].bmp;
            }
        }
    } else {
        for (i = 0u; i < g_font_cjk_count; i++) {
            if (g_font_cjk[i].code == (uint16_t)cp) {
                *w = FONT_CJK_W;
                *h = FONT_CJK_H;
                return g_font_cjk[i].bmp;
            }
        }
    }
    return 0;
}

/* bmp is row-major, MSB first, (w/8) bytes per row. */
static void draw_bitmap(uint16_t *fb, uint16_t x, uint16_t y,
                        const uint8_t *bmp, uint8_t w, uint8_t h,
                        uint16_t fg, uint16_t bg)
{
    uint8_t bytes = (uint8_t)(w / 8u);
    uint8_t row;
    uint8_t col;

    for (row = 0u; row < h; row++) {
        const uint8_t *line = bmp + (uint32_t)row * bytes;

        for (col = 0u; col < w; col++) {
            uint8_t byte = line[col >> 3];
            uint8_t mask = (uint8_t)(0x80u >> (col & 7u));
            uint16_t color = ((byte & mask) != 0u) ? fg : bg;

            fb[fb_index((uint16_t)(x + col), (uint16_t)(y + row))] = color;
        }
    }
}

static void draw_char(uint16_t *fb, uint16_t x, uint16_t y,
                      uint32_t cp, uint16_t fg, uint16_t bg)
{
    uint8_t w = FONT_ASCII_W;
    uint8_t h = FONT_ASCII_H;
    const uint8_t *bmp = font_lookup(cp, &w, &h);

    if (bmp == 0) {
        /* Missing glyph: a hollow box so the gap is obvious. */
        lcd_rect(fb, x, y, w, h, bg);
        lcd_rect(fb, x, y, w, 1u, fg);
        lcd_rect(fb, x, (uint16_t)(y + h - 1u), w, 1u, fg);
        lcd_rect(fb, x, y, 1u, h, fg);
        lcd_rect(fb, (uint16_t)(x + w - 1u), y, 1u, h, fg);
        return;
    }

    draw_bitmap(fb, x, y, bmp, w, h, fg, bg);
}

static uint16_t draw_text(uint16_t *fb, uint16_t x, uint16_t y,
                          const char *utf8, uint16_t fg, uint16_t bg)
{
    const char *s = utf8;
    uint16_t cx = x;

    while (*s != '\0') {
        uint32_t cp = utf8_next(&s);
        uint8_t w = FONT_ASCII_W;
        uint8_t h = FONT_ASCII_H;

        if (cp == 0u) {
            break;
        }
        if (cp == '\n') {
            cx = x;
            y = (uint16_t)(y + LAB15_LINE_H);
            continue;
        }
        (void)font_lookup(cp, &w, &h);
        draw_char(fb, cx, y, cp, fg, bg);
        cx = (uint16_t)(cx + w);
        if (cx > (uint16_t)(LCD_W - FONT_CJK_W)) {
            cx = x;
            y = (uint16_t)(y + LAB15_LINE_H);
        }
    }
    return y;
}


/* ---- USB Host (OTG_HS + USB3300 ULPI) -------------------------------- */
#define SECTOR_BYTES    512u
#define MAX_ENTRIES     64u
#define READ_RETRIES    3u
#define SPEED_MAX       2048u

USBH_HandleTypeDef hUsbHostFS;
extern HCD_HandleTypeDef hhcd;

typedef struct {
    uint32_t part_lba;
    uint32_t fat_lba;
    uint32_t data_lba;
    uint32_t root_cluster;
    uint32_t cluster_bytes;
    uint32_t fat_sectors;
    uint8_t  fat_count;
    uint8_t  fat32;
} fat_info_t;

static fat_info_t s_fat;
static MSC_LUNTypeDef s_lun;
static uint8_t s_sec[SECTOR_BYTES];
static uint8_t s_sec2[SECTOR_BYTES];
static uint8_t s_fat_ok;
static uint8_t s_ready;
static uint32_t s_ulpi_khz;

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- ULPI clock probe (no scope needed, from Lab24) ------------------- */
static uint32_t ulpi_clk_probe(void)
{
    GPIO_InitTypeDef gpio;
    uint32_t edges;

    __HAL_RCC_TIM2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    (void)memset(&gpio, 0, sizeof(gpio));
    gpio.Pin = GPIO_PIN_0;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOC, &gpio);
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, GPIO_PIN_RESET);
    __DSB();
    HAL_Delay(100u);

    (void)memset(&gpio, 0, sizeof(gpio));
    gpio.Pin = GPIO_PIN_5;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF1_TIM2;
    HAL_GPIO_Init(GPIOA, &gpio);

    TIM2->CR1 = 0u;
    TIM2->PSC = 0u;
    TIM2->ARR = 0xFFFFFFFFu;
    TIM2->CCMR1 = TIM_CCMR1_CC1S_0;
    TIM2->CCER = 0u;
    TIM2->SMCR = TIM_SMCR_SMS_2 | TIM_SMCR_SMS_1 | TIM_SMCR_SMS_0 |
                 TIM_SMCR_TS_2 | TIM_SMCR_TS_0;
    TIM2->CNT = 0u;
    TIM2->CR1 = TIM_CR1_CEN;
    HAL_Delay(10u);
    edges = TIM2->CNT;
    TIM2->CR1 = 0u;
    if (edges == 0u) {
        HAL_Delay(100u);
        TIM2->CNT = 0u;
        TIM2->CR1 = TIM_CR1_CEN;
        HAL_Delay(10u);
        edges = TIM2->CNT;
        TIM2->CR1 = 0u;
    }

    gpio.Pin = GPIO_PIN_5;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Alternate = GPIO_AF10_OTG2_HS;
    HAL_GPIO_Init(GPIOA, &gpio);
    gpio.Pin = GPIO_PIN_0;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Alternate = GPIO_AF10_OTG2_HS;
    HAL_GPIO_Init(GPIOC, &gpio);
    return edges;
}

/* ---- MSC sector read -------------------------------------------------- */
static int usb_read(uint32_t lba, uint8_t *buf)
{
    uint8_t i;

    if (USBH_MSC_UnitIsReady(&hUsbHostFS, 0u) == 0u) {
        return -1;
    }
    for (i = 0u; i < READ_RETRIES; i++) {
        if (USBH_MSC_Read(&hUsbHostFS, 0u, lba, buf, 1u) == USBH_OK) {
            return 0;
        }
    }
    return -1;
}

/* ---- FAT32 ------------------------------------------------------------ */
static int fat_parse(void)
{
    uint32_t lba = 0u;
    uint32_t spc;
    uint16_t bytes_per_sec;
    uint16_t reserved;

    (void)memset(&s_fat, 0, sizeof(s_fat));
    s_fat_ok = 0u;

    if (usb_read(0u, s_sec) != 0) {
        BSP_UART_SendString("USB err cmd=mbr read\r\n");
        return -1;
    }

    if (s_sec[510] == 0x55u && s_sec[511] == 0xAAu &&
        rd32(&s_sec[0x1C6]) != 0u) {
        lba = rd32(&s_sec[0x1C6]);
        BSP_UART_Printf("[H] MBR: partition 1 type=0x%02X start LBA=%lu\r\n",
                        (unsigned)s_sec[0x1C2], (unsigned long)lba);
        if (usb_read(lba, s_sec) != 0) {
            return -1;
        }
    } else {
        BSP_UART_SendString("[H] no MBR: disk starts with a boot sector\r\n");
    }

    if (s_sec[510] != 0x55u || s_sec[511] != 0xAAu) {
        BSP_UART_SendString("[H] boot sector signature missing\r\n");
        return -1;
    }
    if (memcmp(&s_sec[3], "NTFS    ", 8u) == 0 ||
        memcmp(&s_sec[3], "EXFAT   ", 8u) == 0) {
        BSP_UART_SendString("[H] volume is NTFS/exFAT, FAT32 only\r\n");
        return -1;
    }

    bytes_per_sec = rd16(&s_sec[0x0B]);
    spc = (uint32_t)s_sec[0x0D];
    reserved = rd16(&s_sec[0x0E]);
    s_fat.fat_count = s_sec[0x10];
    s_fat.fat_sectors = rd16(&s_sec[0x16]);
    if (s_fat.fat_sectors == 0u) {
        s_fat.fat_sectors = rd32(&s_sec[0x24]);
    }
    if (bytes_per_sec < 512u || spc == 0u || reserved == 0u ||
        s_fat.fat_count == 0u || s_fat.fat_sectors == 0u) {
        BSP_UART_SendString("[H] not a FAT32 BPB\r\n");
        return -1;
    }
    s_fat.root_cluster = rd32(&s_sec[0x2C]);
    s_fat.fat32 = (uint8_t)((s_fat.root_cluster != 0u) ? 1u : 0u);
    s_fat.part_lba = lba;
    s_fat.fat_lba = lba + reserved;
    s_fat.data_lba = s_fat.fat_lba +
                     (uint32_t)s_fat.fat_count * s_fat.fat_sectors;
    s_fat.cluster_bytes = spc * bytes_per_sec;

    BSP_UART_Printf("[H] BPB: %u B/sector, %lu sec/cluster (%lu B), "
                    "reserved=%u, FATs=%u x %lu sec, root=%lu\r\n",
                    (unsigned)bytes_per_sec, (unsigned long)spc,
                    (unsigned long)s_fat.cluster_bytes, (unsigned)reserved,
                    (unsigned)s_fat.fat_count,
                    (unsigned long)s_fat.fat_sectors,
                    (unsigned long)s_fat.root_cluster);
    BSP_UART_Printf("[H] fs  : %.8s, data starts at LBA %lu\r\n",
                    (const char *)&s_sec[0x52],
                    (unsigned long)s_fat.data_lba);
    s_fat_ok = (s_fat.fat32 != 0u) ? 1u : 0u;
    return 0;
}

static uint32_t fat_next(uint32_t cluster)
{
    uint32_t entry_off = cluster * 4u;
    uint32_t sector = s_fat.fat_lba + entry_off / SECTOR_BYTES;
    uint32_t offset = entry_off % SECTOR_BYTES;

    if (usb_read(sector, s_sec2) != 0) {
        return 0x0FFFFFFFu;
    }
    return rd32(&s_sec2[offset]) & 0x0FFFFFFFu;
}

static void name83_str(const uint8_t *e, char out[13])
{
    uint8_t i;
    uint8_t n = 0u;

    for (i = 0u; i < 8u; i++) {
        if (e[i] != ' ') {
            out[n++] = (char)e[i];
        }
    }
    if (e[8] != ' ') {
        out[n++] = '.';
        for (i = 8u; i < 11u; i++) {
            if (e[i] != ' ') {
                out[n++] = (char)e[i];
            }
        }
    }
    out[n] = 0;
}

static void list_root(void)
{
    uint32_t cluster = s_fat.root_cluster;
    uint32_t per = s_fat.cluster_bytes / SECTOR_BYTES;
    uint32_t count = 0u;
    uint32_t guard = 0u;

    if (s_fat_ok == 0u) {
        BSP_UART_SendString("USB err cmd=list nofat\r\n");
        return;
    }

    while (cluster >= 2u && cluster < 0x0FFFFFF8u && guard++ < 128u) {
        uint32_t s;

        for (s = 0u; s < per; s++) {
            uint32_t lba = s_fat.data_lba + (cluster - 2u) * per + s;
            uint32_t off;

            if (usb_read(lba, s_sec) != 0) {
                BSP_UART_Printf("USB err cmd=list io lba=%lu\r\n",
                                (unsigned long)lba);
                return;
            }
            for (off = 0u; off < SECTOR_BYTES; off += 32u) {
                const uint8_t *e = &s_sec[off];
                uint8_t attr = e[11];
                char name[13];
                const char *kind;

                if (e[0] == 0x00u) {
                    BSP_UART_Printf("USB ok cmd=list entries=%lu\r\n",
                                    (unsigned long)count);
                    return;
                }
                if (e[0] == 0xE5u || attr == 0x0Fu) {
                    continue;
                }
                if (count >= MAX_ENTRIES) {
                    BSP_UART_Printf("USB ok cmd=list entries=%lu trunc=1\r\n",
                                    (unsigned long)count);
                    return;
                }
                name83_str(e, name);
                if ((attr & 0x08u) != 0u) {
                    kind = "vol";
                } else if ((attr & 0x10u) != 0u) {
                    kind = "dir";
                } else {
                    kind = "file";
                }
                BSP_UART_Printf("USB dir name=%s size=%lu cluster=%lu attr=%s\r\n",
                                name, (unsigned long)rd32(&e[28]),
                                (unsigned long)((uint32_t)rd16(&e[26]) |
                                    ((uint32_t)rd16(&e[20]) << 16)),
                                kind);
                count++;
            }
        }
        cluster = fat_next(cluster);
    }
    BSP_UART_Printf("USB ok cmd=list entries=%lu\r\n", (unsigned long)count);
}

static void disk_info(void)
{
    (void)memset(&s_lun, 0, sizeof(s_lun));
    if (USBH_MSC_GetLUNInfo(&hUsbHostFS, 0u, &s_lun) != USBH_OK ||
        s_lun.capacity.block_nbr == 0u) {
        BSP_UART_SendString("USB err cmd=dev notready\r\n");
        return;
    }
    BSP_UART_Printf("USB dev vendor=%.8s product=%.16s rev=%.4s "
                    "blocks=%lu block_size=%u size_mb=%lu\r\n",
                    (const char *)s_lun.inquiry.vendor_id,
                    (const char *)s_lun.inquiry.product_id,
                    (const char *)s_lun.inquiry.revision_id,
                    (unsigned long)s_lun.capacity.block_nbr,
                    (unsigned)s_lun.capacity.block_size,
                    (unsigned long)(((uint64_t)s_lun.capacity.block_nbr *
                                     s_lun.capacity.block_size) >> 20));
}

/* ---- USART1 RX interrupt + ring (last line may lack CR/LF) ------------ */
#define RX_RING_SIZE 256u
static volatile uint8_t  s_rx_ring[RX_RING_SIZE];
static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;

void USART1_IRQHandler(void)
{
    uint32_t isr = USART1->ISR;

    if ((isr & (USART_ISR_RXNE | USART_ISR_ORE)) != 0u) {
        uint8_t b = (uint8_t)USART1->RDR;
        uint16_t next = (uint16_t)((s_rx_head + 1u) % RX_RING_SIZE);

        if (next != s_rx_tail) {
            s_rx_ring[s_rx_head] = b;
            s_rx_head = next;
        }
    }
}

static void rx_irq_start(void)
{
    HAL_NVIC_SetPriority(USART1_IRQn, 6u, 0u);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
    __HAL_UART_ENABLE_IT(&huart1, UART_IT_RXNE);
}

static int rx_pop(uint8_t *ch)
{
    if (s_rx_tail == s_rx_head) {
        return -1;
    }
    *ch = s_rx_ring[s_rx_tail];
    s_rx_tail = (uint16_t)((s_rx_tail + 1u) % RX_RING_SIZE);
    return 0;
}

/* ---- tiny parser ------------------------------------------------------ */
static char s_line[192];
static uint16_t s_line_len;
static uint32_t s_last_rx_tick;

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_u32(const char *s, int base, uint32_t *out)
{
    uint32_t v = 0u;

    if (s == NULL || *s == 0) return -1;
    if (base == 16 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s != 0) {
        int d = (base == 16) ? hex_val(*s)
                             : (*s >= '0' && *s <= '9' ? *s - '0' : -1);
        if (d < 0) return -1;
        v = v * (uint32_t)base + (uint32_t)d;
        s++;
    }
    *out = v;
    return 0;
}

static int parse_lba(const char *s, uint32_t *out)
{
    if (s != NULL && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        return parse_u32(s, 16, out);
    }
    return parse_u32(s, 10, out);
}

static char *next_token(char **p)
{
    char *s = *p;
    char *start;

    while (*s == ' ' || *s == '\t') s++;
    if (*s == 0) { *p = s; return NULL; }
    start = s;
    while (*s != 0 && *s != ' ' && *s != '\t') s++;
    if (*s != 0) { *s = 0; s++; }
    *p = s;
    return start;
}

/* ---- UI --------------------------------------------------------------- */
static uint8_t  s_op_ok;
static uint32_t s_op_addr;
static uint32_t s_op_len;
static char     s_op_name[16];

static void ui_static(uint16_t *fb)
{
    lcd_fill(fb, COL_BG);
    lcd_rect(fb, 0u, 0u, LCD_W, 60u, COL_BAR);
    draw_text(fb, 20u, 14u, "USB3300 HS HOST", COL_WHITE, COL_BAR);
    lcd_rect(fb, 0u, 392u, LCD_W, 80u, COL_BAR);
    draw_text(fb, 20u, 396u, "S | P phy | D dev | M mbr", COL_CYAN, COL_BAR);
    draw_text(fb, 20u, 432u, "L list | R lba | T blocks",
              COL_CYAN, COL_BAR);
}

static void ui_value(uint16_t *fb, uint16_t y, const char *label,
                     const char *value, uint16_t color)
{
    char line[80];

    lcd_rect(fb, 20u, y, 760u, 32u, COL_BG);
    (void)snprintf(line, sizeof(line), "%s %s", label, value);
    draw_text(fb, 20u, y, line, color, COL_BG);
}

static void ui_show(uint16_t *fb, const char *op)
{
    char v[80];
    const char *state;

    (void)snprintf(v, sizeof(v), "%lu kHz  %s", (unsigned long)s_ulpi_khz,
                   (s_ulpi_khz > 10000u) ? "HS" : "NO CLK");
    ui_value(fb, 78u, "PHY  :", v, COL_CYAN);

    state = (hUsbHostFS.gState == HOST_CLASS) ? "CLASS" : "enum";
    (void)snprintf(v, sizeof(v), "%s  ready=%u", state, (unsigned)s_ready);
    ui_value(fb, 122u, "HOST :", v, COL_CYAN);

    (void)snprintf(v, sizeof(v), "%.8s %.16s",
                   (const char *)s_lun.inquiry.vendor_id,
                   (const char *)s_lun.inquiry.product_id);
    ui_value(fb, 166u, "DEV  :", v, COL_WHITE);

    (void)snprintf(v, sizeof(v), "%lu MB",
                   (unsigned long)(((uint64_t)s_lun.capacity.block_nbr *
                                    s_lun.capacity.block_size) >> 20));
    ui_value(fb, 210u, "CAP  :", v, COL_WHITE);

    (void)snprintf(v, sizeof(v), "LBA %lu len %lu",
                   (unsigned long)s_op_addr, (unsigned long)s_op_len);
    ui_value(fb, 254u, "ADDR :", v, COL_CYAN);
    ui_value(fb, 298u, "LAST :", op, COL_ACCENT);
    ui_value(fb, 342u, "RES  :", s_op_ok ? "OK" : "ERROR",
             s_op_ok ? COL_GREEN : COL_YELLOW);
}

/* ---- commands --------------------------------------------------------- */
static void cmd_execute(char *line)
{
    char *p = line;
    char *cmd = next_token(&p);
    char *a;
    uint32_t lba;
    uint32_t blocks;
    uint16_t n;
    int rc;

    if (cmd == NULL) return;

    switch (cmd[0]) {
    case 'S':
    case 's':
        BSP_UART_Printf("USB ok cmd=status state=%s ready=%u speed=%u "
                        "blocks=%lu size_mb=%lu gsnpsid=0x%08lX "
                        "ulpi_khz=%lu\r\n",
                        (hUsbHostFS.gState == HOST_CLASS) ? "CLASS" : "enum",
                        (unsigned)s_ready,
                        (unsigned)hUsbHostFS.device.speed,
                        (unsigned long)s_lun.capacity.block_nbr,
                        (unsigned long)(((uint64_t)s_lun.capacity.block_nbr *
                                         s_lun.capacity.block_size) >> 20),
                        (unsigned long)USB_OTG_HS->GSNPSID,
                        (unsigned long)s_ulpi_khz);
        (void)snprintf(s_op_name, sizeof(s_op_name), "status");
        s_op_addr = 0u; s_op_len = 0u; s_op_ok = 1u;
        break;

    case 'P':
    case 'p':
        BSP_UART_Printf("USB phy gsnpsid=0x%08lX ulpi_khz=%lu "
                        "gusbcfg=0x%08lX hprt0=0x%08lX grstctl=0x%08lX "
                        "cmod=%u\r\n",
                        (unsigned long)USB_OTG_HS->GSNPSID,
                        (unsigned long)s_ulpi_khz,
                        (unsigned long)USB_OTG_HS->GUSBCFG,
                        (unsigned long)(*(volatile uint32_t *)
                            ((uint32_t)USB_OTG_HS + USB_OTG_HOST_PORT_BASE)),
                        (unsigned long)USB_OTG_HS->GRSTCTL,
                        (unsigned)((USB_OTG_HS->GINTSTS &
                                    USB_OTG_GINTSTS_CMOD) ? 1u : 0u));
        (void)snprintf(s_op_name, sizeof(s_op_name), "phy");
        s_op_addr = 0u; s_op_len = 0u; s_op_ok = 1u;
        break;

    case 'D':
    case 'd':
        disk_info();
        (void)snprintf(s_op_name, sizeof(s_op_name), "dev");
        s_op_addr = 0u; s_op_len = 0u;
        s_op_ok = (s_lun.capacity.block_nbr != 0u) ? 1u : 0u;
        break;

    case 'M':
    case 'm':
        rc = fat_parse();
        if (rc == 0) {
            BSP_UART_Printf("USB ok cmd=mbr part_lba=%lu fat_lba=%lu "
                            "data_lba=%lu cluster=%lu root=%lu\r\n",
                            (unsigned long)s_fat.part_lba,
                            (unsigned long)s_fat.fat_lba,
                            (unsigned long)s_fat.data_lba,
                            (unsigned long)s_fat.cluster_bytes,
                            (unsigned long)s_fat.root_cluster);
        }
        (void)snprintf(s_op_name, sizeof(s_op_name), "mbr");
        s_op_addr = s_fat.part_lba; s_op_len = 0u;
        s_op_ok = (rc == 0) ? 1u : 0u;
        break;

    case 'L':
    case 'l':
        list_root();
        (void)snprintf(s_op_name, sizeof(s_op_name), "list");
        s_op_addr = 0u; s_op_len = 0u;
        s_op_ok = (s_fat_ok != 0u) ? 1u : 0u;
        break;

    case 'R':
    case 'r':
        a = next_token(&p);
        if (parse_lba(a, &lba) != 0 ||
            lba >= s_lun.capacity.block_nbr) {
            BSP_UART_SendString("USB err cmd=read param\r\n");
            break;
        }
        if (usb_read(lba, s_sec) != 0) {
            BSP_UART_SendString("USB err cmd=read io\r\n");
            break;
        }
        BSP_UART_Printf("USB data lba=%lu len=%u hex=",
                        (unsigned long)lba, (unsigned)SECTOR_BYTES);
        for (n = 0u; n < SECTOR_BYTES; n++) {
            BSP_UART_Printf("%02X", s_sec[n]);
        }
        BSP_UART_SendString("\r\n");
        (void)snprintf(s_op_name, sizeof(s_op_name), "read");
        s_op_addr = lba; s_op_len = SECTOR_BYTES; s_op_ok = 1u;
        break;

    case 'T':
    case 't':
        a = next_token(&p);
        blocks = 256u;
        if (a != NULL && parse_u32(a, 10, &blocks) != 0) {
            BSP_UART_SendString("USB err cmd=speed param\r\n");
            break;
        }
        if (blocks == 0u || blocks > SPEED_MAX ||
            blocks > s_lun.capacity.block_nbr) {
            BSP_UART_SendString("USB err cmd=speed range\r\n");
            break;
        }
        {
            uint32_t t0 = HAL_GetTick();
            uint32_t ok = 0u;
            uint32_t i;
            uint32_t ms;

            for (i = 0u; i < blocks; i++) {
                if (usb_read(i, s_sec) == 0) {
                    ok++;
                }
                if ((i % 32u) == 0u) {
                    BSP_UART_Printf("USB speed progress=%lu/%lu\r\n",
                                    (unsigned long)(i + 1u),
                                    (unsigned long)blocks);
                }
            }
            ms = HAL_GetTick() - t0;
            if (ms == 0u) ms = 1u;
            BSP_UART_Printf("USB ok cmd=speed blocks=%lu good=%lu ms=%lu "
                            "kbps=%lu\r\n",
                            (unsigned long)blocks, (unsigned long)ok,
                            (unsigned long)ms,
                            (unsigned long)(((uint64_t)ok * 500u) / ms));
            (void)snprintf(s_op_name, sizeof(s_op_name), "speed");
            s_op_addr = 0u; s_op_len = blocks;
            s_op_ok = (ok == blocks) ? 1u : 0u;
        }
        break;

    default:
        BSP_UART_SendString("USB err cmd=unknown\r\n");
        (void)snprintf(s_op_name, sizeof(s_op_name), "unknown");
        s_op_ok = 0u;
        break;
    }
}

static void cmd_finish(void)
{
    if (s_line_len != 0u) {
        s_line[s_line_len] = 0;
        BSP_UART_Printf("> %s\r\n", s_line);
        cmd_execute(s_line);
        s_line_len = 0u;
    }
}

static void cmd_poll(void)
{
    uint8_t ch;

    while (rx_pop(&ch) == 0) {
        if (ch == '\r' || ch == '\n') {
            cmd_finish();
        } else {
            if (s_line_len < (uint16_t)(sizeof(s_line) - 1u)) {
                s_line[s_line_len++] = (char)ch;
            }
            s_last_rx_tick = HAL_GetTick();
        }
    }
    if (s_line_len != 0u &&
        (HAL_GetTick() - s_last_rx_tick) >= 150u) {
        cmd_finish();
    }
}

/* ---- USB host user callback ------------------------------------------ */
static void USBH_UserProcess(USBH_HandleTypeDef *phost, uint8_t id)
{
    (void)phost;
    switch (id) {
    case HOST_USER_CONNECTION:
        BSP_UART_SendString("[H] USB device connected\r\n");
        break;
    case HOST_USER_DISCONNECTION:
        BSP_UART_SendString("[H] USB device disconnected\r\n");
        s_ready = 0u;
        s_fat_ok = 0u;
        break;
    case HOST_USER_CLASS_SELECTED:
        BSP_UART_SendString("[H] MSC class selected\r\n");
        break;
    case HOST_USER_CLASS_ACTIVE:
        BSP_UART_SendString("[H] MSC class active\r\n");
        break;
    case HOST_USER_UNRECOVERED_ERROR:
        BSP_UART_SendString("[H] USB unrecovered error\r\n");
        break;
    default:
        break;
    }
}

int main(void)
{
    uint32_t err;
    uint32_t sdclk_mhz = 100u;
    uint16_t *fb = (uint16_t *)FB0_ADDR;
    uint8_t last_ready = 0u;
    uint32_t last_ui = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);
    rx_irq_start();

    BSP_UART_SendString("\r\n[Appendix H] USB3300 HS host tool + 3.2\" LCD + PC UI\r\n");

    /* LCD/SDRAM first: its init takes ~200 ms and must not delay the host
     * state machine once USBH_Start() has been called. */
    EXP_FpgaBusIsolate();
    if (sdram_init() != 0) fail_loop("[H] SDRAM init FAILED\r\n");
    err = walk_probe();
    if (err != 0u) {
        if (sdram_apply(FMC_SDRAM_CLOCK_PERIOD_3) != 0) fail_loop("[H] SDRAM re-init FAILED\r\n");
        sdclk_mhz = 67u;
        err = walk_probe();
    }
    BSP_UART_Printf("[H] SDRAM ready, SDCLK=%lu MHz, walk_err=%lu/256\r\n",
                    (unsigned long)sdclk_mhz, (unsigned long)err);
    if (err != 0u) fail_loop("[H] SDRAM data unstable\r\n");

    panel_gpio_init();
    panel_init_registers();
    if (ltdc_init() != 0) fail_loop("[H] LTDC init FAILED\r\n");
    HAL_GPIO_WritePin(PANEL_BL_PORT, PANEL_BL_PIN, GPIO_PIN_SET);
    HAL_Delay(100u);

    /* ---- OTG_HS + USB3300 ULPI --------------------------------------- */
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_ULPI_CLK_ENABLE();
    BSP_UART_Printf("[H] GSNPSID=0x%08lX (0/0xFFFFFFFF = core not clocked)\r\n",
                    (unsigned long)USB_OTG_HS->GSNPSID);
    {
        uint32_t edges = ulpi_clk_probe();
        s_ulpi_khz = edges / 10u;
        BSP_UART_Printf("[H] ULPI CLK probe: %lu edges/10ms = %lu kHz %s\r\n",
                        (unsigned long)edges, (unsigned long)s_ulpi_khz,
                        (edges > 100000u) ? "(PHY running)"
                                          : "(NO ULPI CLOCK!)");
    }

    if (USBH_Init(&hUsbHostFS, USBH_UserProcess, 0u) != USBH_OK) {
        fail_loop("[H] USBH_Init FAILED\r\n");
    }
    if (USBH_RegisterClass(&hUsbHostFS, USBH_MSC_CLASS) != USBH_OK) {
        fail_loop("[H] MSC class register FAILED\r\n");
    }
    HAL_Delay(50u);
    if (USBH_Start(&hUsbHostFS) != USBH_OK) {
        fail_loop("[H] USBH_Start FAILED\r\n");
    }
    BSP_UART_Printf("[H] GUSBCFG=0x%08lX HPRT0=0x%08lX\r\n",
                    (unsigned long)USB_OTG_HS->GUSBCFG,
                    (unsigned long)(*(volatile uint32_t *)
                        ((uint32_t)USB_OTG_HS + USB_OTG_HOST_PORT_BASE)));

    if ((USB_OTG_HS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) {
        uint32_t t0;

        BSP_UART_SendString("[H] CSRST stuck -> manual reset pulse\r\n");
        USB_OTG_HS->GUSBCFG |= USB_OTG_GUSBCFG_FHMOD;
        USB_OTG_HS->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
        t0 = HAL_GetTick();
        while (((USB_OTG_HS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) &&
               ((HAL_GetTick() - t0) < 100u)) {
        }
        if ((USB_OTG_HS->GRSTCTL & USB_OTG_GRSTCTL_CSRST) == 0u) {
            (void)HAL_HCD_DeInit(&hhcd);
            HAL_Delay(5u);
            if (HAL_HCD_Init(&hhcd) == HAL_OK) {
                (void)HAL_HCD_Start(&hhcd);
                HAL_Delay(10u);
            }
        }
    }

    ui_static(fb);
    (void)snprintf(s_op_name, sizeof(s_op_name), "boot");
    s_op_addr = 0u; s_op_len = 0u; s_op_ok = 1u;
    ui_show(fb, s_op_name);
    BSP_UART_SendString("[H] commands: S | P | D | M | L | R lba | T blocks\r\n");
    BSP_UART_SendString("[H] waiting for U-disk (plug into the USB-A port)\r\n");

    for (;;) {
        (void)USBH_Process(&hUsbHostFS);
        cmd_poll();

        if (USBH_MSC_UnitIsReady(&hUsbHostFS, 0u) != 0u) {
            MSC_LUNTypeDef lun;

            (void)memset(&lun, 0, sizeof(lun));
            if (last_ready == 0u &&
                USBH_MSC_GetLUNInfo(&hUsbHostFS, 0u, &lun) == USBH_OK &&
                lun.capacity.block_nbr != 0u) {
                last_ready = 1u;
                s_ready = 1u;
                s_lun = lun;
                BSP_UART_SendString("[H] U-disk ready\r\n");
                disk_info();
                (void)fat_parse();
                (void)snprintf(s_op_name, sizeof(s_op_name), "ready");
                s_op_ok = 1u;
            }
        } else {
            last_ready = 0u;
            s_ready = 0u;
        }

        if ((HAL_GetTick() - last_ui) >= 250u) {
            last_ui = HAL_GetTick();
            ui_show(fb, s_op_name);
            BSP_LED_Toggle(1);
        }

        HAL_Delay(5u);
    }
}
