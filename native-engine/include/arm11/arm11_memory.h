#ifndef ARM11_MEMORY_H
#define ARM11_MEMORY_H

/* Reusable ARM11 memory copy kernel. Non-overlapping buffers only.
 * Variants: byte reference, optimized C (4-byte words), ARMv6K assembly
 * (8-word LDMIA/STMIA blocks when both pointers are 4-byte aligned). */

#include <stdint.h>
#include <stddef.h>
#include "arm11_common.h"

static inline void arm11_mem_copy_ref(void *dst, const void *src, size_t bytes) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < bytes; i++) d[i] = s[i];
}

static inline void arm11_mem_copy_c(void *ARM11_RESTRICT dst, const void *ARM11_RESTRICT src,
                                    size_t bytes) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    size_t i = 0;
    if ((((uintptr_t)d | (uintptr_t)s) & 3u) == 0) {
        for (; i + 4 <= bytes; i += 4) {
            uint32_t v;
            __builtin_memcpy(&v, s + i, 4);
            __builtin_memcpy(d + i, &v, 4);
        }
    }
    for (; i < bytes; i++) d[i] = s[i];
}

static inline void arm11_mem_copy_asm(void *dst, const void *src, size_t bytes) {
#if ARM11_ASM
    if (!bytes) return;
    if ((((uintptr_t)dst | (uintptr_t)src) & 3u) != 0) {
        arm11_mem_copy_c(dst, src, bytes);
        return;
    }
    register uint8_t *dp __asm__("r0") = (uint8_t *)dst;
    register const uint8_t *sp __asm__("r1") = (const uint8_t *)src;
    register size_t n __asm__("r2") = bytes;
    __asm__ volatile(
        ".syntax unified\n\t"
        "cmp %[n], #32\n\t"
        "blo 2f\n\t"
        "1:\n\t"
        "ldmia %[sp]!, {r3-r10}\n\t"
        "stmia %[dp]!, {r3-r10}\n\t"
        "sub %[n], %[n], #32\n\t"
        "cmp %[n], #32\n\t"
        "bhs 1b\n\t"
        "2:\n\t"
        "cmp %[n], #4\n\t"
        "blo 4f\n\t"
        "3:\n\t"
        "ldr r3, [%[sp]], #4\n\t"
        "str r3, [%[dp]], #4\n\t"
        "sub %[n], %[n], #4\n\t"
        "cmp %[n], #4\n\t"
        "bhs 3b\n\t"
        "4:\n\t"
        "cmp %[n], #0\n\t"
        "beq 6f\n\t"
        "5:\n\t"
        "ldrb r3, [%[sp]], #1\n\t"
        "strb r3, [%[dp]], #1\n\t"
        "subs %[n], %[n], #1\n\t"
        "bne 5b\n\t"
        "6:\n\t"
        : [dp] "+r"(dp), [sp] "+r"(sp), [n] "+r"(n)
        :
        : "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "cc", "memory"
    );
#else
    arm11_mem_copy_c(dst, src, bytes);
#endif
}

#endif
