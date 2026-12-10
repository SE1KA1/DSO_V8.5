/**
 * @file main.c
 * @brief Lab19: SD card over SDMMC1 (4-bit) + a minimal FAT32 reader.
 *
 * PC8..PC11 = D0..D3, PC12 = CK, PD2 = CMD, AF12.  The HAL brings the card
 * up (identification at 400 kHz, data at 25 MHz for a normal-speed card).
 *
 * The lab then walks the on-card structures by hand, which is the point of
 * the exercise:
 *   1. CID/CSD -> manufacturer, product name, serial, capacity;
 *   2. sector 0 -> MBR partition table (or a "super floppy" boot sector);
 *   3. boot sector -> BPB (cluster size, FAT layout, root cluster);
 *   4. root directory -> 8.3 names, attributes and sizes, following the
 *      FAT chain across clusters.
 *
 * No filesystem library is linked: every structure is parsed from the raw
 * sectors, so students can see what a filesystem really is.
 */
#include "stm32h7xx_hal.h"
#include "exp_clock.h"
#include "exp_board.h"
#include "bsp_led.h"
#include "bsp_uart.h"

#include <string.h>

#define SD_TIMEOUT_MS   1000u
#define SECTOR_BYTES    512u
#define MAX_ENTRIES     32u

SD_HandleTypeDef hsd;

static uint8_t s_sec[SECTOR_BYTES];        /* one scratch sector */
static uint8_t s_sec2[SECTOR_BYTES];

typedef struct {
    uint32_t part_lba;      /* partition start LBA (0 for a super floppy) */
    uint32_t fat_lba;       /* first FAT sector */
    uint32_t data_lba;      /* first data sector */
    uint32_t root_cluster;  /* FAT32 root directory cluster */
    uint32_t cluster_bytes;
    uint32_t fat_sectors;
    uint8_t  fat_count;
    uint8_t  fat32;         /* 1 = FAT32, 0 = FAT12/16 */
} fat_info_t;

static void fail_loop(const char *msg)
{
    BSP_UART_SendString(msg);
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(200u);
    }
}

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- SDMMC ----------------------------------------------------------- */
static void sdmmc_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOD_CLK_ENABLE();

    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_PULLUP;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF12_SDIO1;

    gpio.Pin = GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 | GPIO_PIN_12;
    HAL_GPIO_Init(GPIOC, &gpio);

    gpio.Pin = GPIO_PIN_2;
    HAL_GPIO_Init(GPIOD, &gpio);
}

static int sdmmc_init(void)
{
    __HAL_RCC_SDMMC1_CLK_ENABLE();
    sdmmc_gpio_init();

    (void)memset(&hsd, 0, sizeof(hsd));
    hsd.Instance = SDMMC1;
    hsd.Init.ClockEdge = SDMMC_CLOCK_EDGE_RISING;
    hsd.Init.ClockPowerSave = SDMMC_CLOCK_POWER_SAVE_DISABLE;
    hsd.Init.BusWide = SDMMC_BUS_WIDE_4B;
    hsd.Init.HardwareFlowControl = SDMMC_HARDWARE_FLOW_CONTROL_DISABLE;
    hsd.Init.ClockDiv = 4u;          /* PLL1Q 200 MHz / (2*4) = 25 MHz */

    return (HAL_SD_Init(&hsd) == HAL_OK) ? 0 : -1;
}

static int sd_read(uint32_t lba, uint8_t *buf)
{
    return (HAL_SD_ReadBlocks(&hsd, buf, lba, 1u, SD_TIMEOUT_MS) == HAL_OK &&
            HAL_SD_GetCardState(&hsd) == HAL_SD_CARD_TRANSFER)
               ? 0
               : -1;
}

static void print_ascii(const uint8_t *p, uint8_t len)
{
    uint8_t i;

    for (i = 0u; i < len; i++) {
        uint8_t c = p[i];

        BSP_UART_Printf("%c", (c >= 0x20u && c < 0x7Fu) ? c : '.');
    }
}

static void print_card_info(void)
{
    HAL_SD_CardCIDTypedef cid;
    HAL_SD_CardInfoTypeDef info;
    uint8_t name[5];
    uint16_t date;

    (void)memset(&cid, 0, sizeof(cid));
    (void)memset(&info, 0, sizeof(info));

    if (HAL_SD_GetCardCID(&hsd, &cid) == HAL_OK) {
        name[0] = (uint8_t)(cid.ProdName1 >> 24);
        name[1] = (uint8_t)(cid.ProdName1 >> 16);
        name[2] = (uint8_t)(cid.ProdName1 >> 8);
        name[3] = (uint8_t)(cid.ProdName1);
        name[4] = cid.ProdName2;
        date = cid.ManufactDate;

        BSP_UART_Printf("[Lab19] CID: mfr=0x%02X oem=0x%04X name=",
                        (unsigned)cid.ManufacturerID, (unsigned)cid.OEM_AppliID);
        print_ascii(name, 5u);
        BSP_UART_Printf(" rev=%u.%u sn=0x%08lX date=%u-%02u-%02u\r\n",
                        (unsigned)(cid.ProdRev >> 4),
                        (unsigned)(cid.ProdRev & 0x0Fu),
                        (unsigned long)cid.ProdSN,
                        (unsigned)(2000u + ((date >> 9) & 0x7Fu)),
                        (unsigned)((date >> 5) & 0x0Fu),
                        (unsigned)(date & 0x1Fu));
    }

    if (HAL_SD_GetCardInfo(&hsd, &info) == HAL_OK) {
        BSP_UART_Printf("[Lab19] card: type=0x%08lX blocks=%lu x %lu B = %lu MB\r\n",
                        (unsigned long)info.CardType,
                        (unsigned long)info.LogBlockNbr,
                        (unsigned long)info.LogBlockSize,
                        (unsigned long)((info.LogBlockNbr >> 11) *
                                        (info.LogBlockSize >> 9)));
    }

    BSP_UART_Printf("[Lab19] bus: %lu-bit, clock divider %lu\r\n",
                    (unsigned)((hsd.Init.BusWide == SDMMC_BUS_WIDE_4B) ? 4u : 1u),
                    (unsigned long)hsd.Init.ClockDiv);
}

/* ---- FAT ------------------------------------------------------------- */
static int fat_parse(fat_info_t *fat)
{
    uint32_t lba = 0u;
    uint32_t spc;
    uint16_t bytes_per_sec;
    uint16_t reserved;

    if (sd_read(0u, s_sec) != 0) {
        return -1;
    }

    /* MBR? 0x55AA at 0x1FE and a non-zero partition entry. */
    if (s_sec[510] == 0x55u && s_sec[511] == 0xAAu && rd32(&s_sec[0x1C6]) != 0u) {
        lba = rd32(&s_sec[0x1C6]);
        BSP_UART_Printf("[Lab19] MBR: partition 1 type=0x%02X start LBA=%lu\r\n",
                        (unsigned)s_sec[0x1C2], (unsigned long)lba);
        if (sd_read(lba, s_sec) != 0) {
            return -1;
        }
    } else {
        BSP_UART_SendString("[Lab19] no MBR: card starts with a boot sector\r\n");
    }

    if (s_sec[510] != 0x55u || s_sec[511] != 0xAAu) {
        BSP_UART_SendString("[Lab19] boot sector signature missing\r\n");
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
    fat->root_cluster = rd32(&s_sec[0x2C]);
    fat->fat32 = (uint8_t)((fat->root_cluster != 0u) ? 1u : 0u);
    fat->part_lba = lba;
    fat->fat_lba = lba + reserved;
    fat->data_lba = fat->fat_lba + (uint32_t)fat->fat_count * fat->fat_sectors;
    fat->cluster_bytes = spc * bytes_per_sec;

    BSP_UART_Printf("[Lab19] BPB: %u B/sector, %lu sec/cluster (%lu B), "
                    "reserved=%u, FATs=%u x %lu sec, root=%lu\r\n",
                    (unsigned)bytes_per_sec, (unsigned long)spc,
                    (unsigned long)fat->cluster_bytes, (unsigned)reserved,
                    (unsigned)fat->fat_count, (unsigned long)fat->fat_sectors,
                    (unsigned long)fat->root_cluster);
    BSP_UART_Printf("[Lab19] fs  : %.8s, data starts at LBA %lu\r\n",
                    (const char *)&s_sec[0x52], (unsigned long)fat->data_lba);
    return 0;
}

static uint32_t fat_next(const fat_info_t *fat, uint32_t cluster)
{
    uint32_t entry_off = cluster * 4u;
    uint32_t sector = fat->fat_lba + entry_off / SECTOR_BYTES;
    uint32_t offset = entry_off % SECTOR_BYTES;

    if (sd_read(sector, s_sec2) != 0) {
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
        BSP_UART_SendString("[Lab19] root listing: FAT12/16 not handled here\r\n");
        return;
    }

    per_cluster = fat->cluster_bytes / SECTOR_BYTES;
    BSP_UART_SendString("[Lab19] root directory:\r\n");

    while (cluster >= 2u && cluster < 0x0FFFFFF8u && guard++ < 64u) {
        uint32_t s;

        for (s = 0u; s < per_cluster; s++) {
            uint32_t lba = fat->data_lba + (cluster - 2u) * per_cluster + s;
            uint32_t off;

            if (sd_read(lba, s_sec) != 0) {
                return;
            }
            for (off = 0u; off < SECTOR_BYTES; off += 32u) {
                const uint8_t *e = &s_sec[off];
                uint8_t attr = e[11];

                if (e[0] == 0x00u) {
                    BSP_UART_SendString("[Lab19] (end of directory)\r\n");
                    return;
                }
                if (e[0] == 0xE5u || attr == 0x0Fu) {
                    continue;               /* deleted / long name */
                }
                if (count >= MAX_ENTRIES) {
                    BSP_UART_SendString("[Lab19] ... (list truncated)\r\n");
                    return;
                }
                BSP_UART_SendString("[Lab19]  ");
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

int main(void)
{
    fat_info_t fat;

    HAL_Init();
    EXP_SystemClock_Config();
    EXP_Board_Init();
    BSP_UART_Init(EXP_UART_BAUD);

    BSP_UART_SendString("\r\n[Lab19] SD card on SDMMC1 (PC8-12 D0-3/CK, PD2 CMD)\r\n");

    if (sdmmc_init() != 0) {
        fail_loop("[Lab19] SD init FAILED (no card?)\r\n");
    }
    BSP_UART_SendString("[Lab19] card initialised\r\n");
    print_card_info();

    (void)memset(&fat, 0, sizeof(fat));
    if (fat_parse(&fat) != 0) {
        fail_loop("[Lab19] FAT boot sector parse FAILED\r\n");
    }
    list_root(&fat);

    BSP_UART_SendString("[Lab19] done, LED heartbeat\r\n");
    for (;;) {
        BSP_LED_Toggle(1);
        HAL_Delay(500u);
    }
}
