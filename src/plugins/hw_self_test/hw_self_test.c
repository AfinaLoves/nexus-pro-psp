#include <pspkernel.h>
#include <psppower.h>
#include <pspsysreg.h>
#include <pspdisplay.h>
#include "hw_self_test.h"

#define HW(a) (*(volatile uint32_t *)(uintptr_t)(a))

// Test patterns for KSEG1 bus stress
static const uint32_t kseg1_patterns[] = {
    0x00000000, 0x11111111, 0x22222222, 0x33333333,
    0x44444444, 0x55555555, 0x66666666, 0x77777777,
    0x88888888, 0x99999999, 0xAAAAAAAA, 0xBBBBBBBB,
    0xCCCCCCCC, 0xDDDDDDDD, 0xEEEEEEEE, 0xFFFFFFFF
};

// Memory test pattern
static inline int test_kseg1_stress(uintptr_t addr, size_t size) {
    uint32_t *p = (uint32_t *)addr;
    size_t i, j;
    for (i = 0; i < size / sizeof(uint32_t); i++) {
        for (j = 0; j < sizeof(kseg1_patterns)/sizeof(kseg1_patterns[0]); j++) {
            p[i] = kseg1_patterns[j];
            if (p[i] != kseg1_patterns[j]) {
                return -1;
            }
        }
    }
    return 0;
}

// Check PLL lock status register (0xBC100068)
static int check_pll_lock(void) {
    volatile uint32_t *reg = (volatile uint32_t *)0xBC100068;
    uint32_t value = *reg;
    return (value & 0x10000) ? 0 : -1;
}

// Test CPU frequency settings (444 vs 400 vs 366 vs 333)
static int set_cpu_freq_test(int freq) {
    return scePowerSetCpuClockFrequency(freq);
}

// Test ME heartbeat
static int check_me_heartbeat(void) {
    uint32_t *heartbeat = (uint32_t *)0xA0000000; // ME mailbox heartbeat
    return (*heartbeat != 0) ? 0 : -1;
}

int hw_self_test_run(void) {
    int ret = 0;
    int freqs[] = {444, 400, 366, 333};
    int i;
    volatile uint32_t *status_reg = (volatile uint32_t *)0xBC200004;
    uint32_t bit_status = *status_reg;

    // Test 1: KSEG1 bus stress patterns
    if (test_kseg1_stress(0x80000000, 0x100000)) {
        ret = -1;
    }

    // Test 2: Bit status check (0xBC200004)
    if (bit_status & 0x1) {
        // Critical bits set - failure
        ret = -1;
    }

    // Test 3: PLL lock status (0xBC100068)
    if (check_pll_lock()) {
        ret = -1;
    }

    // Test 4: ME heartbeat (0xA0000000)
    if (check_me_heartbeat()) {
        ret = -1;
    }

    // Test 5: CPU frequency test
    for (i = 0; i < sizeof(freqs)/sizeof(freqs[0]); i++) {
        if (set_cpu_freq_test(freqs[i]) < 0) {
            ret = -1;
        }
    }

    return ret;
}