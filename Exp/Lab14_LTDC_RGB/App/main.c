/**
 * @file main.c
 * @brief Lab14: LTDC + 3.2" RGB panel (TK032F8004, ILI9806E controller).
 *
 * The panel is scanned natively as 480 x 800 (portrait) at 24.4 MHz pixel
 * clock (PLL3: 25 MHz / 5 * 88 / 18).  On the teaching board it is mounted
 * landscape, so the drawing helpers map a logical 800 x 480 coordinate
 * space onto the native buffer (LAB14_ROTATE, 90 by default).
 *
 * Framebuffers live in the SDRAM (RGB565, 480*800*2 = 768000 bytes each);
 * the SDRAM window is non-cacheable, so the LTDC always sees what the CPU
 * wrote without any cache maintenance.
 *
 * Demo sequence
 *   A. full-screen red / green / blue / white / black
 *   B. eight vertical colour bars
 *   C. double buffering: a box moves across the screen, the layer address
 *      is switched after each frame is drawn in the back buffer
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "bsp_delay.h"

#include <string.h>

/* ---- panel / LTDC ---------------------------------------------------- */
#define PANEL_W   480u
#define PANEL_H   800u

/* Landscape (long edge towards the user).  On this mount 270 puts the
 * logical origin at the user's top-left; 90 gives the same picture
 * rotated by 180 degrees.  0/180 are for a portrait mount. */
#define LAB14_ROTATE   270

#if (LAB14_ROTATE == 0) || (LAB14_ROTATE == 180)
#define LCD_W     PANEL_W
#define LCD_H     PANEL_H
#else
#define LCD_W     PANEL_H
#define LCD_H     PANEL_W
#endif

#define FB0_ADDR  ((uint32_t)0xC0000000UL)
#define FB1_ADDR  ((uint32_t)0xC00C0000UL)   /* +768 KB */

/* Panel control interface: 3-wire serial (0x70 = command, 0x72 = data).
 * New TK032F8004 adapter: CS on pin 39 = PH6 (was PG10 on the old one). */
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
#define COL_RED      RGB565(255u, 0u, 0u)
#define COL_GREEN    RGB565(0u, 255u, 0u)
#define COL_BLUE     RGB565(0u, 0u, 255u)
#define COL_CYAN     RGB565(0u, 255u, 255u)
#define COL_MAGENTA  RGB565(255u, 0u, 255u)
#define COL_YELLOW   RGB565(255u, 255u, 0u)
#define COL_BG       RGB565(24u, 32u, 48u)
#define COL_ACCENT   RGB565(255u, 160u, 0u)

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

/* ---- SDRAM (same recipe as Lab12/13) --------------------------------- */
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

/* ---- panel control interface (bit-banged 3-wire) --------------------- */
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

    /* Backlight, active high. */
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

/* ILI9806E power-up sequence, taken from the validated DSO driver. */
static void panel_init_registers(void)
{
    static const uint8_t reg_b0[] = {0x05u};                      /* DPI enable */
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

    panel_write_cmd(0x01u);            /* software reset */
    BSP_DelayMs(10u);

    panel_write_cmd(0x11u);            /* sleep out */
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

    panel_write_cmd(0x3Au);            /* pixel format: RGB565 */
    panel_write_data(0x55u);

    panel_write_cmd(0x36u);            /* MADCTL: RGB order */
    panel_write_data(0x00u);
    BSP_DelayMs(10u);

    panel_write_cmd(0x29u);            /* display on */
    BSP_DelayMs(20u);
}

/* ---- LTDC ------------------------------------------------------------ */
static void ltdc_clock_init(void)
{
    RCC_PeriphCLKInitTypeDef periph = {0};

    /* PLL3: 25 MHz / 5 = 5 MHz VCO input; x88 = 440 MHz; /18 = 24.44 MHz */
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
        fail_loop("[Lab14] PLL3/LTDC clock FAILED\r\n");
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

    gpio.Pin = GPIO_PIN_10;                        /* LCD_DE */
    HAL_GPIO_Init(GPIOF, &gpio);

    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7;            /* LCD_R7, LCD_CLK */
    HAL_GPIO_Init(GPIOG, &gpio);

    gpio.Pin = GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12 |
               GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;   /* R3-R6, G2-G4 */
    HAL_GPIO_Init(GPIOH, &gpio);

    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_2 | GPIO_PIN_4 |
               GPIO_PIN_5 | GPIO_PIN_6 | GPIO_PIN_7 | GPIO_PIN_9 |
               GPIO_PIN_10;                        /* G5-G7, B4-B7, VS, HS */
    HAL_GPIO_Init(GPIOI, &gpio);

    gpio.Pin = GPIO_PIN_8;                         /* LCD_B3 */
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

    /* ILI9806E in RGB mode: HS/VS active high, DE active high,
     * pixel data sampled on the falling edge. */
    hltdc.Init.HSPolarity = LTDC_HSPOLARITY_AH;
    hltdc.Init.VSPolarity = LTDC_VSPOLARITY_AH;
    hltdc.Init.DEPolarity = LTDC_DEPOLARITY_AH;
    hltdc.Init.PCPolarity = LTDC_PCPOLARITY_IIPC;

    /* TK032F8004 timing: hsw = hbp = hfp = 1, vsw = vbp = vfp = 1.
     * Total = 482 x 802 -> 24.44 MHz / (482 * 802) = 63.2 Hz. */
    hltdc.Init.HorizontalSync = 0u;                 /* hsw - 1 */
    hltdc.Init.VerticalSync = 0u;                   /* vsw - 1 */
    hltdc.Init.AccumulatedHBP = 1u;                 /* hsw + hbp - 1 */
    hltdc.Init.AccumulatedVBP = 1u;                 /* vsw + vbp - 1 */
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

/* ---- drawing (logical 800x480 landscape) ----------------------------- */
static uint32_t fb_index(uint16_t x, uint16_t y)
{
    uint16_t nx;
    uint16_t ny;

#if (LAB14_ROTATE == 0)
    nx = x;
    ny = y;
#elif (LAB14_ROTATE == 90)
    nx = (uint16_t)(PANEL_W - 1u - y);
    ny = x;
#elif (LAB14_ROTATE == 180)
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

/* Four corner markers in logical coordinates: after the rotation mapping
 * they must land on the user's top-left / top-right / bottom-left /
 * bottom-right.  Any other arrangement means LAB14_ROTATE is wrong (or
 * the panel needs a mirror, see README). */
static void demo_orientation(uint16_t *fb)
{
    const uint16_t m = 80u;

    BSP_UART_SendString("[Lab14] 0: orientation check\r\n");
    BSP_UART_SendString("[Lab14]    expect RED top-left, GREEN top-right, BLUE bottom-left, YELLOW bottom-right\r\n");

    lcd_fill(fb, COL_BLACK);
    lcd_rect(fb, 0u, 0u, m, m, COL_RED);
    lcd_rect(fb, (uint16_t)(LCD_W - m), 0u, m, m, COL_GREEN);
    lcd_rect(fb, 0u, (uint16_t)(LCD_H - m), m, m, COL_BLUE);
    lcd_rect(fb, (uint16_t)(LCD_W - m), (uint16_t)(LCD_H - m), m, m, COL_YELLOW);
    HAL_Delay(5000u);
}

static void demo_colors(uint16_t *fb)
{
    static const uint16_t seq[] = { COL_RED, COL_GREEN, COL_BLUE, COL_WHITE, COL_BLACK };
    uint32_t i;

    BSP_UART_SendString("[Lab14] A: full-screen colours\r\n");
    for (i = 0u; i < (sizeof(seq) / sizeof(seq[0])); i++) {
        lcd_fill(fb, seq[i]);
        BSP_UART_Printf("[Lab14]  colour %lu\r\n", (unsigned long)i);
        HAL_Delay(1000u);
    }
}

static void demo_bars(uint16_t *fb)
{
    static const uint16_t bars[8] = {
        COL_WHITE, COL_YELLOW, COL_CYAN, COL_GREEN,
        COL_MAGENTA, COL_RED, COL_BLUE, COL_BLACK,
    };
    uint16_t bar_w = (uint16_t)(LCD_W / 8u);
    uint16_t i;

    BSP_UART_SendString("[Lab14] B: 8 colour bars\r\n");
    lcd_fill(fb, COL_BLACK);
    for (i = 0u; i < 8u; i++) {
        lcd_rect(fb, (uint16_t)(i * bar_w), 0u, bar_w, LCD_H, bars[i]);
    }
    HAL_Delay(3000u);
}

static void demo_double_buffer(void)
{
    uint16_t *bufs[2] = { (uint16_t *)FB0_ADDR, (uint16_t *)FB1_ADDR };
    uint32_t frame;
    uint8_t current = 0u;
    const uint16_t box = 90u;

    BSP_UART_SendString("[Lab14] C: double buffering, moving box\r\n");
    lcd_fill(bufs[0], COL_BG);
    lcd_fill(bufs[1], COL_BG);

    for (frame = 0u; frame < 60u; frame++) {
        uint16_t *back = bufs[current ^ 1u];
        uint16_t x = (uint16_t)((frame * 12u) % (LCD_W - box));
        uint16_t y = (uint16_t)((LCD_H - box) / 2u);

        /* Draw the whole frame in the back buffer, then hand it to LTDC. */
        lcd_fill(back, COL_BG);
        lcd_rect(back, x, y, box, box, COL_ACCENT);
        HAL_LTDC_SetAddress(&hltdc, (uint32_t)back, LTDC_LAYER_1);
        current ^= 1u;
        HAL_Delay(40u);
    }
}

int main(void)
{
    uint32_t err;
    uint32_t sdclk_mhz = 100u;
    uint32_t fps_x10;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab14] LTDC 3.2\" RGB panel TK032F8004 (ILI9806E)\r\n");
    BSP_UART_Printf("[Lab14] native %lux%lu, RGB565, framebuffer @0x%08lX/0x%08lX\r\n",
                    (unsigned long)PANEL_W, (unsigned long)PANEL_H,
                    (unsigned long)FB0_ADDR, (unsigned long)FB1_ADDR);
    BSP_UART_Printf("[Lab14] logical %lux%lu, rotate %lu deg\r\n",
                    (unsigned long)LCD_W, (unsigned long)LCD_H,
                    (unsigned long)LAB14_ROTATE);

    /* Keep the extension-board FPGA out of the way before touching FMC.
     * PH6/PH7/PH8 are reused by the panel's serial control interface, so
     * only PC6 (nCONFIG) and PE3 stay under our control afterwards. */
    EXP_FpgaBusIsolate();
    BSP_UART_SendString("[Lab14] extension FPGA held in reset (PC6 low)\r\n");

    if (sdram_init() != 0) {
        fail_loop("[Lab14] SDRAM init FAILED\r\n");
    }
    err = walk_probe();
    if (err != 0u) {
        BSP_UART_Printf("[Lab14] %lu/256 errors at 100 MHz, retry at 67 MHz\r\n",
                        (unsigned long)err);
        if (sdram_apply(FMC_SDRAM_CLOCK_PERIOD_3) != 0) {
            fail_loop("[Lab14] SDRAM re-init FAILED\r\n");
        }
        sdclk_mhz = 67u;
        err = walk_probe();
    }
    BSP_UART_Printf("[Lab14] SDRAM ready, SDCLK=%lu MHz, walk_err=%lu/256\r\n",
                    (unsigned long)sdclk_mhz, (unsigned long)err);
    if (err != 0u) {
        fail_loop("[Lab14] SDRAM data unstable\r\n");
    }

    /* Clear the visible buffer before enabling the display. */
    lcd_fill((uint16_t *)FB0_ADDR, COL_BLACK);

    panel_gpio_init();
    panel_init_registers();
    BSP_UART_SendString("[Lab14] panel registers loaded (DPI mode, RGB565)\r\n");

    if (ltdc_init() != 0) {
        fail_loop("[Lab14] LTDC init FAILED\r\n");
    }

    /* 24.44 MHz / (482 x 802) = 63.2 Hz */
    fps_x10 = (uint32_t)((24444444ULL * 10ULL) /
                         ((uint64_t)(PANEL_W + 2u) * (uint64_t)(PANEL_H + 2u)));
    BSP_UART_Printf("[Lab14] LTDC running, pixel clock 24.44 MHz, ~%lu.%lu Hz\r\n",
                    (unsigned long)(fps_x10 / 10u), (unsigned long)(fps_x10 % 10u));

    HAL_GPIO_WritePin(PANEL_BL_PORT, PANEL_BL_PIN, GPIO_PIN_SET);
    BSP_UART_SendString("[Lab14] backlight on\r\n");
    HAL_Delay(200u);

    demo_orientation((uint16_t *)FB0_ADDR);
    demo_colors((uint16_t *)FB0_ADDR);
    demo_bars((uint16_t *)FB0_ADDR);
    demo_double_buffer();

    BSP_UART_SendString("[Lab14] done, static frame + LED heartbeat\r\n");
    lcd_fill((uint16_t *)FB0_ADDR, COL_BG);
    lcd_rect((uint16_t *)FB0_ADDR, 200u, 180u, 400u, 120u, COL_ACCENT);
    HAL_LTDC_SetAddress(&hltdc, FB0_ADDR, LTDC_LAYER_1);

    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
