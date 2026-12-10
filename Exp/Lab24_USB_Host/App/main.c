/**
 * @file main.c
 * @brief Lab24: USB Host (FS) + Mass Storage U-disk (STM32 side).
 *
 * PA11/PA12 = USB_OTG_FS DM/DP (embedded PHY).  The FS kernel clock is
 * PLL3Q = 25 MHz / 5 * 96 / 10 = 48 MHz, so the host enumerates at full
 * speed.  VBUS is expected from the board's USB Type-C OTG path.
 *
 * After enumeration the lab reads the U-disk at the sector level and parses
 * the FAT structures by hand (same exercise as Lab19, but over USB MSC):
 *   - INQUIRY vendor/product, READ CAPACITY -> blocks x block size;
 *   - sector 0 -> MBR partition table;
 *   - boot sector -> BPB (cluster size, FAT layout, FAT32 root cluster);
 *   - root directory -> 8.3 names / attributes / sizes.
 *
 * Read-only: the lab never writes to the user's disk.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include "usbh_core.h"
#include "usbh_msc.h"
#include "usbh_conf.h"

#include <string.h>

#if LAB24_USE_HS_ULPI
#define LAB24_OTG   USB_OTG_HS
#else
#define LAB24_OTG   USB_OTG_FS
#endif
#define LAB24_HPRT0 \
    (*(volatile uint32_t *)((uint32_t)LAB24_OTG + USB_OTG_HOST_PORT_BASE))
#define LAB24_HCFG  (*(volatile uint32_t *)((uint32_t)LAB24_OTG + 0x400u))
#define LAB24_HFIR  (*(volatile uint32_t *)((uint32_t)LAB24_OTG + 0x404u))

#define SECTOR_BYTES    512u
#define MAX_ENTRIES     32u
#define READ_RETRIES    3u

USBH_HandleTypeDef hUsbHostFS;

extern HCD_HandleTypeDef hhcd;

static uint8_t s_sec[SECTOR_BYTES];
static uint8_t s_sec2[SECTOR_BYTES];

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

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- ULPI clock probe (no scope needed) ------------------------------- */
/* Temporarily route PA5 (ULPI_CK) to TIM2_CH1 and count rising edges for
 * 10 ms in external-clock mode.  ~600000 edges => 60 MHz; 0 => PHY silent. */
static uint32_t ulpi_clk_probe(void)
{
    GPIO_InitTypeDef gpio;
    uint32_t edges;

    __HAL_RCC_TIM2_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();

    /* ULPI_STP low keeps the PHY awake; if it floats high the PHY may enter
     * low-power mode and stop the 60 MHz clock (which is what we saw). */
    (void)memset(&gpio, 0, sizeof(gpio));
    gpio.Pin = GPIO_PIN_0;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOC, &gpio);
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_0, GPIO_PIN_RESET);
    __DSB();
    HAL_Delay(100u);   /* give the PHY PLL time to lock after STP goes low */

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
    TIM2->CCMR1 = TIM_CCMR1_CC1S_0;              /* IC1 -> TI1 */
    TIM2->CCER = 0u;                             /* rising edge */
    TIM2->SMCR = TIM_SMCR_SMS_2 | TIM_SMCR_SMS_1 | TIM_SMCR_SMS_0 |
                 TIM_SMCR_TS_2 | TIM_SMCR_TS_0;  /* ext clock mode 1 */
    TIM2->CNT = 0u;
    TIM2->CR1 = TIM_CR1_CEN;
    HAL_Delay(10u);
    edges = TIM2->CNT;
    TIM2->CR1 = 0u;
    if (edges == 0u) {
        /* second attempt, in case the first window missed the PLL start */
        HAL_Delay(100u);
        TIM2->CNT = 0u;
        TIM2->CR1 = TIM_CR1_CEN;
        HAL_Delay(10u);
        edges = TIM2->CNT;
        TIM2->CR1 = 0u;
    }

    /* Restore PA5 to ULPI_CK and PC0 to ULPI_STP (AF10). */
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

/* ---- FS: 48 MHz USB kernel clock from PLL3Q --------------------------- */
#if !LAB24_USE_HS_ULPI
static int usb_clock_48m(void)
{
    RCC_PeriphCLKInitTypeDef pc;
    uint32_t t0;

    /* PLL3: 25/5 = 5 MHz input, x96 = 480 MHz VCO, /10 = 48 MHz */
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLL3RGE, RCC_PLL3VCIRANGE_2);
    MODIFY_REG(RCC->PLLCFGR, RCC_PLLCFGR_PLL3VCOSEL, RCC_PLL3VCOWIDE);
    __HAL_RCC_PLL3_CONFIG(5u, 96u, 2u, 10u, 2u);
    RCC->PLL3FRACR = 0u;
    __HAL_RCC_PLL3_ENABLE();

    t0 = HAL_GetTick();
    while (__HAL_RCC_GET_FLAG(RCC_FLAG_PLL3RDY) == 0u) {
        if ((HAL_GetTick() - t0) > 100u) {
            return -1;
        }
    }

    (void)memset(&pc, 0, sizeof(pc));
    pc.PeriphClockSelection = RCC_PERIPHCLK_USB;
    pc.UsbClockSelection = RCC_USBCLKSOURCE_PLL3;
    return (HAL_RCCEx_PeriphCLKConfig(&pc) == HAL_OK) ? 0 : -2;
}
#endif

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

/* ---- FAT -------------------------------------------------------------- */
static int fat_parse(fat_info_t *fat)
{
    uint32_t lba = 0u;
    uint32_t spc;
    uint16_t bytes_per_sec;
    uint16_t reserved;

    if (usb_read(0u, s_sec) != 0) {
        return -1;
    }

    if (s_sec[510] == 0x55u && s_sec[511] == 0xAAu &&
        rd32(&s_sec[0x1C6]) != 0u) {
        lba = rd32(&s_sec[0x1C6]);
        BSP_UART_Printf("[Lab24] MBR: partition 1 type=0x%02X start LBA=%lu\r\n",
                        (unsigned)s_sec[0x1C2], (unsigned long)lba);
        if (usb_read(lba, s_sec) != 0) {
            return -1;
        }
    } else {
        BSP_UART_SendString("[Lab24] no MBR: disk starts with a boot sector\r\n");
    }

    if (s_sec[510] != 0x55u || s_sec[511] != 0xAAu) {
        BSP_UART_SendString("[Lab24] boot sector signature missing\r\n");
        return -1;
    }

    if (memcmp(&s_sec[3], "NTFS    ", 8u) == 0) {
        BSP_UART_SendString("[Lab24] volume is NTFS, not FAT32 "
                            "(this lab parses FAT32 only)\r\n");
        return -1;
    }
    if (memcmp(&s_sec[3], "EXFAT   ", 8u) == 0) {
        BSP_UART_SendString("[Lab24] volume is exFAT, not FAT32 "
                            "(this lab parses FAT32 only)\r\n");
        return -1;
    }

    bytes_per_sec = rd16(&s_sec[0x0B]);
    spc = (uint32_t)s_sec[0x0D];
    reserved = rd16(&s_sec[0x0E]);
    fat->fat_count = s_sec[0x10];
    fat->fat_sectors = rd16(&s_sec[0x16]);
    if (fat->fat_sectors == 0u) {
        fat->fat_sectors = rd32(&s_sec[0x24]);
    }
    if (bytes_per_sec < 512u || spc == 0u || reserved == 0u ||
        fat->fat_count == 0u || fat->fat_sectors == 0u) {
        BSP_UART_Printf("[Lab24] not a FAT32 BPB (bps=%u spc=%lu "
                        "reserved=%u fats=%u fatsec=%lu)\r\n",
                        (unsigned)bytes_per_sec, (unsigned long)spc,
                        (unsigned)reserved, (unsigned)fat->fat_count,
                        (unsigned long)fat->fat_sectors);
        return -1;
    }
    fat->root_cluster = rd32(&s_sec[0x2C]);
    fat->fat32 = (uint8_t)((fat->root_cluster != 0u) ? 1u : 0u);
    fat->part_lba = lba;
    fat->fat_lba = lba + reserved;
    fat->data_lba = fat->fat_lba +
                    (uint32_t)fat->fat_count * fat->fat_sectors;
    fat->cluster_bytes = spc * bytes_per_sec;

    BSP_UART_Printf("[Lab24] BPB: %u B/sector, %lu sec/cluster (%lu B), "
                    "reserved=%u, FATs=%u x %lu sec, root=%lu\r\n",
                    (unsigned)bytes_per_sec, (unsigned long)spc,
                    (unsigned long)fat->cluster_bytes, (unsigned)reserved,
                    (unsigned)fat->fat_count, (unsigned long)fat->fat_sectors,
                    (unsigned long)fat->root_cluster);
    BSP_UART_Printf("[Lab24] fs  : %.8s, data starts at LBA %lu\r\n",
                    (const char *)&s_sec[0x52], (unsigned long)fat->data_lba);
    return 0;
}

static uint32_t fat_next(const fat_info_t *fat, uint32_t cluster)
{
    uint32_t entry_off = cluster * 4u;
    uint32_t sector = fat->fat_lba + entry_off / SECTOR_BYTES;
    uint32_t offset = entry_off % SECTOR_BYTES;

    if (usb_read(sector, s_sec2) != 0) {
        return 0x0FFFFFFFu;
    }
    return rd32(&s_sec2[offset]) & 0x0FFFFFFFu;
}

static void print_short_name(const uint8_t *e)
{
    uint8_t i;

    for (i = 0u; i < 8u; i++) {
        if (e[i] != ' ') {
            BSP_UART_Printf("%c", e[i]);
        }
    }
    if (e[8] != ' ') {
        BSP_UART_SendString(".");
        for (i = 8u; i < 11u; i++) {
            if (e[i] != ' ') {
                BSP_UART_Printf("%c", e[i]);
            }
        }
    }
}

static void list_root(const fat_info_t *fat)
{
    uint32_t cluster = fat->root_cluster;
    uint32_t per_cluster;
    uint32_t count = 0u;
    uint32_t guard = 0u;

    if (fat->fat32 == 0u) {
        BSP_UART_SendString("[Lab24] root listing: FAT12/16 not handled here\r\n");
        return;
    }

    per_cluster = fat->cluster_bytes / SECTOR_BYTES;
    BSP_UART_SendString("[Lab24] root directory:\r\n");

    while (cluster >= 2u && cluster < 0x0FFFFFF8u && guard++ < 64u) {
        uint32_t s;

        for (s = 0u; s < per_cluster; s++) {
            uint32_t lba = fat->data_lba + (cluster - 2u) * per_cluster + s;
            uint32_t off;

            if (usb_read(lba, s_sec) != 0) {
                return;
            }
            for (off = 0u; off < SECTOR_BYTES; off += 32u) {
                const uint8_t *e = &s_sec[off];
                uint8_t attr = e[11];

                if (e[0] == 0x00u) {
                    BSP_UART_SendString("[Lab24] (end of directory)\r\n");
                    return;
                }
                if (e[0] == 0xE5u || attr == 0x0Fu) {
                    continue;               /* deleted / long name */
                }
                if (count >= MAX_ENTRIES) {
                    BSP_UART_SendString("[Lab24] ... (list truncated)\r\n");
                    return;
                }
                BSP_UART_SendString("[Lab24]  ");
                if ((attr & 0x08u) != 0u) {
                    BSP_UART_SendString("VOL  ");
                } else if ((attr & 0x10u) != 0u) {
                    BSP_UART_SendString("DIR  ");
                } else {
                    BSP_UART_SendString("FILE ");
                }
                print_short_name(e);
                BSP_UART_Printf("  size=%lu cluster=%lu\r\n",
                                (unsigned long)rd32(&e[28]),
                                (unsigned long)((uint32_t)rd16(&e[26]) |
                                                ((uint32_t)rd16(&e[20]) << 16)));
                count++;
            }
        }
        cluster = fat_next(fat, cluster);
    }
}

static void disk_demo(void)
{
    MSC_LUNTypeDef lun;
    fat_info_t fat;

    (void)memset(&lun, 0, sizeof(lun));
    if (USBH_MSC_GetLUNInfo(&hUsbHostFS, 0u, &lun) == USBH_OK) {
        BSP_UART_Printf("[Lab24] MSC: vendor=%.8s product=%.16s rev=%.4s\r\n",
                        (const char *)lun.inquiry.vendor_id,
                        (const char *)lun.inquiry.product_id,
                        (const char *)lun.inquiry.revision_id);
        BSP_UART_Printf("[Lab24] capacity: %lu blocks x %u B = %lu MB\r\n",
                        (unsigned long)lun.capacity.block_nbr,
                        (unsigned)lun.capacity.block_size,
                        (unsigned long)(((uint64_t)lun.capacity.block_nbr *
                                         lun.capacity.block_size) >> 20));
    } else {
        BSP_UART_SendString("[Lab24] GetLUNInfo FAILED\r\n");
    }

    (void)memset(&fat, 0, sizeof(fat));
    if (fat_parse(&fat) == 0) {
        list_root(&fat);
    } else {
        BSP_UART_SendString("[Lab24] FAT parse FAILED\r\n");
    }
}

/* ---- USB host user callback ------------------------------------------ */
static void USBH_UserProcess(USBH_HandleTypeDef *phost, uint8_t id)
{
    (void)phost;
    switch (id) {
    case HOST_USER_CONNECTION:
        BSP_UART_SendString("[Lab24] USB device connected\r\n");
        break;
    case HOST_USER_DISCONNECTION:
        BSP_UART_SendString("[Lab24] USB device disconnected\r\n");
        break;
    case HOST_USER_CLASS_SELECTED:
        BSP_UART_SendString("[Lab24] MSC class selected -> InterfaceInit\r\n");
        break;
    case HOST_USER_CLASS_ACTIVE:
        BSP_UART_SendString("[Lab24] MSC class active\r\n");
        break;
    case HOST_USER_UNRECOVERED_ERROR:
        BSP_UART_SendString("[Lab24] USB unrecovered error\r\n");
        break;
    default:
        break;
    }
}

int main(void)
{
    uint8_t last_ready = 0u;
    uint32_t last_tick = 0u;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

#if LAB24_USE_HS_ULPI
    BSP_UART_SendString("\r\n[Lab24] USB Host HS + Mass Storage (U-disk)\r\n");
    BSP_UART_SendString("[Lab24] USB HS ULPI (USB3300), 480 Mbps, "
                        "60 MHz PHY clock from the base board\r\n");
    __HAL_RCC_USB1_OTG_HS_CLK_ENABLE();
    __HAL_RCC_USB1_OTG_HS_ULPI_CLK_ENABLE();
    BSP_UART_Printf("[Lab24] GSNPSID=0x%08lX (OTG core id; 0/0xFFFFFFFF = "
                    "core not clocked)\r\n",
                    (unsigned long)LAB24_OTG->GSNPSID);
    {
        uint32_t edges = ulpi_clk_probe();
        BSP_UART_Printf("[Lab24] ULPI CLK probe: %lu edges/10ms = %lu kHz "
                        "%s\r\n", (unsigned long)edges,
                        (unsigned long)(edges / 10u),
                        (edges > 100000u) ? "(PHY running)"
                                          : "(NO ULPI CLOCK!)");
    }
#else
    BSP_UART_SendString("\r\n[Lab24] USB Host FS + Mass Storage (U-disk)\r\n");
    BSP_UART_SendString("[Lab24] USB FS embedded PHY (PA11/PA12), 12 Mbps; "
                        "VBUS shared with USB_UART\r\n");
    if (usb_clock_48m() != 0) {
        BSP_UART_SendString("[Lab24] USB 48 MHz clock FAILED\r\n");
        for (;;) {
            BSP_LED_Toggle(1);
            HAL_Delay(200u);
        }
    }
    __HAL_RCC_USB2_OTG_FS_CLK_ENABLE();
    BSP_UART_Printf("[Lab24] GSNPSID=0x%08lX (OTG core id)\r\n",
                    (unsigned long)LAB24_OTG->GSNPSID);
    BSP_UART_SendString("[Lab24] NOTE: VBUS comes from the PC through "
                        "USB_UART (shared rail)\r\n");

    /* Lab25 finding: the HAL FS init performs USB_CoreReset() before it
     * powers the PHY up (GCCFG.PWRDWN), so CSRST can stay set and the core
     * never enters host mode.  Select host mode and power the PHY before
     * USBH_Init so the HAL reset runs with the transceiver awake. */
    USB_OTG_FS->GUSBCFG |= USB_OTG_GUSBCFG_FHMOD;
    USB_OTG_FS->GCCFG |= USB_OTG_GCCFG_PWRDWN;
    BSP_UART_Printf("[Lab24] pre-init: GUSBCFG=0x%08lX GCCFG=0x%08lX "
                    "GRSTCTL=0x%08lX\r\n",
                    (unsigned long)USB_OTG_FS->GUSBCFG,
                    (unsigned long)USB_OTG_FS->GCCFG,
                    (unsigned long)USB_OTG_FS->GRSTCTL);
    HAL_Delay(5u);
#endif

    if (USBH_Init(&hUsbHostFS, USBH_UserProcess, 0u) != USBH_OK) {
        BSP_UART_SendString("[Lab24] USBH_Init FAILED\r\n");
        for (;;) {
        }
    }
    if (USBH_RegisterClass(&hUsbHostFS, USBH_MSC_CLASS) != USBH_OK) {
        BSP_UART_SendString("[Lab24] MSC class register FAILED\r\n");
        for (;;) {
        }
    }
    HAL_Delay(50u);   /* let the PHY 24 MHz PLL settle after core reset */
    if (USBH_Start(&hUsbHostFS) != USBH_OK) {
        BSP_UART_SendString("[Lab24] USBH_Start FAILED\r\n");
        for (;;) {
        }
    }
    BSP_UART_Printf("[Lab24] GUSBCFG=0x%08lX ULPIEVBUSD=%u "
                    "ULPIEVBUSI=%u (USI must stay 0 on this board)\r\n",
                    (unsigned long)LAB24_OTG->GUSBCFG,
                    (unsigned)((LAB24_OTG->GUSBCFG &
                                USB_OTG_GUSBCFG_ULPIEVBUSD) ? 1u : 0u),
                    (unsigned)((LAB24_OTG->GUSBCFG &
                                USB_OTG_GUSBCFG_ULPIEVBUSI) ? 1u : 0u));
    BSP_UART_Printf("[Lab24] HPRT0=0x%08lX PPWR=%u PCST=%u\r\n",
                    (unsigned long)LAB24_HPRT0,
                    (unsigned)((LAB24_HPRT0 & USB_OTG_HPRT_PPWR) ? 1u : 0u),
                    (unsigned)((LAB24_HPRT0 & USB_OTG_HPRT_PCSTS) ? 1u : 0u));
    BSP_UART_Printf("[Lab24] GINTSTS=0x%08lX CMOD=%u (1=host,0=device) "
                    "GRSTCTL=0x%08lX AHBIDL=%u\r\n",
                    (unsigned long)LAB24_OTG->GINTSTS,
                    (unsigned)(LAB24_OTG->GINTSTS & USB_OTG_GINTSTS_CMOD
                                   ? 1u : 0u),
                    (unsigned long)LAB24_OTG->GRSTCTL,
                    (unsigned)(LAB24_OTG->GRSTCTL & USB_OTG_GRSTCTL_AHBIDL
                                   ? 1u : 0u));

#if LAB24_USE_HS_ULPI
    /* If the ULPI PLL was slow to start, the HAL core reset can time out
     * (CSRST stays 1).  Pulse it once more now that the PHY may be up and
     * re-run the host init. */
    if ((LAB24_OTG->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) {
        uint32_t t0;

        BSP_UART_SendString("[Lab24] CSRST stuck -> manual reset pulse\r\n");
        LAB24_OTG->GUSBCFG |= USB_OTG_GUSBCFG_FHMOD;
        LAB24_OTG->GRSTCTL |= USB_OTG_GRSTCTL_CSRST;
        t0 = HAL_GetTick();
        while (((LAB24_OTG->GRSTCTL & USB_OTG_GRSTCTL_CSRST) != 0u) &&
               ((HAL_GetTick() - t0) < 100u)) {
        }
        BSP_UART_Printf("[Lab24] after manual reset: GRSTCTL=0x%08lX\r\n",
                        (unsigned long)LAB24_OTG->GRSTCTL);
        if ((LAB24_OTG->GRSTCTL & USB_OTG_GRSTCTL_CSRST) == 0u) {
            (void)HAL_HCD_DeInit(&hhcd);
            HAL_Delay(5u);
            if (HAL_HCD_Init(&hhcd) == HAL_OK) {
                (void)HAL_HCD_Start(&hhcd);
                HAL_Delay(10u);
            }
            BSP_UART_Printf("[Lab24] after reinit: GUSBCFG=0x%08lX "
                            "GRSTCTL=0x%08lX HPRT0=0x%08lX\r\n",
                            (unsigned long)LAB24_OTG->GUSBCFG,
                            (unsigned long)LAB24_OTG->GRSTCTL,
                            (unsigned long)LAB24_HPRT0);
        }
    }
#endif
    BSP_UART_SendString("[Lab24] waiting for U-disk (plug into the USB-A port)\r\n");

    for (;;) {
        (void)USBH_Process(&hUsbHostFS);

        if (USBH_MSC_UnitIsReady(&hUsbHostFS, 0u) != 0u) {
            /* "Ready" can assert before INQUIRY/READ CAPACITY finish; wait
             * for a non-zero capacity before touching the disk, otherwise
             * the first demo reports bogus vendor/capacity and FAT failure. */
            MSC_LUNTypeDef lun;

            (void)memset(&lun, 0, sizeof(lun));
            if (last_ready == 0u &&
                USBH_MSC_GetLUNInfo(&hUsbHostFS, 0u, &lun) == USBH_OK &&
                lun.capacity.block_nbr != 0u) {
                last_ready = 1u;
                BSP_UART_SendString("[Lab24] U-disk ready\r\n");
                disk_demo();
            }
        } else {
            last_ready = 0u;
        }

        if ((HAL_GetTick() - last_tick) >= 5000u) {
            last_tick = HAL_GetTick();
#if LAB24_VERBOSE
            BSP_UART_Printf("[Lab24] host=%s gstate=%u enum=%u ctl=%u "
                            "ctl_err=%u speed=%u HPRT0=%08lX "
                            "ping=%u poutg=%u inurb=%u outurb=%u "
                            "hc0st=%u hc0urb=%u hc0err=%lu HCFG=%08lX "
                            "HFIR=%lu ready=%u\r\n",
                            (hUsbHostFS.gState == HOST_CLASS) ? "CLASS" : "enum",
                            (unsigned)hUsbHostFS.gState,
                            (unsigned)hUsbHostFS.EnumState,
                            (unsigned)hUsbHostFS.Control.state,
                            (unsigned)hUsbHostFS.Control.errorcount,
                            (unsigned)hUsbHostFS.device.speed,
                            (unsigned long)LAB24_HPRT0,
                            (unsigned)hUsbHostFS.Control.pipe_in,
                            (unsigned)hUsbHostFS.Control.pipe_out,
                            (unsigned)USBH_LL_GetURBState(
                                &hUsbHostFS, hUsbHostFS.Control.pipe_in),
                            (unsigned)USBH_LL_GetURBState(
                                &hUsbHostFS, hUsbHostFS.Control.pipe_out),
                            (unsigned)hhcd.hc[0].state,
                            (unsigned)hhcd.hc[0].urb_state,
                            (unsigned long)hhcd.hc[0].ErrCnt,
                            (unsigned long)LAB24_HCFG,
                            (unsigned long)LAB24_HFIR,
                            (unsigned)USBH_MSC_UnitIsReady(&hUsbHostFS, 0u));
#else
            BSP_UART_Printf("[Lab24] host=%s ready=%u\r\n",
                            (hUsbHostFS.gState == HOST_CLASS) ? "CLASS" : "enum",
                            (unsigned)USBH_MSC_UnitIsReady(&hUsbHostFS, 0u));
#endif
        }

        HAL_Delay(5u);
    }
}
