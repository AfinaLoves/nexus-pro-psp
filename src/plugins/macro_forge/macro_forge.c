#include "../../core/bridge_internal.h"
#include "macro_forge.h"
#include <string.h>

#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspiofilemgr.h>
#include <pspiofilemgr_kernel.h>
#else
#define PSP_CTRL_UP       0x000010
#define PSP_CTRL_RIGHT    0x000020
#define PSP_CTRL_DOWN     0x000040
#define PSP_CTRL_LEFT     0x000080
#define PSP_CTRL_LTRIGGER 0x000100
#define PSP_CTRL_RTRIGGER 0x000200
#define PSP_CTRL_TRIANGLE 0x001000
#define PSP_CTRL_CIRCLE   0x002000
#define PSP_CTRL_CROSS    0x004000
#define PSP_CTRL_SQUARE   0x008000
#define PSP_CTRL_SELECT   0x000008
#define PSP_CTRL_START    0x000004
#endif

typedef struct {
    uint16_t buttons;
    uint8_t  lx;
    uint8_t  ly;
    uint16_t frame_delta;
} MfEvent;

/* Only the worker switches slots or touches ms0. Hooks never change slots. */
typedef struct {
    uint16_t count;
    MfEvent events[MF_EVENTS_PER_SLOT];
} MfSlot;
_Static_assert(sizeof(MfSlot) == 2 + MF_EVENTS_PER_SLOT * MF_EVENT_SIZE, "macro ABI");
static MfSlot active;
static int s_slot, dirty;
static volatile int injecting;
static MacroForgeState s_state;
static uint16_t pos, wait_frames;
static MfEvent held;

#ifndef NEXUS_HOST_SIM
#define MF_FILE_PATH "ms0:/seplugins/nexus_macros.bin"
static int flush_slot(void) {
    if (!dirty) return 1;
    int fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_macros.bin" : MF_FILE_PATH, PSP_O_CREAT | PSP_O_RDWR, 0777);
    if (fd < 0) return 0;
    int off = s_slot * sizeof(active);
    int size = 2 + active.count * sizeof(MfEvent);
    int ok = sceIoLseek(fd, off, PSP_SEEK_SET) == off && sceIoWrite(fd, &active, size) == size;
    if (sceIoClose(fd) < 0) ok = 0;
    if (ok) dirty = 0;
    return ok;
}
static void load_slot(int slot) {
    s_slot = slot;
    active.count = 0;
    int fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_macros.bin" : MF_FILE_PATH, PSP_O_RDONLY, 0);
    if (fd < 0) return;
    int off = slot * sizeof(active);
    if (sceIoLseek(fd, off, PSP_SEEK_SET) == off) {
        int n = sceIoRead(fd, &active, sizeof(active));
        if (n < 2 || active.count > MF_EVENTS_PER_SLOT ||
            n < (int)(2 + active.count * sizeof(MfEvent))) active.count = 0;
    }
    sceIoClose(fd);
}
#endif
void macro_forge_init(void) {
    s_state = MF_STATE_IDLE;
    dirty = 0;
#ifndef NEXUS_HOST_SIM
    load_slot(0);
#endif
}
void macro_forge_shutdown(void) { s_state = MF_STATE_IDLE; }
void macro_forge_set_slot(int slot) {
    if ((unsigned)slot >= MF_SLOT_COUNT || slot == s_slot || s_state != MF_STATE_IDLE) return;
#ifndef NEXUS_HOST_SIM
    if (flush_slot()) load_slot(slot);
#else
    s_slot = slot;
    active.count = 0;
#endif
}
int macro_forge_get_slot(void) { return s_slot; }
MacroForgeState macro_forge_get_state(void) { return s_state; }
int macro_forge_slot_event_count(int slot) { return slot == s_slot ? active.count : 0; }

const char *macro_forge_state_name(int ru) {
    switch (s_state) {
        case MF_STATE_RECORDING: return ru ? "ЗАПИСЬ" : "RECORD";
        case MF_STATE_PLAYING:   return ru ? "ВОСПРОИЗВ." : "PLAY";
        default:                 return ru ? "ВЫКЛ" : "OFF";
    }
}

void macro_forge_start_record(int slot) {
    if (slot != s_slot || dirty) return;
    active.count = 0;
    s_state = MF_STATE_RECORDING;
}
void macro_forge_start_play(int slot) {
    if (slot != s_slot || !active.count || s_state != MF_STATE_IDLE) return;
    pos = wait_frames = 0;
    s_state = MF_STATE_PLAYING;
}
void macro_forge_stop(void) {
    injecting = 0;
    if (s_state == MF_STATE_RECORDING) dirty = 1;
    s_state = MF_STATE_IDLE;
}
void macro_forge_clear_slot(int slot) {
    if (slot != s_slot) return;
    macro_forge_stop();
    active.count = 0;
    dirty = 1;
}
void macro_forge_worker_tick(void) {
#ifndef NEXUS_HOST_SIM
    static unsigned retry;
    if (retry) { --retry; return; }
    if (dirty && s_state == MF_STATE_IDLE && !flush_slot()) retry = 60;
#endif
}
/* The worker is the only writer. Record at most one sample per tick. */
static uint32_t playback;

void macro_forge_tick_sample(unsigned int b, uint8_t x, uint8_t y) {
    int inject = 0;
    if (s_state == MF_STATE_RECORDING) {
        MfEvent *last = active.count ? &active.events[active.count - 1] : NULL;
        if (last && last->buttons == (uint16_t)b && last->lx == x && last->ly == y && last->frame_delta < 65535)
            last->frame_delta++;
        else if (active.count < MF_EVENTS_PER_SLOT)
            active.events[active.count++] = (MfEvent){(uint16_t)b, x, y, 1};
        else macro_forge_stop();
    } else if (s_state == MF_STATE_PLAYING) {
        if (b & 0xFFFFu) macro_forge_stop();
        else {
            if (!wait_frames && pos < active.count) {
                held = active.events[pos++];
                wait_frames = held.frame_delta ? held.frame_delta : 1;
            }
            if (wait_frames) { --wait_frames; inject = 1; }
            else macro_forge_stop();
        }
    }
#ifndef NEXUS_HOST_SIM
    int irq = sceKernelCpuSuspendIntr();
#endif
    playback = held.buttons | ((uint32_t)held.lx << 16) | ((uint32_t)held.ly << 24);
    injecting = inject;
#ifndef NEXUS_HOST_SIM
    sceKernelCpuResumeIntr(irq);
#endif
}
void macro_forge_process(const unsigned int *raw, unsigned int *b, uint8_t *x, uint8_t *y) {
    if (!injecting || (*raw & 0xFFFFu)) return;
    *b = (*b & ~0xFFFFu) | (playback & 0xFFFFu);
    *x = playback >> 16;
    *y = playback >> 24;
}