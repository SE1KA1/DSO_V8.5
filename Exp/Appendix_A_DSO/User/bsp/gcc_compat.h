/**
 * @file gcc_compat.h
 * @brief arm-none-eabi-gcc spelling of the ARMCC keywords used by the DSO.
 *
 * Force-included by the generated Makefile (-include) so sources that do
 * not pull in CMSIS still see __weak/__packed/__align.
 */
#ifndef GCC_COMPAT_H
#define GCC_COMPAT_H

#if defined(__GNUC__)

#ifndef __weak
#define __weak __attribute__((weak))
#endif

#ifndef __packed
#define __packed __attribute__((packed))
#endif

#ifndef __align
#define __align(n) __attribute__((aligned(n)))
#endif

#ifndef __forceinline
#define __forceinline inline __attribute__((always_inline))
#endif

#ifndef __ASM
#define __ASM __asm
#endif

#endif /* __GNUC__ */

#endif /* GCC_COMPAT_H */
