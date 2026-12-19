#ifndef NEXUS_MACRO_FORGE_H
#define NEXUS_MACRO_FORGE_H

#include <stdint.h>

/* NEXUS MACRO FORGE (VOL11 Ф3): record & replay game combo macros.
 * Hard rules: NO malloc, NO disk IO in hot-path (ctrl hook),
 * all buffers static in .bss, disk writes only from worker thread. */

#define MF_SLOT_COUNT     4
#define MF_EVENTS_PER_SLOT 256
/* event = {u16 buttons, u8 lx, u8 ly, u16 frame_delta} = 6 bytes, packed */
#define MF_EVENT_SIZE      6
/* One active slot in RAM and four indexed records on disk. */

typedef enum {
    MF_STATE_IDLE      = 0,
    MF_STATE_RECORDING = 1,
    MF_STATE_PLAYING   = 2
} MacroForgeState;

void macro_forge_init(void);
void macro_forge_shutdown(void);

/* Hot-path processor, called from sceCtrl hooks AFTER input_pro_process_raw.
 * raw_buttons: physical active-high mask BEFORE any remap (safety cancel).
 * buttons/lx/ly: processed output - macro events are mixed in-place.
 * Zero syscalls, zero IO, zero float. */
void macro_forge_process(const unsigned int *raw_buttons,
                         unsigned int *buttons,
                         uint8_t *lx, uint8_t *ly);

/* Slot / state management (menu thread only) */
void macro_forge_set_slot(int slot);
int  macro_forge_get_slot(void);
void macro_forge_start_record(int slot);
void macro_forge_start_play(int slot);
void macro_forge_stop(void);
void macro_forge_clear_slot(int slot);
MacroForgeState macro_forge_get_state(void);
int  macro_forge_slot_event_count(int slot);
const char *macro_forge_state_name(int ru);

/* Worker-thread pump: performs pending disk save/load (ms0 only).
 * Safe to call from nexus_worker_thread / poll loop. */
void macro_forge_worker_tick(void);

void macro_forge_tick_sample(unsigned int b, uint8_t x, uint8_t y);

#endif /* NEXUS_MACRO_FORGE_H */