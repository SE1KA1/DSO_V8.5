/**
 * @file xo2_modea.h
 * @brief Minimal XO2 ModeA (FMC16) client for the teaching labs.
 *
 * The XO2 colleague's ModeA firmware exposes the 8 panel keys (F1..F8),
 * the 8-digit 7-segment display (DP8..DP1), LED1..LED12 and DS1..DS8 over
 * the FMC16 link.  This module implements only the subset needed by Lab03
 * and Lab06:
 *   - GET_STATUS  -> key_state / PI / PO / PIO / timestamp
 *   - SET_DISPLAY -> 32-bit hex value on DP8..DP1
 *   - SET_LED     -> LED1..LED12 mask
 *   - SET_SEG_RAW -> one raw 7-segment digit
 *
 * It is a trimmed port of XO2交接/STM32_ModeA/Core/Src/Tasks/platform/fmc_link.c
 * and Tasks/common/experiment_data.c; the packet format and CRC are unchanged.
 */
#ifndef XO2_MODEA_H
#define XO2_MODEA_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t keys;          /* F1..F10, bit0=F1, 1=pressed */
    uint16_t key_events;    /* low 12 bits of the XO2 event counter */
    uint16_t pi;            /* PI requested by the host */
    uint32_t po;            /* PO[31:0] currently displayed */
    uint16_t pio;           /* LED1..LED12 mask */
    uint32_t timestamp_ms;  /* XO2 timestamp */
    uint8_t  mode;          /* ModeA = 12 */
    uint8_t  valid;         /* 1 = response parsed */
} XO2_Status;

/** Initialize FMC bank1 + PH8 bridge + DWT. @return 0 ok. */
int XO2_Init(void);

/** Read ModeA status (GET_STATUS). @return 0 ok, <0 FMC/protocol error. */
int XO2_ReadStatus(XO2_Status *status);

/** Raw FMC word probe (bridge enabled for one read).
 *  Useful to distinguish "bus not connected" (0xFFFF) from protocol errors. */
uint16_t XO2_ProbeBus(void);

/** Ask XO2 to switch to a ModeA/profile (mode 12 = MA). @return 0 ok. */
int XO2_SetMode(uint8_t mode);

/** Show a 32-bit hex value on DP8..DP1. @return 0 ok. */
int XO2_SetDisplayHex(uint32_t value);

/** Set LED1..LED12 mask (bit0=LED1). @return 0 ok. */
int XO2_SetLedMask(uint16_t mask);

/** Set one raw 7-segment digit (index 0=DP8 .. 7=DP1). */
int XO2_SetSegRaw(uint8_t digit_index, uint8_t seg_pattern, uint8_t raw_enable);

#ifdef __cplusplus
}
#endif

#endif /* XO2_MODEA_H */
