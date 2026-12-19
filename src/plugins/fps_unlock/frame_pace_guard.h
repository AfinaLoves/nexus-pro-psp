#ifndef NEXUS_FRAME_PACE_GUARD_H
#define NEXUS_FRAME_PACE_GUARD_H

#include <stdint.h>

/* Accessed under the Allegrex IRQ lock. Time differences use modulo-2^32
 * arithmetic so both VCount and the low microsecond clock may wrap. */
typedef struct {
    uint32_t previous, native_us, window_us;
    uint32_t last_vc, vc_offset;
    unsigned char have_time, samples, window_n, changed, wait_frames, have_vc;
    unsigned char tripped, notify, vblank_done, delay_cut;
    unsigned char hard_tripped;
    uint16_t recover_frames;
} FramePaceGuard;

static inline void pace_trip(FramePaceGuard *p) {
    p->tripped = p->notify = 1;
    p->changed = p->have_vc = 0;
    p->recover_frames = 0;
}

static inline void pace_trip_hard(FramePaceGuard *p) {
    p->tripped = p->hard_tripped = p->notify = 1;
    p->changed = p->have_vc = 0;
    p->recover_frames = 0;
}

static inline int pace_wait(FramePaceGuard *p, int cycles) {
    if (p->tripped || cycles < 2) return cycles;
    /* A 20 Hz (or slower) video loop requesting three retraces would run
     * at least 3x faster. Preserve this very request, including the CB path. */
    if (cycles >= 3) {
        pace_trip(p);
        return cycles;
    }
    p->changed = 1;
    p->wait_frames = 2;
    p->have_vc = 0;
    p->vblank_done = 1;
    return 1;
}

/* Unified per-frame token bucket for single sceDisplayWaitVblankStart(CB) calls.
 * Returns 1 if the caller must perform the real VBlank wait, 0 to skip a
 * redundant 2nd wait in the same present frame (30 -> 60 FPS). A 3rd wait in
 * the same frame indicates a <=20 Hz video/cutscene loop -> trip guard. */
static inline int pace_wait_single(FramePaceGuard *p) {
    if (p->tripped) return 1;
    if (p->vblank_done == 0) {
        p->vblank_done = 1;
        return 1;
    }
    if (p->vblank_done == 1) {
        p->vblank_done = 2;
        p->changed = 1;
        p->wait_frames = 2;
        p->have_vc = 0;
        return 0;
    }
    pace_trip(p);
    return 1;
}

/* Guarded 30 FPS delay-pacer (sceKernelDelayThread/CB on the render thread):
 * halves a single ~33.3 ms frame sleep per present frame, leaving short
 * system/audio sleeps and long waits untouched. */
static inline uint32_t pace_delay_us(FramePaceGuard *p, uint32_t us, int enabled) {
    if (!enabled || p->tripped || p->delay_cut) return us;
    if (us >= 29000u && us <= 36000u) {
        p->delay_cut = 1;
        p->changed = 1;
        return us / 2u;
    }
    return us;
}

/* Double elapsed ticks only, never the absolute system-wide counter.
 * On rollback, freeze the offset and resume native deltas. Dropping the
 * accumulated offset would turn a backwards jump into a huge unsigned dt. */
static inline uint32_t pace_vcount(FramePaceGuard *p, uint32_t vc, int enabled) {
    if (enabled && !p->tripped && !p->wait_frames) {
        uint32_t delta = vc - p->last_vc;
        if (p->have_vc && delta && delta <= 3u) {
            p->vc_offset += delta;
            p->changed = 1;
        }
        p->last_vc = vc;
        p->have_vc = 1;
    } else {
        p->have_vc = 0;
    }
    return vc + p->vc_offset;
}

/* Estimate the native frame period during warmup or while disabled.
 * After an actual intervention, reject a sustained >2.5x acceleration over
 * six presents. Aggregate intervals to tolerate duplicate submissions,
 * jitter and occasional short frames. Do not infer game state from RAM. */
static inline void frame_pace_guard(FramePaceGuard *p, uint32_t now, int enabled) {
    uint32_t dt = now - p->previous;
    p->previous = now;
    p->vblank_done = 0;
    p->delay_cut = 0;
    if (p->wait_frames) --p->wait_frames;
    if (!p->have_time || dt > 125000u) {
        p->have_time = 1;
        p->window_n = p->changed = 0;
        p->window_us = 0;
        return;
    }
    if (!enabled || p->tripped) {
        p->window_n = p->changed = 0;
        p->window_us = 0;
        if (dt >= 12500u && dt <= 55000u) {
            p->native_us = p->samples ? (7u * p->native_us + dt) / 8u : dt;
            if (p->samples < 16) ++p->samples;
            /* Soft-trip recovery after loading screens/cutscenes (never recovers hard_tripped fixed-step games). */
            if (p->tripped && !p->hard_tripped && enabled) {
                if (++p->recover_frames >= 180u) {
                    p->tripped = 0;
                    p->recover_frames = 0;
                }
            }
        }
        return;
    }
    p->window_us += dt;
    if (++p->window_n == 6) {
        uint32_t ref = p->samples >= 16 ? p->native_us : 16667u;
        if (p->changed && p->window_us * 5u < ref * 12u) pace_trip_hard(p);
        p->window_n = p->changed = 0;
        p->window_us = 0;
    }
}

#endif
