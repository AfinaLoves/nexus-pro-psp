#pragma once
#include <stdint.h>
#include <stddef.h>

#define MF_SLOT_COUNT      4
#define MF_EVENTS_PER_SLOT 256
#define MF_EVENT_SIZE      6

typedef enum {
    MF_STATE_IDLE      = 0,
    MF_STATE_RECORDING = 1,
    MF_STATE_PLAYING   = 2
} MacroForgeState;

typedef struct {
    uint16_t buttons;
    uint8_t  lx;
    uint8_t  ly;
    uint16_t frame_delta;
} MfEvent;

typedef struct {
    uint16_t count;
    MfEvent events[MF_EVENTS_PER_SLOT];
} MfSlot;

typedef struct {
    MfSlot active;
    int slot;
    int dirty;
    volatile int injecting;
    MacroForgeState state;
    uint16_t pos, wait_frames;
    MfEvent held;
    uint32_t playback;
} MacroEngine;

static inline void mf_stop(MacroEngine *m) {
    m->injecting = 0;
    if (m->state == MF_STATE_RECORDING) m->dirty = 1;
    m->state = MF_STATE_IDLE;
}

static inline void mf_start_record(MacroEngine *m, int slot) {
    if (slot != m->slot || m->dirty) return;
    m->active.count = 0;
    m->state = MF_STATE_RECORDING;
}

static inline void mf_start_play(MacroEngine *m, int slot) {
    if (slot != m->slot || !m->active.count || m->state != MF_STATE_IDLE) return;
    m->pos = m->wait_frames = 0;
    m->state = MF_STATE_PLAYING;
}

static inline void mf_clear_slot(MacroEngine *m, int slot) {
    if (slot != m->slot) return;
    mf_stop(m);
    m->active.count = 0;
    m->dirty = 1;
}

static inline void mf_tick_sample(MacroEngine *m, unsigned b, uint8_t x, uint8_t y) {
    int inject = 0;
    if (m->state == MF_STATE_RECORDING) {
        MfEvent *last = m->active.count ? &m->active.events[m->active.count - 1] : NULL;
        if (last && last->buttons == (uint16_t)b && last->lx == x && last->ly == y && last->frame_delta < 65535)
            last->frame_delta++;
        else if (m->active.count < MF_EVENTS_PER_SLOT)
            m->active.events[m->active.count++] = (MfEvent){(uint16_t)b, x, y, 1};
        else mf_stop(m);
    } else if (m->state == MF_STATE_PLAYING) {
        if (b & 0xFFFFu) mf_stop(m);
        else {
            if (!m->wait_frames && m->pos < m->active.count) {
                m->held = m->active.events[m->pos++];
                m->wait_frames = m->held.frame_delta ? m->held.frame_delta : 1;
            }
            if (m->wait_frames) { --m->wait_frames; inject = 1; }
            else mf_stop(m);
        }
    }
    m->playback = m->held.buttons | ((uint32_t)m->held.lx << 16) | ((uint32_t)m->held.ly << 24);
    m->injecting = inject;
}
