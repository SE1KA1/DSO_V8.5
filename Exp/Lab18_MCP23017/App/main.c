/**
 * @file main.c
 * @brief Lab18: MCP23017 I/O expander - 5-way joystick + EC11 + BG LEDs.
 *
 * U6 (7-bit address 0x26) is the only GPIO expander used here:
 *   GPA0..GPA7 -> BG_LED1..BG_LED8 (active low, output)
 *   GPB7..GPB3  -> joystick A / B / C / D / CENTER (input, pull-up)
 *   GPB2..GPB0  -> EC11 A / B / R                    (input, pull-up)
 *
 * Everything is polled: no MCP23017 interrupt is used (INTB sits on PG3,
 * which is shared with T_MISO, and INT polling is not needed for a teaching
 * demo).  Reading GPIOB every millisecond also feeds the quadrature decoder.
 *
 * Hardware prerequisite: U5_JP must be fitted 2-3 so that
 * BG_EC2_KEY_SEL = GND.  Otherwise GPB5/GPB4/GPB3 are switched to the EC2
 * encoder and the joystick C/D/CENTER inputs read garbage.  (Same jumper
 * that made Lab06's C/D/CENTER work.)
 *
 * LED mapping (BSP mask bit0 = BG_LED1):
 *   LED1..LED5 = joystick A/B/C/D/CENTER while pressed
 *   LED6..LED8 = low 3 bits of the EC11 detent counter (binary)
 *   EC11 push (R) clears the counter.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "mcp23017.h"

/* GPB bit positions (see schematic). */
#define GPB_JOY_A       0x80u
#define GPB_JOY_B       0x40u
#define GPB_JOY_C       0x20u
#define GPB_JOY_D       0x10u
#define GPB_JOY_CENTER  0x08u
#define GPB_JOY_MASK    0xF8u

#define GPB_EC_A        0x04u
#define GPB_EC_B        0x02u
#define GPB_EC_R        0x01u

/* LED mask bits. */
#define LED_JOY_A       0x01u
#define LED_JOY_B       0x02u
#define LED_JOY_C       0x04u
#define LED_JOY_D       0x08u
#define LED_JOY_CENTER  0x10u
#define LED_EC_SHIFT    5u   /* count bit0 -> LED6 */

/* LED1..LED5 <- joystick bits GPB7..GPB3. */
static uint8_t joy_to_leds(uint8_t joy)
{
    uint8_t leds = 0u;

    if ((joy & GPB_JOY_A) != 0u)      leds |= LED_JOY_A;
    if ((joy & GPB_JOY_B) != 0u)      leds |= LED_JOY_B;
    if ((joy & GPB_JOY_C) != 0u)      leds |= LED_JOY_C;
    if ((joy & GPB_JOY_D) != 0u)      leds |= LED_JOY_D;
    if ((joy & GPB_JOY_CENTER) != 0u) leds |= LED_JOY_CENTER;
    return leds;
}

/* Quadrature table: index = (prev_state << 2) | curr_state,
 * state = (A << 1) | B.  +1/-1 per valid edge, 0 for no move or bounce. */
static const int8_t s_qdec[16] = {
     0, -1,  1,  0,
     1,  0,  0, -1,
    -1,  0,  0,  1,
     0,  1, -1,  0
};

static void register_audit(void)
{
    static const struct {
        const char *name;
        uint8_t reg;
    } regs[] = {
        { "IODIRA", MCP23017_REG_IODIRA },
        { "IODIRB", MCP23017_REG_IODIRB },
        { "GPPUA",  MCP23017_REG_GPPUA  },
        { "GPPUB",  MCP23017_REG_GPPUB  },
        { "IOCON",  MCP23017_REG_IOCON  },
        { "OLATA",  MCP23017_REG_OLATA  },
        { "OLATB",  MCP23017_REG_OLATB  },
    };
    uint32_t i;

    BSP_UART_SendString("[Lab18] --- MCP23017 0x26 register audit ---\r\n");
    for (i = 0u; i < (sizeof(regs) / sizeof(regs[0])); i++) {
        uint8_t value = 0u;

        if (MCP23017_ReadReg(regs[i].reg, &value) == 0) {
            BSP_UART_Printf("[Lab18] %-8s 0x%02X = 0x%02X\r\n",
                            regs[i].name, (unsigned)regs[i].reg,
                            (unsigned)value);
        } else {
            BSP_UART_Printf("[Lab18] %-8s read FAILED\r\n", regs[i].name);
        }
    }
    BSP_UART_Printf("[Lab18] expect IODIRA=0x00 IODIRB=0xFF GPPUB=0xFF "
                    "OLATA=0x%02X\r\n", (unsigned)(uint8_t)~BSP_LED_GetMask());
}

static void led_selftest(void)
{
    uint8_t i;

    BSP_UART_SendString("[Lab18] BG LED self-test (GPA output path)\r\n");

    BSP_LED_WriteMask(0x00u);
    for (i = 1u; i <= BSP_LED_COUNT; i++) {
        BSP_LED_On(i);
        HAL_Delay(80u);
    }
    BSP_LED_WriteMask(0xFFu);
    HAL_Delay(200u);
    BSP_LED_WriteMask(0x00u);
    HAL_Delay(100u);
    BSP_LED_WriteMask(0xFFu);
    HAL_Delay(200u);
    BSP_LED_WriteMask(0x00u);
}

/* 5 ms majority filter for the joystick bits (EC11 is decoded raw so that
 * fast rotation is not lost). */
#define JOY_STABLE_COUNT 3u

static uint8_t joy_filter(uint8_t raw)
{
    /* "All released" is 0xFF; starting there avoids a 3 ms false "all keys
     * pressed" glitch before the first stable sample. */
    static uint8_t cand = GPB_JOY_MASK;
    static uint8_t cnt;
    static uint8_t stable = GPB_JOY_MASK;
    uint8_t joy = (uint8_t)(raw & GPB_JOY_MASK);

    if (joy == cand) {
        if (cnt < JOY_STABLE_COUNT) {
            cnt++;
        }
    } else {
        cand = joy;
        cnt = 0u;
    }
    if (cnt >= JOY_STABLE_COUNT) {
        stable = cand;
    }
    return stable;
}

static void print_joy(uint8_t pressed)
{
    BSP_UART_Printf("[Lab18] joy pressed=0x%02X | A=%u B=%u C=%u D=%u CEN=%u\r\n",
                    (unsigned)pressed,
                    (unsigned)((pressed & GPB_JOY_A) ? 1u : 0u),
                    (unsigned)((pressed & GPB_JOY_B) ? 1u : 0u),
                    (unsigned)((pressed & GPB_JOY_C) ? 1u : 0u),
                    (unsigned)((pressed & GPB_JOY_D) ? 1u : 0u),
                    (unsigned)((pressed & GPB_JOY_CENTER) ? 1u : 0u));
}

int main(void)
{
    uint8_t first_gpb = 0xFFu;
    uint8_t last_joy_pressed = 0u;   /* 0 because inputs are active low */
    uint8_t last_mask = 0xFFu;
    uint8_t q_prev;
    uint8_t q_curr;
    int32_t ec_count = 0;
    uint8_t r_prev = 1u;
    uint32_t last_status = 0u;
    uint32_t detents = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab18] MCP23017 0x26: joystick + EC11 + BG LED "
                        "(polling)\r\n");

    if (BSP_LED_IsReady() == 0) {
        BSP_UART_SendString("[Lab18] MCP23017 0x26 NOT responding on PB8/PB7\r\n");
        for (;;) {
            HAL_Delay(500u);
        }
    }

    /* GPB0..GPB7 inputs with 100 kOhm pull-ups, no interrupt-on-change. */
    if (MCP23017_ConfigPortBInput(0xFFu, 0x00u) != 0) {
        BSP_UART_SendString("[Lab18] GPB input configuration FAILED\r\n");
    }
    register_audit();
    led_selftest();

    BSP_UART_SendString("[Lab18] NOTE: U5_JP must be 2-3 (BG_EC2_KEY_SEL=GND)\r\n");
    BSP_UART_SendString("[Lab18]       otherwise joystick C/D/CENTER read the "
                        "EC2 encoder\r\n");
    BSP_UART_SendString("[Lab18] LED1..LED5 = A/B/C/D/CENTER, "
                        "LED6..LED8 = EC11 count[2:0], R = clear\r\n");

    if (MCP23017_ReadPortB(&first_gpb) == 0) {
        q_prev = (uint8_t)(((first_gpb & GPB_EC_A) ? 2u : 0u) |
                           ((first_gpb & GPB_EC_B) ? 1u : 0u));
        r_prev = (first_gpb & GPB_EC_R) ? 1u : 0u;
    } else {
        q_prev = 3u;
    }

    for (;;) {
        uint8_t gpb = 0u;
        uint8_t joy;
        uint8_t pressed;
        uint8_t mask;
        int8_t step;
        uint32_t now;

        if (MCP23017_ReadPortB(&gpb) != 0) {
            HAL_Delay(10u);
            continue;
        }

        /* ---- EC11 quadrature: every raw sample counts ---- */
        q_curr = (uint8_t)(((gpb & GPB_EC_A) ? 2u : 0u) |
                           ((gpb & GPB_EC_B) ? 1u : 0u));
        step = s_qdec[(uint8_t)((q_prev << 2) | q_curr)];
        q_prev = q_curr;

        if (step != 0) {
            ec_count += step;
            detents++;
            BSP_UART_Printf("[Lab18] EC11 delta=%+d count=%ld (0x%08lX)\r\n",
                            (int)step, (long)ec_count,
                            (unsigned long)(uint32_t)ec_count);
        }

        /* ---- EC11 push button: falling edge clears the counter ---- */
        {
            uint8_t r_now = (gpb & GPB_EC_R) ? 1u : 0u;

            if (r_prev != 0u && r_now == 0u) {
                ec_count = 0;
                BSP_UART_SendString("[Lab18] EC11 R pressed -> count cleared\r\n");
            }
            r_prev = r_now;
        }

        /* ---- Joystick: filtered, then mirrored to LED1..LED5 ---- */
        joy = joy_filter(gpb);
        pressed = (uint8_t)(~joy) & GPB_JOY_MASK;
        if (pressed != last_joy_pressed) {
            last_joy_pressed = pressed;
            print_joy(pressed);
        }

        /* ---- Compose the LED mask: joystick + EC counter low 3 bits ---- */
        mask = joy_to_leds(pressed);
        mask |= (uint8_t)(((uint8_t)ec_count & 0x07u) << LED_EC_SHIFT);
        if (mask != last_mask) {
            last_mask = mask;
            BSP_LED_WriteMask(mask);
        }

        /* ---- Slow status line ---- */
        now = HAL_GetTick();
        if ((now - last_status) >= 5000u) {
            last_status = now;
            BSP_UART_Printf("[Lab18] status gpb=0x%02X joy=0x%02X ec=%ld "
                            "detents=%lu leds=0x%02X\r\n",
                            (unsigned)gpb, (unsigned)pressed,
                            (long)ec_count, (unsigned long)detents,
                            (unsigned)mask);
        }

        HAL_Delay(1u);
    }
}
