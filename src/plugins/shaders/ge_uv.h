#pragma once
#include <stdint.h>

/* GU_TEXTURE_32BITF is the GE's wire format. Encode a signed half-texel
 * coordinate (magnitude <= 1025) without touching the CPU's FPU. */
static inline uint32_t ge_uv_q1(int n) {
    if (!n) return 0;
    unsigned mag = n < 0 ? 0u - (unsigned)n : (unsigned)n;
    unsigned bit = 31u - (unsigned)__builtin_clz(mag);
    return (n < 0 ? 0x80000000u : 0u) | ((126u + bit) << 23) |
           ((mag << (23u - bit)) & 0x007fffffu);
}
