#ifndef NEXUS_CAL_PASSPORT_H
#define NEXUS_CAL_PASSPORT_H

#include <stddef.h>
#include <stdint.h>

#define NEXUS_AIO_STATE_PATH "ms0:/seplugins/nexus_allinone.bin"
#define NEXUS_AIO_MAGIC      0x4E584131u
#define NEXUS_AIO_VERSION    1u
#define NEXUS_DEFAULT_SAFE_CPU_MHZ 444
#define NEXUS_DEFAULT_SAFE_BUS_MHZ 222

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t stage;
    uint32_t testing_stage;
    uint32_t testing_idx;
    uint32_t step_idx;

    int32_t  psp_model;
    uint32_t tachyon_ver;
    uint32_t baryon_ver;
    uint32_t fuse_config;
    int32_t  vcur, vdef, vmax;
    int32_t  batt_idle_mv;
    int32_t  batt_min_mv;
    int32_t  batt_temp_c;
    int32_t  batt_pct;
    int32_t  stick_x, stick_y;
    uint32_t stick_ok;
    uint32_t buttons_stuck;
    uint32_t ms_mbps_x10;

    uint32_t stock_ge_fps_x10;
    uint32_t stock_dma_x10;
    uint32_t stock_me_bps;

    uint32_t max_cpu_nom_mhz;
    uint32_t max_cpu_meas_mhz;
    uint32_t cpu_crash_mhz;
    uint32_t top_me_bps;
    uint32_t me_errs;
    uint32_t me_alive;
    uint32_t vfpu_ok_all;

    uint32_t max_bus_mhz;
    uint32_t bus_crash_mhz;
    uint32_t top_ge_fps_x10;
    uint32_t top_dma_x10;

    uint32_t crc;
} NexusAllInOneDisk;

static inline uint32_t nexus_cal_aio_crc(const NexusAllInOneDisk *s) {
    const uint8_t *p = (const uint8_t *)s;
    size_t n = offsetof(NexusAllInOneDisk, crc);
    uint32_t h = 0x811C9DC5u;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 0x01000193u;
    }
    return h;
}

/* Auto-finalizes a passport interrupted by the single expected crash wall
 * during the 1-pass joint stress ladder so the user doesn't need to reopen
 * NexusCalV2 after rebooting back into CFW. Returns 1 if finalized. */
static inline int nexus_cal_try_autofinalize(NexusAllInOneDisk *s) {
    if (!s || s->magic != NEXUS_AIO_MAGIC || s->version != NEXUS_AIO_VERSION ||
        s->crc != nexus_cal_aio_crc(s)) {
        return 0;
    }
    if (s->stage >= 4u || s->testing_stage == 0xFFu) return 0;
    if ((s->testing_stage == 2u && s->cpu_crash_mhz > 0u) ||
        (s->testing_stage == 3u && s->bus_crash_mhz > 0u)) {
        if (s->max_cpu_nom_mhz < 333u) s->max_cpu_nom_mhz = 333u;
        if (s->max_bus_mhz < 166u) s->max_bus_mhz = 166u;
        s->stage = 4u;
        s->testing_stage = 0xFFu;
        s->step_idx = 0u;
        s->crc = nexus_cal_aio_crc(s);
        return 1;
    }
    return 0;
}

/* Computes margin-aware 24/7 safe gaming ceilings from NexusAllInOneDisk.
 * Returns 1 if passport is valid and complete (stage >= 4), else 0 with defaults. */
static inline int nexus_cal_compute_safe_limits(const NexusAllInOneDisk *s,
                                                int *out_cpu_mhz,
                                                int *out_bus_mhz) {
    if (!s || s->magic != NEXUS_AIO_MAGIC || s->version != NEXUS_AIO_VERSION ||
        s->stage < 4u || s->crc != nexus_cal_aio_crc(s)) {
        if (out_cpu_mhz) *out_cpu_mhz = NEXUS_DEFAULT_SAFE_CPU_MHZ;
        if (out_bus_mhz) *out_bus_mhz = NEXUS_DEFAULT_SAFE_BUS_MHZ;
        return 0;
    }

    uint32_t cpu = s->max_cpu_nom_mhz;
    if (cpu < 333u) cpu = 333u;
    if (cpu > 702u) cpu = 702u;
    if (cpu > 333u) {
        cpu = (cpu / 6u) * 6u;
        if (cpu < 336u) cpu = 333u;
    }

    /* Apply >= 24 MHz continuous real-game margin below isolated CPU burst max
     * (and >= 30 MHz below crash wall), then keep clean 2:1 PLL:BUS ratio. */
    if (cpu >= 357u) cpu -= 24u;
    else cpu = 333u;

    while (s->cpu_crash_mhz > 0u && s->cpu_crash_mhz >= cpu &&
           (s->cpu_crash_mhz - cpu) < 30u && cpu >= 339u) {
        cpu -= 6u;
    }
    if (!s->vfpu_ok_all || s->me_errs != 0u) {
        cpu = (cpu >= 339u) ? (cpu - 6u) : 333u;
    }
    if (cpu < 336u) cpu = 333u;

    uint32_t bus = s->max_bus_mhz;
    if (bus < 166u) bus = 166u;
    if (bus > 351u) bus = 351u;
    if (bus >= 172u) bus -= 6u;
    else bus = 166u;

    while (s->bus_crash_mhz > 0u && s->bus_crash_mhz >= bus &&
           (s->bus_crash_mhz - bus) < 12u && bus >= 172u) {
        bus -= 6u;
    }
    /* Keep clean 2:1 CPU:BUS divider (0x01FF01FF) capped by safe BUS */
    if (bus > cpu / 2u) {
        bus = cpu / 2u;
    } else if (cpu > bus * 2u) {
        uint32_t aligned_cpu = (bus * 2u / 6u) * 6u;
        cpu = (aligned_cpu >= 336u) ? aligned_cpu : 333u;
        bus = (cpu > 333u) ? (cpu / 2u) : 166u;
    }
    if (bus < 166u) bus = 166u;

    if (out_cpu_mhz) *out_cpu_mhz = (int)cpu;
    if (out_bus_mhz) *out_bus_mhz = (int)bus;
    return 1;
}

#endif
