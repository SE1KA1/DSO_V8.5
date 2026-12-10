/**
 * @file main.c
 * @brief Lab06: EXTI key interrupt from MCP23017 INTA (PB4).
 *
 * Hardware note: the 8 XO2 panel keys (F1..F8) are polled over FMC16 and do
 * not have a dedicated STM32 EXTI line.  This lab therefore uses the real
 * MCP23017 #1 INTA line (PB4), which is driven by GPB0..GPB7: the 5-way
 * joystick (A/B/C/D/CENTER) and the EC11 (A/B/R).
 *
 * On a falling edge of INTA the ISR reads INTCAPB (clears the interrupt),
 * the main loop reads GPIOB and mirrors the pressed inputs to BG_LED1..8,
 * XO2 LED1..8 and the 7-segment event counter.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"
#include "mcp23017.h"
#include "bsp_i2c_soft.h"
#include "xo2_modea.h"

static volatile uint32_t s_int_count;
static volatile uint8_t s_intcap;
static volatile uint8_t s_flag;

void EXTI4_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_4);
}

void EXTI3_IRQHandler(void)
{
    HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_3);
}

void HAL_GPIO_EXTI_Callback(uint16_t pin)
{
    uint8_t value;

    /* INTA is PB4 on the schematic; INTB/PG3 is kept as a fallback because
     * some board revisions route only one of the two MCP23017 INT pins. */
    if (pin != GPIO_PIN_4 && pin != GPIO_PIN_3) {
        return;
    }
    /* Reading INTCAPB clears the GPB interrupt. */
    if (MCP23017_ReadIntCapB(&value) == 0) {
        s_intcap = value;
        s_int_count++;
        s_flag = 1u;
    }
}

static int exti_pb4_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* PB4 = MCP23017 INTA (open-drain, external pull-up). Do not drive it.
     * Catch both edges so an already-low INTA at boot still produces an
     * interrupt on the first key release/press. */
    gpio.Pin = GPIO_PIN_4;
    gpio.Mode = GPIO_MODE_IT_RISING_FALLING;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOB, &gpio);

    HAL_NVIC_SetPriority(EXTI4_IRQn, 5u, 0u);
    HAL_NVIC_EnableIRQ(EXTI4_IRQn);

    /* INTB fallback: PG3 (T_MISO net). Not used by Lab06's LCD-less build. */
    __HAL_RCC_GPIOG_CLK_ENABLE();
    gpio.Pin = GPIO_PIN_3;
    gpio.Mode = GPIO_MODE_IT_RISING_FALLING;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOG, &gpio);
    HAL_NVIC_SetPriority(EXTI3_IRQn, 6u, 0u);
    HAL_NVIC_EnableIRQ(EXTI3_IRQn);
    return 0;
}

/* ---- MCP23017 register audit ---------------------------------------- */
static void print_bits(uint8_t value)
{
    int8_t bit;

    BSP_UART_SendString("  b7..b0=");
    for (bit = 7; bit >= 0; bit--) {
        BSP_UART_Printf("%u", (unsigned)((value >> bit) & 1u));
    }
    BSP_UART_SendString("\r\n");
}

static void dump_reg(const char *name, uint8_t reg)
{
    uint8_t value = 0u;

    if (MCP23017_ReadReg(reg, &value) == 0) {
        BSP_UART_Printf("[Lab06] %-8s 0x%02X=0x%02X", name, reg, value);
        print_bits(value);
    } else {
        BSP_UART_Printf("[Lab06] %-8s 0x%02X read FAILED\r\n", name, reg);
    }
}

/* The four registers that decide whether GPB can sense the keys at all. */
static int audit_gpb_registers(void)
{
    uint8_t iodirb = 0u;
    uint8_t gppub = 0u;
    uint8_t gpiob = 0u;
    uint8_t olatb = 0u;
    uint8_t outputs;

    if (MCP23017_ReadReg(MCP23017_REG_IODIRB, &iodirb) != 0 ||
        MCP23017_ReadReg(MCP23017_REG_GPPUB, &gppub) != 0 ||
        MCP23017_ReadReg(MCP23017_REG_GPIOB, &gpiob) != 0 ||
        MCP23017_ReadReg(MCP23017_REG_OLATB, &olatb) != 0) {
        BSP_UART_SendString("[Lab06] GPB register audit FAILED (I2C)\r\n");
        return -1;
    }

    outputs = (uint8_t)(~iodirb);    /* 0 = output */
    BSP_UART_SendString("[Lab06] --- GPB audit ---\r\n");
    BSP_UART_Printf("[Lab06] IODIRB=0x%02X  (1=input, 0=output) outputs=0x%02X\r\n",
                    (unsigned)iodirb, (unsigned)outputs);
    BSP_UART_Printf("[Lab06] GPPUB =0x%02X  (1=100k pull-up enabled)\r\n",
                    (unsigned)gppub);
    BSP_UART_Printf("[Lab06] GPIOB =0x%02X  (current pin level)\r\n",
                    (unsigned)gpiob);
    BSP_UART_Printf("[Lab06] OLATB =0x%02X  (output latch)\r\n",
                    (unsigned)olatb);

    if (outputs != 0u) {
        BSP_UART_Printf("[Lab06] WARNING: GPB bits 0x%02X are OUTPUTS; press "
                        "states will not be visible there\r\n", (unsigned)outputs);
    }
    if ((gppub & iodirb) != iodirb) {
        BSP_UART_Printf("[Lab06] WARNING: inputs without pull-up (GPPUB=0x%02X, "
                        "IODIRB=0x%02X) -> floating nodes\r\n",
                        (unsigned)gppub, (unsigned)iodirb);
    }
    return 0;
}

/* Drive probe: turn GPB into outputs and toggle it.  With a DMM on the
 * switch's A pin (or on the MCP pin itself) this separates "the MCP pin /
 * its trace is broken" from "the switch or the key side is broken".
 *
 * Do not press any key while it runs: a key that shorts to GND while the
 * pin drives high would sink current through the bus switch. */
#define LAB06_DRIVE_TEST 1

static void drive_test(void)
{
    uint32_t half;
    uint8_t value;

    BSP_UART_SendString("[Lab06] drive test: GPB -> outputs, 0/1 every 500 ms for 6 s\r\n");
    BSP_UART_SendString("[Lab06]   probe the switch A pins (or the MCP pins) with a DMM;\r\n");
    BSP_UART_SendString("[Lab06]   do NOT press keys during the test\r\n");

    (void)MCP23017_WriteReg(MCP23017_REG_IODIRB, 0x00u);

    for (half = 0u; half < 12u; half++) {
        value = ((half & 1u) != 0u) ? 0xFFu : 0x00u;
        (void)MCP23017_WriteReg(MCP23017_REG_OLATB, value);
        BSP_UART_Printf("[Lab06]   GPB=0x%02X (%s)\r\n", (unsigned)value,
                        (value != 0u) ? "high" : "low");
        HAL_Delay(500u);
    }

    /* Restore the input configuration used by the rest of the lab. */
    (void)MCP23017_WriteReg(MCP23017_REG_OLATB, 0xFFu);
    (void)MCP23017_WriteReg(MCP23017_REG_GPPUB, 0xFFu);
    (void)MCP23017_WriteReg(MCP23017_REG_IODIRB, 0xFFu);
    HAL_Delay(5u);
    {
        uint8_t dummy = 0u;

        (void)MCP23017_ReadIntCapB(&dummy);
    }
    BSP_UART_SendString("[Lab06] drive test done, GPB back to inputs with pull-ups\r\n");
}

/* Turns the internal pull-ups on and off and watches GPIOB.  This proves
 * that the MCP input path itself works without a DMM: an open node must
 * follow the pull-up, a node that is driven or shorted will not. */
static void pullup_probe(void)
{
    uint8_t on = 0u;
    uint8_t off = 0u;
    uint8_t restored = 0u;

    (void)MCP23017_WriteReg(MCP23017_REG_GPPUB, 0xFFu);
    HAL_Delay(2u);
    (void)MCP23017_ReadReg(MCP23017_REG_GPIOB, &on);

    (void)MCP23017_WriteReg(MCP23017_REG_GPPUB, 0x00u);
    HAL_Delay(2u);
    (void)MCP23017_ReadReg(MCP23017_REG_GPIOB, &off);

    (void)MCP23017_WriteReg(MCP23017_REG_GPPUB, 0xFFu);
    HAL_Delay(2u);
    (void)MCP23017_ReadReg(MCP23017_REG_GPIOB, &restored);

    BSP_UART_Printf("[Lab06] pull-up probe: on=0x%02X off=0x%02X restore=0x%02X\r\n",
                    (unsigned)on, (unsigned)off, (unsigned)restored);
    if (on == 0xFFu) {
        BSP_UART_SendString("[Lab06]   all bits follow the pull-up -> MCP pin path OK, "
                            "external switch/jumper is open\r\n");
    } else {
        BSP_UART_Printf("[Lab06]   bits 0x%02X stay low with pull-ups on -> driven low "
                        "externally (pressed key, short, or bus switch on)\r\n",
                        (unsigned)(uint8_t)(~on));
    }
    if (on == off) {
        BSP_UART_SendString("[Lab06]   level does not follow GPPUB -> something else "
                            "drives the node (external pull-up/driver)\r\n");
    }
}

static void dump_all_registers(void)
{
    BSP_UART_SendString("[Lab06] --- MCP23017 0x26 full dump ---\r\n");
    dump_reg("IODIRA", MCP23017_REG_IODIRA);
    dump_reg("IODIRB", MCP23017_REG_IODIRB);
    dump_reg("IPOLA", MCP23017_REG_IPOLA);
    dump_reg("IPOLB", MCP23017_REG_IPOLB);
    dump_reg("GPINTENA", MCP23017_REG_GPINTENA);
    dump_reg("GPINTENB", MCP23017_REG_GPINTENB);
    dump_reg("DEFVALA", MCP23017_REG_DEFVALA);
    dump_reg("DEFVALB", MCP23017_REG_DEFVALB);
    dump_reg("INTCONA", MCP23017_REG_INTCONA);
    dump_reg("INTCONB", MCP23017_REG_INTCONB);
    dump_reg("IOCON", MCP23017_REG_IOCON);
    dump_reg("GPPUA", MCP23017_REG_GPPUA);
    dump_reg("GPPUB", MCP23017_REG_GPPUB);
    dump_reg("INTFA", MCP23017_REG_INTFA);
    dump_reg("INTFB", MCP23017_REG_INTFB);
    dump_reg("INTCAPA", MCP23017_REG_INTCAPA);
    dump_reg("INTCAPB", MCP23017_REG_INTCAPB);
    dump_reg("GPIOA", MCP23017_REG_GPIOA);
    dump_reg("GPIOB", MCP23017_REG_GPIOB);
    dump_reg("OLATA", MCP23017_REG_OLATA);
    dump_reg("OLATB", MCP23017_REG_OLATB);
}

/* One line per change, decoded with the schematic names. */
static void print_gpb_decoded(uint8_t gpb)
{
    BSP_UART_Printf("[Lab06] mon gpb=0x%02X | A=%u B=%u C=%u D=%u CEN=%u "
                    "| EC_A=%u EC_B=%u EC_R=%u\r\n",
                    (unsigned)gpb,
                    (unsigned)((gpb >> 7) & 1u),
                    (unsigned)((gpb >> 6) & 1u),
                    (unsigned)((gpb >> 5) & 1u),
                    (unsigned)((gpb >> 4) & 1u),
                    (unsigned)((gpb >> 3) & 1u),
                    (unsigned)((gpb >> 2) & 1u),
                    (unsigned)((gpb >> 1) & 1u),
                    (unsigned)(gpb & 1u));
}

static uint8_t pressed_to_leds(uint8_t pressed)
{
    uint8_t leds = 0u;

    if ((pressed & 0x80u) != 0u) leds |= 0x01u; /* joystick A -> LED1 */
    if ((pressed & 0x40u) != 0u) leds |= 0x02u; /* joystick B -> LED2 */
    if ((pressed & 0x20u) != 0u) leds |= 0x04u; /* joystick C -> LED3 */
    if ((pressed & 0x10u) != 0u) leds |= 0x08u; /* joystick D -> LED4 */
    if ((pressed & 0x08u) != 0u) leds |= 0x10u; /* CENTER     -> LED5 */
    if ((pressed & 0x01u) != 0u) leds |= 0x20u; /* EC11 R     -> LED6 */
    if ((pressed & 0x04u) != 0u) leds |= 0x40u; /* EC11 A     -> LED7 */
    if ((pressed & 0x02u) != 0u) leds |= 0x80u; /* EC11 B     -> LED8 */

    return leds;
}

int main(void)
{
    uint8_t last_pressed = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab06] MCP23017 INTA EXTI on PB4\r\n");

    if (MCP23017_ConfigPortBInput(0xFFu, 0xFFu) != 0) {
        BSP_UART_SendString("[Lab06] MCP23017 GPB interrupt config FAILED\r\n");
    } else {
        (void)audit_gpb_registers();
        dump_all_registers();
        pullup_probe();
        {
            uint8_t dummy = 0u;

            (void)MCP23017_ReadIntCapB(&dummy);   /* clear any pending INTF */
        }
#if LAB06_DRIVE_TEST
        drive_test();
#endif
    }
    exti_pb4_init();

    if (XO2_Init() != 0) {
        BSP_UART_SendString("[Lab06] XO2 init FAILED (7-seg/LED disabled)\r\n");
    }

    {
        uint8_t gpb_idle = 0u;

        if (MCP23017_ReadPortB(&gpb_idle) == 0) {
            BSP_UART_SendString("[Lab06] idle state, press keys to see changes:\r\n");
            print_gpb_decoded(gpb_idle);
        }
    }

    for (;;) {
        uint32_t now = HAL_GetTick();

        if (s_flag != 0u) {
            uint8_t gpb = 0u;
            uint8_t pressed;
            uint8_t leds;

            s_flag = 0u;
            if (MCP23017_ReadPortB(&gpb) != 0) {
                BSP_UART_SendString("[Lab06] MCP23017 GPB read FAILED\r\n");
                continue;
            }
            /* Inputs are active low: switch to GND = pressed. */
            pressed = (uint8_t)(~gpb);
            leds = pressed_to_leds(pressed);

            BSP_LED_WriteMask(leds);
            (void)XO2_SetLedMask(leds);
            (void)XO2_SetDisplayHex(s_int_count);

            if (pressed != last_pressed) {
                last_pressed = pressed;
                BSP_UART_Printf("[Lab06] int=%lu gpb=0x%02X pressed=0x%02X leds=0x%02X\r\n",
                                (unsigned long)s_int_count,
                                (unsigned)gpb,
                                (unsigned)pressed,
                                (unsigned)leds);
            }
        } else {
            /* Diagnostic poll: proves whether GPB itself changes even if the
             * PB4/INTA interrupt path is not wired/triggering. */
            static uint32_t last_poll_ms;
            static uint8_t last_gpb = 0xFFu;
            static uint8_t last_gpb27 = 0xFFu;
            static uint8_t last_gpa27 = 0xFFu;
            if ((now - last_poll_ms) >= 100u) {
                uint8_t gpb = 0u;
                uint8_t gpb27 = 0xFFu;
                uint8_t gpa27 = 0xFFu;
                last_poll_ms = now;
                __disable_irq();
                (void)MCP23017_ReadPortB(&gpb);
                /* Diagnostic: MCP23017 #2 (0x27) is the FPGA PI expander.
                 * Reading it shows whether C/D/CENTER are wired there. */
                (void)BSP_I2C_Soft_ReadReg(0x27u, 0x13u, &gpb27);
                (void)BSP_I2C_Soft_ReadReg(0x27u, 0x12u, &gpa27);
                __enable_irq();
                if (gpb != last_gpb || gpb27 != last_gpb27 || gpa27 != last_gpa27) {
                    last_gpb = gpb;
                    last_gpb27 = gpb27;
                    last_gpa27 = gpa27;
                    print_gpb_decoded(gpb);
                    BSP_UART_Printf("[Lab06]       gpb27=0x%02X gpa27=0x%02X pressed26=0x%02X\r\n",
                                    (unsigned)gpb27, (unsigned)gpa27,
                                    (unsigned)(uint8_t)(~gpb));
                }
            }
        }
        HAL_Delay(10u);
    }
}
