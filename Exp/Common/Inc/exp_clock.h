/**
 * @file exp_clock.h
 * @brief Teaching-board clock tree: HSE 25 MHz bypass -> SYSCLK 400 MHz.
 *
 * 400 MHz matches the validated DSO firmware (VOS1, FLASH_LATENCY_4).
 * 480 MHz needs VOS0 and is kept as an optional exercise in Lab05.
 */
#ifndef EXP_CLOCK_H
#define EXP_CLOCK_H

#ifdef __cplusplus
extern "C" {
#endif

void EXP_SystemClock_Config(void);

#ifdef __cplusplus
}
#endif

#endif /* EXP_CLOCK_H */
