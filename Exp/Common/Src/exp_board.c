/**
 * @file exp_board.c
 * @brief Common board init for the teaching labs.
 */
#include "exp_board.h"  
#include "bsp_led.h"
#include "bsp_delay.h"

void EXP_Board_Init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* The LED expander is accessed over a bit-banged I2C bus that uses the
     * DWT microsecond delay, so the time base must be running first. */
    BSP_Delay_Init();
    BSP_LED_Init();
}

void EXP_FpgaBusIsolate(void)
{
    GPIO_InitTypeDef gpio = {0};

    /* The extension (bridge) board puts an FPGA on the same FMC data bus as
     * the on-board SDRAM.  Without isolation, the FPGA drives FMC_DB[15:0]
     * and SDRAM reads come back corrupted.  This is the sequence validated
     * by the DSO firmware (User/bsp/bsp.c: System_Init):
     *
     *   PC6  (nCONFIG)   LOW  -> FPGA held in configuration reset
     *   PE3              LOW  -> config control
     *   PH6 / PH7        LOW  -> config control
     *   PH8  (Cloud_EN)  HIGH -> SN74LVC257 isolates FMC_DB[15:0]
     *   PC10..PC12       input + pull-up -> mute the RISC-V JTAG lines
     *
     * Must be called before any FMC access when the SDRAM is used.
     * Labs that talk to the XO2 (03/06) configure PH7/PH8 themselves and
     * pulse PH8 low per transaction instead. */
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();

    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;

    gpio.Pin = GPIO_PIN_6;                       /* PC6 = nCONFIG */
    HAL_GPIO_Init(GPIOC, &gpio);
    gpio.Pin = GPIO_PIN_3;                       /* PE3 */
    HAL_GPIO_Init(GPIOE, &gpio);
    gpio.Pin = GPIO_PIN_6 | GPIO_PIN_7;          /* PH6/PH7 */
    HAL_GPIO_Init(GPIOH, &gpio);
    gpio.Pin = GPIO_PIN_8;                       /* PH8 = Cloud_EN */
    HAL_GPIO_Init(GPIOH, &gpio);

    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_6, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOE, GPIO_PIN_3, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOH, GPIO_PIN_6 | GPIO_PIN_7, GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOH, GPIO_PIN_8, GPIO_PIN_SET);

    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    gpio.Pin = GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12;
    HAL_GPIO_Init(GPIOC, &gpio);

    __DSB();
}
