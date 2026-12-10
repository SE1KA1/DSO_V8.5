/**
 * @file main.c
 * @brief Appendix F: W25Q256 32 MB QSPI NOR flash tool.
 *
 * Built on the Lab15 panel/text stack, this is an interactive tool:
 *
 *   - QSPI_BK1, 4-byte address mode, whole 32 MB addressable;
 *   - JEDEC ID / status / QE detection at boot;
 *   - sector erase, page program, read and verify over USART1;
 *   - a boot counter kept in the last 4 KB sector;
 *   - the 3.2" panel mirrors the last operation and the device state.
 *
 * The two LCD-safe pin maps are probed.  The vendor map (PF10/PG6) is not
 * tried because those pins are the panel DE / R7.
 *
 * Commands (one line each):
 *   S                        status
 *   R <addr> <len>           read, hex dump
 *   W <addr> <hex>           erase covered sectors, then page program
 *   E <addr> <len>           sector erase (max 1 MB per command)
 *   V <addr> <len> <hex>     verify
 *   Q <addr> <len>           quad read (QE must be set)
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "bsp_delay.h"
#include "font_data.h"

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

/* ---- W25Q256 QSPI NOR flash (Lab16) ---------------------------------- */
#define FLASH_SIZE_BYTES    0x02000000UL          /* 32 MB */
#define FLASH_PAGE_SIZE     256u
#define FLASH_SECTOR_SIZE   4096u
#define FLASH_COUNTER_ADDR  (FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)
#define FLASH_ERASE_MAX     0x00100000UL          /* 1 MB per E command */
#define QSPI_TIMEOUT_MS     1000u

#define CMD_WRITE_ENABLE    0x06u
#define CMD_READ_STATUS1    0x05u
#define CMD_READ_STATUS2    0x35u
#define CMD_WRITE_STATUS2   0x31u
#define CMD_READ4B          0x13u
#define CMD_FAST_READ4B     0x0Cu
#define CMD_QUAD_READ4B     0x6Cu
#define CMD_PAGE_PROGRAM4B  0x12u
#define CMD_SECTOR_ERASE4B  0x21u
#define CMD_JEDEC_ID        0x9Fu
#define CMD_ENTER_4BYTE     0xB7u

QSPI_HandleTypeDef hqspi;

typedef struct {
    GPIO_TypeDef *port;
    uint16_t pin;
    uint32_t af;
} qspi_pin_t;

typedef struct {
    const char *name;
    qspi_pin_t clk;
    qspi_pin_t ncs;
    qspi_pin_t io[4];
} qspi_map_t;

/* LCD-safe maps only.  The vendor map (PF10/PG6) is deliberately absent:
 * PF10 is the panel DE and PG6 is R7, so it cannot coexist with the UI. */
static const qspi_map_t s_maps[] = {
    {
        "PB2/PB6/PF6-9 (schematic)",
        { GPIOB, GPIO_PIN_2, GPIO_AF9_QUADSPI },
        { GPIOB, GPIO_PIN_6, GPIO_AF10_QUADSPI },
        {
            { GPIOF, GPIO_PIN_8, GPIO_AF10_QUADSPI },
            { GPIOF, GPIO_PIN_9, GPIO_AF10_QUADSPI },
            { GPIOF, GPIO_PIN_7, GPIO_AF9_QUADSPI },
            { GPIOF, GPIO_PIN_6, GPIO_AF9_QUADSPI },
        },
    },
    {
        "PB2/PB6/PD11-13/PE2",
        { GPIOB, GPIO_PIN_2, GPIO_AF9_QUADSPI },
        { GPIOB, GPIO_PIN_6, GPIO_AF10_QUADSPI },
        {
            { GPIOD, GPIO_PIN_11, GPIO_AF9_QUADSPI },
            { GPIOD, GPIO_PIN_12, GPIO_AF9_QUADSPI },
            { GPIOE, GPIO_PIN_2,  GPIO_AF9_QUADSPI },
            { GPIOD, GPIO_PIN_13, GPIO_AF9_QUADSPI },
        },
    },
};
#define MAP_COUNT (sizeof(s_maps) / sizeof(s_maps[0]))

static const qspi_map_t *s_map;
static uint8_t s_jedec[3];
static uint8_t s_sr1;
static uint8_t s_sr2;

static void qspi_set_pin(const qspi_pin_t *p)
{
    GPIO_InitTypeDef gpio = {0};

    if (p->port == GPIOB) {
        __HAL_RCC_GPIOB_CLK_ENABLE();
    } else if (p->port == GPIOD) {
        __HAL_RCC_GPIOD_CLK_ENABLE();
    } else if (p->port == GPIOE) {
        __HAL_RCC_GPIOE_CLK_ENABLE();
    } else if (p->port == GPIOF) {
        __HAL_RCC_GPIOF_CLK_ENABLE();
    }

    gpio.Pin = p->pin;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = p->af;
    HAL_GPIO_Init(p->port, &gpio);
}

static void qspi_apply_map(const qspi_map_t *map)
{
    uint32_t i;

    s_map = map;
    qspi_set_pin(&map->clk);
    qspi_set_pin(&map->ncs);
    for (i = 0u; i < 4u; i++) {
        qspi_set_pin(&map->io[i]);
    }
}

static int qspi_core_init(void)
{
    __HAL_RCC_QSPI_CLK_ENABLE();

    (void)memset(&hqspi, 0, sizeof(hqspi));
    hqspi.Instance = QUADSPI;
    hqspi.Init.ClockPrescaler = 3u;            /* HCLK 200 / 4 = 50 MHz */
    hqspi.Init.FifoThreshold = 4u;
    hqspi.Init.SampleShifting = QSPI_SAMPLE_SHIFTING_NONE;
    hqspi.Init.FlashSize = 24u;                /* 2^(24+1) = 32 MB */
    hqspi.Init.ChipSelectHighTime = QSPI_CS_HIGH_TIME_4_CYCLE;
    hqspi.Init.ClockMode = QSPI_CLOCK_MODE_0;
    hqspi.Init.FlashID = QSPI_FLASH_ID_1;
    hqspi.Init.DualFlash = QSPI_DUALFLASH_DISABLE;

    return (HAL_QSPI_Init(&hqspi) == HAL_OK) ? 0 : -1;
}

static int qspi_read_status(uint8_t instruction, uint8_t *value)
{
    QSPI_CommandTypeDef cmd;
    uint8_t buf[1] = {0u};

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = instruction;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.AddressMode = QSPI_ADDRESS_NONE;
    cmd.DataMode = QSPI_DATA_1_LINE;
    cmd.NbData = 1u;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    if (HAL_QSPI_Receive(&hqspi, buf, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    *value = buf[0];
    return 0;
}

static int qspi_read_jedec(uint8_t id[3])
{
    QSPI_CommandTypeDef cmd;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_JEDEC_ID;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.AddressMode = QSPI_ADDRESS_NONE;
    cmd.DataMode = QSPI_DATA_1_LINE;
    cmd.NbData = 3u;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return (HAL_QSPI_Receive(&hqspi, id, QSPI_TIMEOUT_MS) == HAL_OK) ? 0 : -1;
}

static int qspi_enter_4byte(void)
{
    QSPI_CommandTypeDef cmd;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_ENTER_4BYTE;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.AddressMode = QSPI_ADDRESS_NONE;
    cmd.DataMode = QSPI_DATA_NONE;
    cmd.NbData = 0u;

    return (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) == HAL_OK) ? 0 : -1;
}

static int qspi_write_enable(void)
{
    QSPI_CommandTypeDef cmd;
    uint8_t status = 0u;
    uint32_t guard = 0u;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_WRITE_ENABLE;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.AddressMode = QSPI_ADDRESS_NONE;
    cmd.DataMode = QSPI_DATA_NONE;
    cmd.NbData = 0u;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }

    /* WEL is SR1 bit 1. */
    do {
        if (qspi_read_status(CMD_READ_STATUS1, &status) != 0) {
            return -1;
        }
        if ((status & 0x02u) != 0u) {
            return 0;
        }
        HAL_Delay(1u);
    } while (++guard < 100u);

    return -1;
}

static int qspi_wait_busy(void)
{
    uint8_t status = 0u;
    uint32_t guard = 0u;

    do {
        if (qspi_read_status(CMD_READ_STATUS1, &status) != 0) {
            return -1;
        }
        if ((status & 0x01u) == 0u) {
            return 0;
        }
        HAL_Delay(1u);
    } while (++guard < 2000u);

    return -1;
}

static int qspi_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    QSPI_CommandTypeDef cmd;

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_READ4B;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.Address = addr;
    cmd.AddressSize = QSPI_ADDRESS_32_BITS;
    cmd.AddressMode = QSPI_ADDRESS_1_LINE;
    cmd.DataMode = QSPI_DATA_1_LINE;
    cmd.NbData = len;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return (HAL_QSPI_Receive(&hqspi, buf, QSPI_TIMEOUT_MS) == HAL_OK) ? 0 : -1;
}

static int qspi_quad_read(uint32_t addr, uint8_t *buf, uint32_t len)
{
    QSPI_CommandTypeDef cmd;

    /* 0x6C is Fast Read Quad Output (1-1-4): the address stays on IO0,
     * only the data phase uses four lines.  Putting the address on four
     * lines (1-4-4) desynchronises the flash and reads garbage. */
    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_QUAD_READ4B;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.Address = addr;
    cmd.AddressSize = QSPI_ADDRESS_32_BITS;
    cmd.AddressMode = QSPI_ADDRESS_1_LINE;
    cmd.DataMode = QSPI_DATA_4_LINES;
    cmd.NbData = len;
    cmd.DummyCycles = 8u;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return (HAL_QSPI_Receive(&hqspi, buf, QSPI_TIMEOUT_MS) == HAL_OK) ? 0 : -1;
}

static int qspi_sector_erase(uint32_t addr)
{
    QSPI_CommandTypeDef cmd;

    if (qspi_write_enable() != 0) {
        return -1;
    }

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_SECTOR_ERASE4B;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.Address = addr;
    cmd.AddressSize = QSPI_ADDRESS_32_BITS;
    cmd.AddressMode = QSPI_ADDRESS_1_LINE;
    cmd.DataMode = QSPI_DATA_NONE;
    cmd.NbData = 0u;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return qspi_wait_busy();
}

static int qspi_page_program(uint32_t addr, const uint8_t *data, uint32_t len)
{
    QSPI_CommandTypeDef cmd;

    if (qspi_write_enable() != 0) {
        return -1;
    }

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_PAGE_PROGRAM4B;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.Address = addr;
    cmd.AddressSize = QSPI_ADDRESS_32_BITS;
    cmd.AddressMode = QSPI_ADDRESS_1_LINE;
    cmd.DataMode = QSPI_DATA_1_LINE;
    cmd.NbData = len;

    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    if (HAL_QSPI_Transmit(&hqspi, (uint8_t *)data, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return qspi_wait_busy();
}

/* NOR is erased one 4 KB sector at a time. */
static int flash_erase_range(uint32_t addr, uint32_t len, uint32_t *sectors)
{
    uint32_t first = addr & ~(FLASH_SECTOR_SIZE - 1u);
    uint32_t last = (addr + len - 1u) & ~(FLASH_SECTOR_SIZE - 1u);
    uint32_t a;

    *sectors = 0u;
    for (a = first; a <= last; a += FLASH_SECTOR_SIZE) {
        if (qspi_sector_erase(a) != 0) {
            return -1;
        }
        (*sectors)++;
    }
    return 0;
}

static int flash_write(uint32_t addr, const uint8_t *buf, uint32_t len,
                       uint32_t *sectors)
{
    uint32_t done = 0u;

    if (flash_erase_range(addr, len, sectors) != 0) {
        return -1;
    }
    while (done < len) {
        uint32_t room = FLASH_PAGE_SIZE - ((addr + done) % FLASH_PAGE_SIZE);
        uint32_t take = (len - done < room) ? (len - done) : room;

        if (qspi_page_program(addr + done, buf + done, take) != 0) {
            return -1;
        }
        done += take;
    }
    return 0;
}

static int flash_read_chunked(uint32_t addr, uint8_t *buf, uint32_t len)
{
    return qspi_read(addr, buf, len);
}

static int flash_set_qe(void)
{
    QSPI_CommandTypeDef cmd;
    uint8_t sr2;

    if (qspi_read_status(CMD_READ_STATUS2, &sr2) != 0) {
        return -1;
    }
    if ((sr2 & 0x02u) != 0u) {
        return 0;
    }
    if (qspi_write_enable() != 0) {
        return -1;
    }

    (void)memset(&cmd, 0, sizeof(cmd));
    cmd.Instruction = CMD_WRITE_STATUS2;
    cmd.InstructionMode = QSPI_INSTRUCTION_1_LINE;
    cmd.AddressMode = QSPI_ADDRESS_NONE;
    cmd.DataMode = QSPI_DATA_1_LINE;
    cmd.NbData = 1u;

    sr2 = (uint8_t)(sr2 | 0x02u);
    if (HAL_QSPI_Command(&hqspi, &cmd, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    if (HAL_QSPI_Transmit(&hqspi, &sr2, QSPI_TIMEOUT_MS) != HAL_OK) {
        return -1;
    }
    return qspi_wait_busy();
}

/* Probe the LCD-safe pin maps; a plausible JEDEC ID selects the right one. */
static int qspi_find_map(void)
{
    uint32_t i;

    for (i = 0u; i < MAP_COUNT; i++) {
        BSP_UART_Printf("[F] trying QSPI map %s\r\n", s_maps[i].name);
        qspi_apply_map(&s_maps[i]);
        if (qspi_core_init() != 0) {
            BSP_UART_SendString("[F]   HAL_QSPI_Init FAILED\r\n");
            continue;
        }
        if (qspi_enter_4byte() != 0) {
            BSP_UART_SendString("[F]   EN4B FAILED\r\n");
            continue;
        }
        (void)memset(s_jedec, 0, sizeof(s_jedec));
        if (qspi_read_jedec(s_jedec) != 0) {
            BSP_UART_SendString("[F]   JEDEC read FAILED\r\n");
            continue;
        }
        BSP_UART_Printf("[F]   ID = %02X %02X %02X\r\n",
                        s_jedec[0], s_jedec[1], s_jedec[2]);
        if (s_jedec[0] != 0x00u && s_jedec[0] != 0xFFu) {
            return 0;
        }
    }
    return -1;
}

/* ---- USART1 RX interrupt + ring (a 115200 line lasts <1 ms) ---------- */
#define RX_RING_SIZE 256u
static volatile uint8_t  s_rx_ring[RX_RING_SIZE];
static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;

void USART1_IRQHandler(void)
{
    uint32_t isr = USART1->ISR;

    if ((isr & (USART_ISR_RXNE | USART_ISR_ORE)) != 0u) {
        uint8_t b = (uint8_t)USART1->RDR;   /* reading RDR clears RXNE/ORE */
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
static char s_line[256];
static uint16_t s_line_len;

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
        int d = (base == 16) ? hex_val(*s) : (*s >= '0' && *s <= '9' ? *s - '0' : -1);
        if (d < 0) return -1;
        v = v * (uint32_t)base + (uint32_t)d;
        s++;
    }
    *out = v;
    return 0;
}

static int parse_hex_bytes(const char *s, uint8_t *buf, uint16_t max,
                           uint16_t *count)
{
    uint16_t n = 0u;

    if (s == NULL) return -1;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    while (*s != 0) {
        int hi = hex_val(s[0]);
        int lo = hex_val(s[1]);
        if (hi < 0 || lo < 0 || n >= max) return -1;
        buf[n++] = (uint8_t)((hi << 4) | lo);
        s += 2;
    }
    *count = n;
    return 0;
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
static uint16_t s_boot_counter;

static void ui_static(uint16_t *fb)
{
    lcd_fill(fb, COL_BG);
    lcd_rect(fb, 0u, 0u, LCD_W, 60u, COL_BAR);
    draw_text(fb, 20u, 14u, "QSPI FLASH TOOL", COL_WHITE, COL_BAR);
    lcd_rect(fb, 0u, 392u, LCD_W, 80u, COL_BAR);
    draw_text(fb, 20u, 396u, "S | R addr len | W addr hex", COL_CYAN, COL_BAR);
    draw_text(fb, 20u, 432u, "E addr len | V addr len hex | Q addr len",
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

static void ui_show(uint16_t *fb, const char *op, uint32_t addr, uint32_t len,
                    int ok)
{
    char v[80];

    (void)snprintf(v, sizeof(v), "0x%08lX", (unsigned long)addr);
    ui_value(fb, 78u, "ADDR :", v, COL_CYAN);
    (void)snprintf(v, sizeof(v), "%lu bytes", (unsigned long)len);
    ui_value(fb, 122u, "LEN  :", v, COL_CYAN);
    ui_value(fb, 166u, "LAST :", op, COL_ACCENT);
    ui_value(fb, 210u, "RES  :", ok ? "OK" : "ERROR",
             ok ? COL_GREEN : COL_YELLOW);
    (void)snprintf(v, sizeof(v), "%u", (unsigned)s_boot_counter);
    ui_value(fb, 254u, "BOOT :", v, COL_WHITE);
    ui_value(fb, 298u, "DEV  :", "W25Q256 32 MB QSPI NOR", COL_WHITE);
    (void)snprintf(v, sizeof(v), "%02X %02X %02X  SR1=%02X SR2=%02X",
                   s_jedec[0], s_jedec[1], s_jedec[2], s_sr1, s_sr2);
    ui_value(fb, 342u, "ID   :", v, COL_WHITE);
}

static void cmd_execute(char *line)
{
    char *p = line;
    char *cmd = next_token(&p);
    char *a;
    char *b;
    char *d;
    uint32_t addr;
    uint32_t len;
    uint32_t sectors = 0u;
    uint16_t n;
    uint8_t buf[256];
    int rc = -1;

    if (cmd == NULL) return;

    switch (cmd[0]) {
    case 'S':
    case 's':
        BSP_UART_Printf("FLASH ok cmd=status jedec=%02X%02X%02X size=%lu "
                        "page=%u sector=%u sr1=0x%02X sr2=0x%02X qe=%u addr=4byte\r\n",
                        s_jedec[0], s_jedec[1], s_jedec[2],
                        (unsigned long)FLASH_SIZE_BYTES,
                        (unsigned)FLASH_PAGE_SIZE, (unsigned)FLASH_SECTOR_SIZE,
                        s_sr1, s_sr2, (unsigned)((s_sr2 >> 1) & 1u));
        (void)snprintf(s_op_name, sizeof(s_op_name), "status");
        s_op_addr = 0u;
        s_op_len = 0u;
        s_op_ok = 1u;
        break;

    case 'R':
    case 'r':
        a = next_token(&p);
        b = next_token(&p);
        if (parse_u32(a, 16, &addr) != 0 || parse_u32(b, 10, &len) != 0 ||
            len == 0u || len > sizeof(buf) || addr + len > FLASH_SIZE_BYTES) {
            BSP_UART_SendString("FLASH err cmd=read param\r\n");
            break;
        }
        if (flash_read_chunked(addr, buf, len) != 0) {
            BSP_UART_SendString("FLASH err cmd=read qspi\r\n");
            break;
        }
        BSP_UART_Printf("FLASH data addr=0x%08lX len=%lu hex=",
                        (unsigned long)addr, (unsigned long)len);
        for (n = 0u; n < len; n++) BSP_UART_Printf("%02X", buf[n]);
        BSP_UART_SendString("\r\n");
        (void)snprintf(s_op_name, sizeof(s_op_name), "read");
        s_op_addr = addr; s_op_len = len; s_op_ok = 1u;
        rc = 0;
        break;

    case 'W':
    case 'w':
        a = next_token(&p);
        d = next_token(&p);
        if (parse_u32(a, 16, &addr) != 0 ||
            parse_hex_bytes(d, buf, sizeof(buf), &n) != 0 || n == 0u ||
            addr + n > FLASH_SIZE_BYTES) {
            BSP_UART_SendString("FLASH err cmd=write param\r\n");
            break;
        }
        rc = flash_write(addr, buf, n, &sectors);
        BSP_UART_Printf("FLASH %s cmd=write addr=0x%08lX len=%u sectors=%lu\r\n",
                        rc == 0 ? "ok" : "err", (unsigned long)addr,
                        (unsigned)n, (unsigned long)sectors);
        (void)snprintf(s_op_name, sizeof(s_op_name), "write");
        s_op_addr = addr; s_op_len = n;
        s_op_ok = (rc == 0) ? 1u : 0u;
        break;

    case 'E':
    case 'e':
        a = next_token(&p);
        b = next_token(&p);
        if (parse_u32(a, 16, &addr) != 0 || parse_u32(b, 10, &len) != 0 ||
            len == 0u || len > FLASH_ERASE_MAX ||
            addr + len > FLASH_SIZE_BYTES) {
            BSP_UART_SendString("FLASH err cmd=erase param (max 1 MB)\r\n");
            break;
        }
        rc = flash_erase_range(addr, len, &sectors);
        BSP_UART_Printf("FLASH %s cmd=erase addr=0x%08lX len=%lu sectors=%lu\r\n",
                        rc == 0 ? "ok" : "err", (unsigned long)addr,
                        (unsigned long)len, (unsigned long)sectors);
        (void)snprintf(s_op_name, sizeof(s_op_name), "erase");
        s_op_addr = addr; s_op_len = len;
        s_op_ok = (rc == 0) ? 1u : 0u;
        break;

    case 'V':
    case 'v':
        a = next_token(&p);
        b = next_token(&p);
        d = next_token(&p);
        if (parse_u32(a, 16, &addr) != 0 || parse_u32(b, 10, &len) != 0 ||
            parse_hex_bytes(d, buf, sizeof(buf), &n) != 0 ||
            n != len || addr + len > FLASH_SIZE_BYTES) {
            BSP_UART_SendString("FLASH err cmd=verify param\r\n");
            break;
        }
        {
            uint8_t rb[256];
            uint16_t bad = 0u;
            if (flash_read_chunked(addr, rb, len) != 0) {
                BSP_UART_SendString("FLASH err cmd=verify qspi\r\n");
                break;
            }
            for (n = 0u; n < len; n++) if (rb[n] != buf[n]) bad++;
            BSP_UART_Printf("FLASH %s cmd=verify addr=0x%08lX len=%lu bad=%u\r\n",
                            bad == 0u ? "ok" : "err", (unsigned long)addr,
                            (unsigned long)len, (unsigned)bad);
            (void)snprintf(s_op_name, sizeof(s_op_name), "verify");
            s_op_addr = addr; s_op_len = len;
            s_op_ok = (bad == 0u) ? 1u : 0u;
            rc = 0;
        }
        break;

    case 'Q':
    case 'q':
        a = next_token(&p);
        b = next_token(&p);
        if (parse_u32(a, 16, &addr) != 0 || parse_u32(b, 10, &len) != 0 ||
            len == 0u || len > sizeof(buf) || addr + len > FLASH_SIZE_BYTES) {
            BSP_UART_SendString("FLASH err cmd=quad param\r\n");
            break;
        }
        if (qspi_quad_read(addr, buf, len) != 0) {
            BSP_UART_SendString("FLASH err cmd=quad qspi (QE not set?)\r\n");
            break;
        }
        BSP_UART_Printf("FLASH data cmd=quad addr=0x%08lX len=%lu hex=",
                        (unsigned long)addr, (unsigned long)len);
        for (n = 0u; n < len; n++) BSP_UART_Printf("%02X", buf[n]);
        BSP_UART_SendString("\r\n");
        (void)snprintf(s_op_name, sizeof(s_op_name), "quad");
        s_op_addr = addr; s_op_len = len; s_op_ok = 1u;
        rc = 0;
        break;

    default:
        BSP_UART_SendString("FLASH err cmd=unknown\r\n");
        (void)snprintf(s_op_name, sizeof(s_op_name), "unknown");
        s_op_ok = 0u;
        break;
    }
    (void)rc;
}

static uint32_t s_last_rx_tick;

static void cmd_finish(void)
{
    if (s_line_len != 0u) {
        s_line[s_line_len] = 0;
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
    /* A pasted block or a single "send" often has no trailing CR/LF on the
     * last line; 150 ms of silence means the line is complete. */
    if (s_line_len != 0u &&
        (HAL_GetTick() - s_last_rx_tick) >= 150u) {
        cmd_finish();
    }
}

static void boot_counter_update(void)
{
    uint8_t v[4] = {0u, 0u, 0u, 0u};
    uint16_t magic = 0u;
    uint16_t counter = 1u;
    uint32_t sectors = 0u;

    if (qspi_read(FLASH_COUNTER_ADDR, v, 4u) == 0) {
        magic = (uint16_t)(v[0] | ((uint16_t)v[1] << 8));
        counter = (uint16_t)(v[2] | ((uint16_t)v[3] << 8));
        if (magic != 0x5A5Au || counter == 0xFFFFu) {
            counter = 1u;
        } else {
            counter++;
        }
    }
    v[0] = (uint8_t)(0x5Au);
    v[1] = (uint8_t)(0x5Au);
    v[2] = (uint8_t)(counter & 0xFFu);
    v[3] = (uint8_t)(counter >> 8);
    if (flash_write(FLASH_COUNTER_ADDR, v, 4u, &sectors) == 0) {
        s_boot_counter = counter;
    } else {
        s_boot_counter = 0u;
    }
}

int main(void)
{
    uint32_t err;
    uint32_t sdclk_mhz = 100u;
    uint16_t *fb = (uint16_t *)FB0_ADDR;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);
    rx_irq_start();

    BSP_UART_SendString("\r\n[Appendix F] W25Q256 32 MB QSPI flash tool + 3.2\" LCD + PC UI\r\n");

    if (qspi_find_map() != 0) {
        fail_loop("[F] no usable QSPI mapping (check the board)\r\n");
    }
    BSP_UART_Printf("[F] QSPI map %s, ID %02X %02X %02X\r\n", s_map->name,
                    s_jedec[0], s_jedec[1], s_jedec[2]);
    if (s_jedec[0] == 0xEFu && s_jedec[1] == 0x40u && s_jedec[2] == 0x19u) {
        BSP_UART_SendString("[F] Winbond W25Q256 detected, 32 MB, page 256, sector 4 KB\r\n");
    } else {
        BSP_UART_Printf("[F] warning: unexpected JEDEC ID (expect EF 40 19)\r\n");
    }
    (void)qspi_read_status(CMD_READ_STATUS1, &s_sr1);
    (void)qspi_read_status(CMD_READ_STATUS2, &s_sr2);
    if (flash_set_qe() == 0) {
        (void)qspi_read_status(CMD_READ_STATUS2, &s_sr2);
    }
    BSP_UART_Printf("[F] SR1=0x%02X SR2=0x%02X (QE=%u)\r\n",
                    s_sr1, s_sr2, (unsigned)((s_sr2 >> 1) & 1u));

    boot_counter_update();
    BSP_UART_Printf("[F] boot counter=%u (last 4 KB sector)\r\n",
                    (unsigned)s_boot_counter);

    EXP_FpgaBusIsolate();
    if (sdram_init() != 0) fail_loop("[F] SDRAM init FAILED\r\n");
    err = walk_probe();
    if (err != 0u) {
        if (sdram_apply(FMC_SDRAM_CLOCK_PERIOD_3) != 0) fail_loop("[F] SDRAM re-init FAILED\r\n");
        sdclk_mhz = 67u;
        err = walk_probe();
    }
    BSP_UART_Printf("[F] SDRAM ready, SDCLK=%lu MHz, walk_err=%lu/256\r\n",
                    (unsigned long)sdclk_mhz, (unsigned long)err);
    if (err != 0u) fail_loop("[F] SDRAM data unstable\r\n");

    panel_gpio_init();
    panel_init_registers();
    if (ltdc_init() != 0) fail_loop("[F] LTDC init FAILED\r\n");
    HAL_GPIO_WritePin(PANEL_BL_PORT, PANEL_BL_PIN, GPIO_PIN_SET);
    HAL_Delay(200u);

    ui_static(fb);
    (void)snprintf(s_op_name, sizeof(s_op_name), "boot");
    s_op_addr = 0u; s_op_len = 0u; s_op_ok = 1u;
    ui_show(fb, s_op_name, s_op_addr, s_op_len, 1);
    BSP_UART_SendString("[F] commands: S | R addr len | W addr hex | E addr len | V addr len hex | Q addr len\r\n");

    for (;;) {
        cmd_poll();
        ui_show(fb, s_op_name, s_op_addr, s_op_len, (int)s_op_ok);
        BSP_LED_Toggle(1);
        HAL_Delay(50u);
    }
}
