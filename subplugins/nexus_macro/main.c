#include "../client.h"
#include <pspctrl.h>
#include "macro.h"

_Static_assert(sizeof(MfSlot) == 2 + MF_EVENTS_PER_SLOT * MF_EVENT_SIZE, "macro ABI");

static MacroEngine s_mf;
static volatile int s_run = 1;
static volatile int s_loop = 0;
static SceUID s_thid = -1;

static void macro_path(char *out, unsigned cap) {
    const char *st = nx_runtime2 ? nx_runtime2->get_storage() : "ms0:";
    snprintf(out, cap, "%s/seplugins/nexus_macros.bin", st);
}

static int flush_slot(void) {
    if (!s_mf.dirty) return 1;
    char path[64];
    macro_path(path, sizeof(path));
    int fd = sceIoOpen(path, PSP_O_CREAT | PSP_O_RDWR, 0777);
    if (fd < 0) return 0;
    int off = s_mf.slot * (int)sizeof(s_mf.active);
    int size = 2 + (int)s_mf.active.count * (int)sizeof(MfEvent);
    int ok = sceIoLseek(fd, off, PSP_SEEK_SET) == off && sceIoWrite(fd, &s_mf.active, size) == size;
    if (sceIoClose(fd) < 0) ok = 0;
    if (ok) s_mf.dirty = 0;
    return ok;
}

static void load_slot(int slot) {
    s_mf.slot = slot;
    s_mf.active.count = 0;
    char path[64];
    macro_path(path, sizeof(path));
    int fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return;
    int off = slot * (int)sizeof(s_mf.active);
    if (sceIoLseek(fd, off, PSP_SEEK_SET) == off) {
        int n = sceIoRead(fd, &s_mf.active, sizeof(s_mf.active));
        if (n < 2 || s_mf.active.count > MF_EVENTS_PER_SLOT ||
            n < (int)(2 + s_mf.active.count * sizeof(MfEvent))) s_mf.active.count = 0;
    }
    sceIoClose(fd);
}

static void on_ctrl_filter(unsigned *buttons, uint8_t *lx, uint8_t *ly, int vsh_or_paused) {
    if (vsh_or_paused || !s_mf.injecting || (*buttons & 0xFFFFu)) return;
    uint32_t pb = s_mf.playback;
    *buttons = (*buttons & ~0xFFFFu) | (pb & 0xFFFFu);
    *lx = (uint8_t)(pb >> 16);
    *ly = (uint8_t)(pb >> 24);
}

static int worker_th(SceSize args, void *argp) {
    (void)args; (void)argp;
    int wait_release = 0;
    unsigned retry = 0;
    u32 prev_btn = 0;
    while (s_run) {
        if (nx_paused()) {
            wait_release = 1;
            prev_btn = 0;
            sceKernelDelayThread(33333);
            continue;
        }
        if (retry) --retry;
        else if (s_mf.dirty && s_mf.state == MF_STATE_IDLE && !flush_slot()) retry = 60;
        SceCtrlData pad;
        memset(&pad, 0, sizeof(pad));
        u32 k1 = pspSdkSetK1(0);
        int rc = sceCtrlPeekBufferPositive(&pad, 1);
        pspSdkSetK1(k1);
        if (rc > 0) {
            u32 cur = pad.Buttons;
            u32 pressed = cur & ~prev_btn;
            prev_btn = cur;

            /* Live in-game hotkeys (no menu needed):
             * L+R+TRIANGLE = Start/Stop recording into current slot
             * L+R+SQUARE   = Start/Stop looped playback of current slot */
            if ((cur & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) == (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) {
                if (pressed & PSP_CTRL_TRIANGLE) {
                    s_loop = 0;
                    if (s_mf.state == MF_STATE_RECORDING) {
                        mf_stop(&s_mf);
                        nx_toast("MACRO", "Saved!", 0xFF55FF55u);
                    } else {
                        mf_start_record(&s_mf, s_mf.slot);
                        wait_release = 1;
                        nx_toast("MACRO REC", "Recording... [L+R+TRI stop]", 0xFF5555FFu);
                    }
                    sceKernelDelayThread(16666);
                    continue;
                }
                if (pressed & PSP_CTRL_SQUARE) {
                    if (s_mf.state == MF_STATE_PLAYING) {
                        s_loop = 0;
                        mf_stop(&s_mf);
                        nx_toast("MACRO", "Playback stopped", 0xFF00FFFFu);
                    } else {
                        mf_start_play(&s_mf, s_mf.slot);
                        if (s_mf.state == MF_STATE_PLAYING) {
                            s_loop = 1;
                            wait_release = 1;
                            nx_toast("MACRO LOOP", "Playing... [L+R+SQ stop]", 0xFF55FF55u);
                        } else {
                            nx_toast("MACRO", "Slot empty", 0xFF5555FFu);
                        }
                    }
                    sceKernelDelayThread(16666);
                    continue;
                }
            }

            if (s_mf.state != MF_STATE_IDLE) {
                if (!wait_release || !(cur & 0xFFFFu)) {
                    wait_release = 0;
                    int irq = sceKernelCpuSuspendIntr();
                    mf_tick_sample(&s_mf, cur, pad.Lx, pad.Ly);
                    if (s_loop && s_mf.state == MF_STATE_IDLE && s_mf.active.count > 0) {
                        mf_start_play(&s_mf, s_mf.slot);
                    }
                    sceKernelCpuResumeIntr(irq);
                }
            }
        }
        sceKernelDelayThread(16666);
    }
    return 0;
}

static const char *state_name(int lang) {
    switch (s_mf.state) {
    case MF_STATE_RECORDING: return NX_TEXT(lang, "REC", "ЗАП", "録音");
    case MF_STATE_PLAYING:   return NX_TEXT(lang, "PLAY", "ИГРА", "再生");
    default:                 return "IDLE";
    }
}

static int panel_action(int row, int action, int lang, char *l, unsigned z, char *v, unsigned m) {
    if (row == 0) {
        if ((action == NX_PANEL_PREV || action == NX_PANEL_NEXT) && s_mf.state == MF_STATE_IDLE) {
            int next = (s_mf.slot + MF_SLOT_COUNT + (action == NX_PANEL_PREV ? -1 : 1)) % MF_SLOT_COUNT;
            if (flush_slot()) load_slot(next);
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Macro Slot", "Слот макро", "スロット"));
        snprintf(v, m, "S%d (%u ev)", s_mf.slot + 1, (unsigned)s_mf.active.count);
    } else if (row == 1) {
        if (action == NX_PANEL_APPLY) {
            if (s_mf.state == MF_STATE_RECORDING) {
                mf_stop(&s_mf);
                nx_toast("MACRO", NX_TEXT(lang, "Recording stopped", "Запись стоп", "停止"), 0xFF00FFFFu);
            } else {
                mf_start_record(&s_mf, s_mf.slot);
                nx_toast("MACRO REC", NX_TEXT(lang, "Close menu to record", "Закройте меню", "メニューを閉じて録音"), 0xFF5555FFu);
            }
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Record / Stop", "Запись / Стоп", "録音 / 停止"));
        snprintf(v, m, "%s [X]", state_name(lang));
    } else if (row == 2) {
        if (action == NX_PANEL_APPLY) {
            mf_start_play(&s_mf, s_mf.slot);
            nx_toast("MACRO PLAY",
                s_mf.state == MF_STATE_PLAYING ? NX_TEXT(lang, "Close menu to play", "Закройте меню", "再生準備")
                                               : NX_TEXT(lang, "Slot empty", "Слот пуст", "空"),
                0xFF55FF55u);
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Play Macro", "Запустить", "再生"));
        snprintf(v, m, "[X]");
    } else {
        if (action == NX_PANEL_APPLY) {
            mf_clear_slot(&s_mf, s_mf.slot);
            flush_slot();
            nx_toast("MACRO", NX_TEXT(lang, "Slot cleared", "Очищено", "消去"), 0xFF00FFFFu);
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Clear Slot", "Очистить слот", "消去"));
        snprintf(v, m, "[X]");
    }
    return 0;
}

static int plugin_start(void) {
    if (!nx_runtime2) return -1;
    memset(&s_mf, 0, sizeof(s_mf));
    load_slot(0);
    if (nx_set_ctrl_filter(on_ctrl_filter) < 0) return -1;
    s_run = 1;
    s_thid = sceKernelCreateThread("nexus_macro_th", worker_th, 0x34, 0x1800, 0, NULL);
    if (s_thid < 0) { nx_set_ctrl_filter(NULL); return s_thid; }
    if (sceKernelStartThread(s_thid, 0, NULL) < 0) {
        sceKernelDeleteThread(s_thid);
        s_thid = -1;
        nx_set_ctrl_filter(NULL);
        return -1;
    }
    return 0;
}

static int plugin_stop(void) {
    mf_stop(&s_mf);
    s_run = 0;
    if (s_thid >= 0) {
        SceUInt to = 500000;
        if (sceKernelWaitThreadEnd(s_thid, &to) < 0) return -1;
        sceKernelDeleteThread(s_thid);
        s_thid = -1;
    }
    nx_set_ctrl_filter(NULL);
    flush_slot();
    return 0;
}

NX_PLUGIN("NexusMacro", "Macro Forge", 4, NX_GAME)
