#ifndef NEXUS_OC_DRIVER_H
#define NEXUS_OC_DRIVER_H

#include <stdint.h>
#include <stddef.h>
#include "oc_math.h"

typedef struct {
    int       initialized;
    int       cfw_available;
    int       hw_supported;
    int       sys_event_registered;
    int       pending_verify;
    int       live_valid;
    int       oc_active;
    int       psp_model;
    OcPllSpec spec;
    uint32_t  target_cpu_khz;
    uint32_t  target_bus_khz;
    uint32_t  last_pll_khz;
    uint32_t  last_cpu_khz;
    uint32_t  last_bus_khz;
    uint32_t  last_refresh_param1;
    uint32_t  suspend_count;
    uint32_t  resume_count;
    int       vcore_supported;
    int       vcore_stock_max;
    int       vcore_current;
    int       eco_undervolt;
    uint32_t  fuse_config;
} OcDriverStatus;

/* Initialize OC hardware driver (safe no-op guard on PPSSPP / non-CFW) */
OcStatus oc_driver_init(void);

/* Restore stock clocks if needed, unregister SysEvent, and release resources */
void     oc_driver_shutdown(void);

/* Returns 1 if real CFW + supported PSP hardware (01g..09g) is available, else 0 */
int      oc_driver_is_hw_supported(void);

/* Returns 1 only when custom PLL overclock is currently active (0 in STOCK) */
int      oc_driver_is_oc_active(void);

/* Last OcStatus returned by oc_driver_set_clocks / restore_stock + short name */
OcStatus    oc_driver_last_status(void);
const char *oc_status_name(OcStatus st);

/* Re-assert requested OC gears/PLL if VSH (scePower_driver) silently downclocked CPU/BUS */
void        oc_driver_keep_clocks(void);

/* Enforce a 333/166 MHz minimum floor in XMB/VSH so Sony never drops CPU/bus to 222/111 */
void        oc_driver_enforce_vsh_floor(void);

/* Snapshot current driver state */
OcStatus oc_driver_get_status(OcDriverStatus *out_status);

/* Read and decode live PLL/CPU/BUS hardware registers */
OcStatus oc_driver_read_live_clocks(OcLiveClocks *out_live);

/* Apply target CPU/BUS clocks with safe PLL ramping and eDRAM refresh update */
OcStatus oc_driver_set_clocks(uint32_t target_cpu_khz, uint32_t target_bus_khz,
                              uint32_t max_pll_khz);

void oc_driver_set_skip_mask(uint64_t mask);

/* WLAN safety notification (uOFW clockFrequency.c:476-499): while active,
 * sharp PLL jumps above stock clocks are refused (OC_ERR_WLAN_BUSY). */
void oc_driver_notify_wlan(int active);

/* Exact 09g unity gears, including the first custom grid point at 330 MHz. */
OcStatus oc_driver_set_grid(unsigned int num);

/* Smoothly ramp back down (if needed) and restore stock 333/166 clocks */
OcStatus oc_driver_restore_stock(void);

/* Measure effective CPU clock in kHz using calibrated 11-cycle MIPS ALU loop */
OcStatus oc_driver_measure_cpu_khz(uint32_t iterations, uint32_t *out_cpu_khz,
                                   uint32_t *out_elapsed_us);

/* Uncached KSEG1 (0xA0000000) memory pattern integrity test.
 * When buf_opt != NULL: buf_opt must reside in User/KSEG0/KSEG1 main RAM
 * (0x08000000..0x0BFFFFFF physical), be 64-byte aligned, and word_count must
 * be a non-zero multiple of 16 words (64 bytes) without size overflow.
 * When buf_opt == NULL: uses internal 64-byte aligned 2048-byte scratch buffer. */
OcStatus oc_driver_test_kseg1_ram(uint32_t *buf_opt, size_t word_count,
                                  uint32_t seed, uint32_t *out_errors);

/* Software Tachyon Vcore control (clamped to safe Sony Pommel range 0x100..0x700) */
OcStatus oc_driver_set_vcore(int vcore);
void     oc_driver_set_eco_undervolt(int enable);

#endif /* NEXUS_OC_DRIVER_H */
