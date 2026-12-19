#include "fps_unlock.h"
#include "frame_pace_guard.h"
#include "fps_db_patch.h"
#include "hot_reload.h"
#include "config.h"
#include "oc_driver.h"
#include "hud.h"
#include "renderer.h"
#include "i18n/i18n.h"
#include "bridge_internal.h"
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspsdk.h>
#include <pspsysmem_kernel.h>
#include <pspiofilemgr.h>
#ifndef NEXUS_HOST_SIM
#include <systemctrl.h>
#endif
#include <stdio.h>
#include <string.h>

extern volatile u32 g_dbg_fb_ok;

static FramePaceGuard s_pace;
static FpsDbPatchSet  s_db;
static int            s_db_toasted;
static int s_delta_verified;
static volatile FpsUnlockMode s_mode = FPS_MODE_OFF;
static int      s_is_game = 0;
static int      s_hooks_installed = 0;
static volatile int s_hooks_pending = 0;
static char     s_game_id[16] = "NONE";
/* Smart FPS Unlock v2 state (VOL13 sec.3.3): frame schedule, zero allocs.
 * s_cap2_us: frame period in us (0 = no cap). Written only from menu thread. */
static volatile FpsCap2Mode    s_cap2 = FPS_CAP2_OFF;
static volatile uint32_t       s_cap2_us = 0;
static volatile FpsGameProfile s_profile = FPS_PROFILE_DELTA;
static volatile int            s_render_thid = -1;
static volatile int            s_wait_thid = -1;
static int                     s_cand_thid = -1;
static uint32_t                s_cand_last_us = 0;
static uint8_t                 s_cand_hits = 0;

typedef int (*FnWaitMulti)(int cycle);
typedef int (*FnWaitSingle)(void);
typedef unsigned int (*FnGetVcount)(void);
typedef int (*FnDelayThread)(SceUInt delay);
typedef SceGameInfo *(*FnGetGameInfo)(void);

static FnWaitMulti   real_WaitMulti         = NULL;
static FnWaitMulti   real_WaitMultiCB       = NULL;
static FnWaitSingle  real_WaitSingle        = NULL;
static FnWaitSingle  real_WaitSingleCB      = NULL;
static FnWaitSingle  real_WaitVblank        = NULL;
static FnWaitSingle  real_WaitVblankCB      = NULL;
static FnGetVcount   real_GetVcount         = NULL;
static FnDelayThread real_DelayThreadCB     = NULL;

/* Keep native waits in fixed-step, timer and rhythm games. */
static int profile_is_protected(void) {
    return (s_profile == FPS_PROFILE_FIXED ||
            s_profile == FPS_PROFILE_RHYTHM ||
            s_profile == FPS_PROFILE_TIMER) ? 1 : 0;
}

static int is_vblank_uncap_active(void) {
    if (!s_is_game || g_dbg_fb_ok < 120u || s_pace.tripped ||
        !nexus_module_enabled(NEXUS_MOD_FPS) || profile_is_protected()) return 0;
    FpsUnlockMode mode = s_mode;
    /* When an exact per-game DB patch is active in AUTO mode, don't stack VBlank uncap on top */
    if (mode == FPS_MODE_AUTO && s_db.applied_any) return 0;
    /* Universal AUTO 60: safely attempt guarded VBlank/delay uncap on any non-protected game;
     * FramePaceGuard hard-trips back to native timing if a fixed-step game speeds up 2x. */
    return mode == FPS_MODE_VBLANK || mode == FPS_MODE_VCOUNT || mode == FPS_MODE_AUTO;
}

void fps_unlock_note_render_thread(int thid) {
    if (thid > 0) s_render_thid = thid;
}

/* Caller holds the short IRQ lock already used for the cap schedule. */
void fps_unlock_present(uint32_t now) {
    frame_pace_guard(&s_pace, now, is_vblank_uncap_active());
}

int fps_unlock_guarded(void) {
    int irq = sceKernelCpuSuspendIntr();
    int tripped = s_pace.tripped;
    sceKernelCpuResumeIntr(irq);
    return tripped;
}

#ifndef NEXUS_HOST_SIM
static int guarded_wait(int cycle, FnWaitMulti fn) {
    if (fn && cycle >= 2 && hot_reload_enter()) {
        int irq = sceKernelCpuSuspendIntr();
        if (is_vblank_uncap_active()) cycle = pace_wait(&s_pace, cycle);
        sceKernelCpuResumeIntr(irq);
        hot_reload_leave();
    }
    return fn ? fn(cycle) : 0;
}

static int hook_WaitMulti(int cycle) { return guarded_wait(cycle, real_WaitMulti); }
static int hook_WaitMultiCB(int cycle) { return guarded_wait(cycle, real_WaitMultiCB); }

/* Must be called under Allegrex IRQ lock.
 * Only VBlank hooks (allow_promote=1) may promote a sibling frame thread after
 * proving >=4 consecutive frame-paced waits (~14..38ms); DelayThread only reads. */
static int is_game_frame_thread_locked(int tid, int allow_promote) {
    if (tid <= 0) return 0;
    if (s_render_thid > 0 && tid == s_render_thid) return 1;
    if (s_wait_thid > 0 && tid == s_wait_thid) return 1;
    if (allow_promote && s_wait_thid <= 0 && s_render_thid > 0) {
        uint32_t now = sceKernelGetSystemTimeLow();
        if (tid == s_cand_thid) {
            uint32_t dt = now - s_cand_last_us;
            if (dt >= 14000u && dt <= 38000u) {
                if (++s_cand_hits >= 4u) {
                    s_wait_thid = tid;
                    return 1;
                }
            } else if (dt > 60000u) {
                s_cand_hits = 0;
            }
        } else {
            s_cand_thid = tid;
            s_cand_hits = 1;
        }
        s_cand_last_us = now;
    }
    return 0;
}

static int guarded_wait_single(FnWaitSingle fn) {
    int do_wait = 1;
    if (fn && s_render_thid > 0 && hot_reload_enter()) {
        int tid = (int)sceKernelGetThreadId();
        int irq = sceKernelCpuSuspendIntr();
        if (is_game_frame_thread_locked(tid, 1) && is_vblank_uncap_active()) {
            do_wait = pace_wait_single(&s_pace);
        }
        sceKernelCpuResumeIntr(irq);
        hot_reload_leave();
    }
    return (do_wait && fn) ? fn() : 0;
}

static int hook_WaitSingle(void)   { return guarded_wait_single(real_WaitSingle); }
static int hook_WaitSingleCB(void) { return guarded_wait_single(real_WaitSingleCB); }
static int hook_WaitVblank(void)   { return guarded_wait_single(real_WaitVblank); }
static int hook_WaitVblankCB(void) { return guarded_wait_single(real_WaitVblankCB); }

static int hook_DelayThreadCB(SceUInt delay) {
    if (real_DelayThreadCB && delay >= 29000u && delay <= 36000u &&
        s_render_thid > 0 && hot_reload_enter()) {
        int tid = (int)sceKernelGetThreadId();
        int irq = sceKernelCpuSuspendIntr();
        if (is_game_frame_thread_locked(tid, 0)) {
            delay = pace_delay_us(&s_pace, delay, is_vblank_uncap_active());
        }
        sceKernelCpuResumeIntr(irq);
        hot_reload_leave();
    }
    return real_DelayThreadCB ? real_DelayThreadCB(delay) : 0;
}

static unsigned int hook_GetVcount(void) {
    unsigned int vc = real_GetVcount ? real_GetVcount() : 0u;
    int entered = hot_reload_enter();
    int irq = sceKernelCpuSuspendIntr();
    int enabled = entered && s_mode == FPS_MODE_VCOUNT && is_vblank_uncap_active();
    vc = pace_vcount(&s_pace, vc, enabled);
    sceKernelCpuResumeIntr(irq);
    if (entered) hot_reload_leave();
    return vc;
}
#endif

static void normalize_game_id(const char *src, char *dst, int cap) {
    int j = 0;
    for (int i = 0; src && src[i] && j < cap - 1 && j < 9; ++i) {
        char c = src[i];
        if (c == '-' || c == ' ' || c == '\r' || c == '\n') continue;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            dst[j++] = c;
        }
    }
    dst[j] = '\0';
}

static void detect_game_id(void) {
    s_game_id[0] = '\0';
#ifndef NEXUS_HOST_SIM
    FnGetGameInfo fn_gi = (FnGetGameInfo)sctrlHENFindFunction("sceSystemMemoryManager", "SysMemForKernel", 0xEF29061C);
    if (fn_gi) {
        SceGameInfo *gi = fn_gi();
        if (gi && gi->title_id[0]) {
            normalize_game_id(gi->title_id, s_game_id, sizeof(s_game_id));
        }
    }
#endif
    if (strlen(s_game_id) < 9) {
        SceUID fd = sceIoOpen("disc0:/UMD_DATA.BIN", PSP_O_RDONLY, 0);
        if (fd >= 0) {
            char tmp[16];
            memset(tmp, 0, sizeof(tmp));
            int n = sceIoRead(fd, tmp, 10);
            sceIoClose(fd);
            if (n >= 9) {
                normalize_game_id(tmp, s_game_id, sizeof(s_game_id));
            }
        }
    }
    if (strlen(s_game_id) < 4) {
        strcpy(s_game_id, "UNKNOWN");
    }
}

/* Load timing metadata (_M, _C) and verified conditional CWCheat 60 FPS records (_L). */
static void load_timing_profile(const char *gid) {
    memset(&s_db, 0, sizeof(s_db));
    s_db_toasted = 0;
    if (!gid || strlen(gid) != 9) return;
    SceUID fd = sceIoOpen(nexus_storage()[0] == 'e' ?
        "ef0:/seplugins/nexus_fps.db" : NEXUS_FPS_DB_PATH, PSP_O_RDONLY, 0);
    if (fd < 0) return;
    char chunk[512], line[96];
    int pos = 0, selected = 0, overflow = 0;
    for (;;) {
        int n = sceIoRead(fd, chunk, sizeof(chunk));
        if (n < 0) break;
        if (!n) chunk[0] = '\n'; /* parse an unterminated final record */
        for (int i = 0; i < (n ? n : 1); ++i) {
            char c = chunk[i];
            if (c == '\r') continue;
            if (c != '\n') {
                if (pos < (int)sizeof(line) - 1) line[pos++] = c;
                else overflow = 1;
                continue;
            }
            line[pos] = 0;
            pos = 0;
            if (overflow) { overflow = 0; selected = 0; continue; }
            if (!strncmp(line, "_S ", 3)) {
                if (selected) goto done;
                char id[16];
                normalize_game_id(line + 3, id, sizeof(id));
                selected = !strcmp(id, gid);
            } else if (selected && !strncmp(line, "_M ", 3)) {
                const char *p = line + 3;
                while (*p == ' ' || *p == '\t') ++p;
                s_delta_verified = !strcmp(p, "DELTA");
                if (s_delta_verified) s_profile = FPS_PROFILE_DELTA;
                else if (!strncmp(p, "RHYTHM", 6)) s_profile = FPS_PROFILE_RHYTHM;
                else if (!strncmp(p, "TIMER", 5)) s_profile = FPS_PROFILE_TIMER;
                else s_profile = FPS_PROFILE_FIXED;
            } else if (selected && !strncmp(line, "_C ", 3)) {
                const char *p = line + 3;
                while (*p == ' ' || *p == '\t') ++p;
                if (!strcmp(p, "30")) fps_unlock_set_cap2(FPS_CAP2_30);
                else if (!strcmp(p, "40")) fps_unlock_set_cap2(FPS_CAP2_40);
                else if (!strcmp(p, "45")) fps_unlock_set_cap2(FPS_CAP2_45);
                else if (!strcmp(p, "60")) fps_unlock_set_cap2(FPS_CAP2_60);
                else if (!strcmp(p, "0")) fps_unlock_set_cap2(FPS_CAP2_OFF);
            } else if (selected && !strncmp(line, "_L ", 3)) {
                (void)fps_db_add_line(&s_db, line + 3);
            }
        }
        if (!n) break;
    }
done:
    sceIoClose(fd);
}

static const char *profiles_path(void) {
    return nexus_storage()[0] == 'e' ? "ef0:/seplugins/nexus_profiles.cfg" : NEXUS_PROFILES_PATH;
}

int fps_unlock_load_game_profile(void) {
    if (!s_is_game || strlen(s_game_id) < 4) return -1;
    u32 k1 = pspSdkSetK1(0);
    SceUID fd = sceIoOpen(profiles_path(), PSP_O_RDONLY, 0);
    if (fd < 0) { pspSdkSetK1(k1); return -1; }
    char buf[1024];
    int n = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    pspSdkSetK1(k1);
    if (n <= 0) return -1;
    buf[n] = '\0';

    char *p = buf;
    while (*p) {
        char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') ++eol;
        char saved = *eol;
        *eol = '\0';
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = '\0';
            if (strcmp(p, s_game_id) == 0) {
                int m = eq[1] - '0';
                if (m >= 0 && m < FPS_MODE_COUNT) return m;
            }
        }
        p = saved ? eol + 1 : eol;
        while (*p == '\r' || *p == '\n') ++p;
    }
    return -1;
}

int fps_unlock_save_game_profile(FpsUnlockMode mode) {
    if (!s_is_game || strlen(s_game_id) < 4 || (unsigned)mode >= FPS_MODE_COUNT) return -1;
    u32 k1 = pspSdkSetK1(0);
    char inbuf[1024];
    char outbuf[1152];
    int in_len = 0, out_len = 0, updated = 0;

    SceUID fd = sceIoOpen(profiles_path(), PSP_O_RDONLY, 0);
    if (fd >= 0) {
        in_len = sceIoRead(fd, inbuf, sizeof(inbuf));
        sceIoClose(fd);
        if (in_len < 0 || (size_t)in_len >= sizeof(inbuf)) goto failed;
    }
    inbuf[in_len] = '\0';

    char *p = inbuf;
    while (*p) {
        char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') ++eol;
        char saved = *eol;
        *eol = '\0';
        char *eq = strchr(p, '=');
        int n = 0;
        size_t left = sizeof(outbuf) - (size_t)out_len;
        if (eq && (size_t)(eq - p) == strlen(s_game_id) && strncmp(p, s_game_id, strlen(s_game_id)) == 0) {
            n = snprintf(outbuf + out_len, left, "%s=%d\r\n", s_game_id, (int)mode);
            updated = 1;
        } else if (*p) {
            n = snprintf(outbuf + out_len, left, "%s\r\n", p);
        }
        if (n < 0 || (size_t)n >= left) goto failed;
        out_len += n;
        p = saved ? eol + 1 : eol;
        while (*p == '\r' || *p == '\n') ++p;
    }
    if (!updated) {
        size_t left = sizeof(outbuf) - (size_t)out_len;
        int n = snprintf(outbuf + out_len, left, "%s=%d\r\n", s_game_id, (int)mode);
        if (n < 0 || (size_t)n >= left) goto failed;
        out_len += n;
    }

    fd = sceIoOpen(profiles_path(), PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    int ok = 0;
    if (fd >= 0) {
        ok = (sceIoWrite(fd, outbuf, out_len) == out_len);
        sceIoClose(fd);
    }
    pspSdkSetK1(k1);
    return ok ? 0 : -1;
failed:
    pspSdkSetK1(k1);
    return -1;
}

#ifndef NEXUS_HOST_SIM
static void *find_disp_fn(u32 nid) {
    u32 a = sctrlHENFindFunction("sceDisplay_Service", "sceDisplay", nid);
    if (!a) a = sctrlHENFindFunction("sceDisplay_driver", "sceDisplay_driver", nid);
    return (void *)(uintptr_t)a;
}
#endif

int fps_unlock_init(int is_game) {
    s_mode = FPS_MODE_OFF;
    s_is_game = is_game;
    memset(&s_pace, 0, sizeof(s_pace));
    s_delta_verified = 0;
    s_cap2 = FPS_CAP2_OFF;
    s_cap2_us = 0;
    s_profile = FPS_PROFILE_DELTA;
    s_render_thid = -1;
    s_wait_thid = -1;
    s_cand_thid = -1;
    s_cand_hits = 0;
    s_cand_last_us = 0;

    if (!is_game) {
        strcpy(s_game_id, "VSH");
        return 0;
    }

    u32 k1 = pspSdkSetK1(0);
    detect_game_id();
    load_timing_profile(s_game_id);
    pspSdkSetK1(k1);
    return 0;
}

#ifndef NEXUS_HOST_SIM
#ifndef NEXUS_HOST_SIM
static void db_cache_flush(void *ptr, uint32_t len) {
    uintptr_t a = (uintptr_t)ptr & ~(uintptr_t)63u;
    uintptr_t end = ((uintptr_t)ptr + len + 63u) & ~(uintptr_t)63u;
    unsigned int sz = (unsigned int)(end - a);
    sceKernelDcacheWritebackRange((void *)a, sz);
    sceKernelIcacheInvalidateRange((void *)a, sz);
}

static uint32_t db_user_ram_size(void) {
    OcDriverStatus ds;
    if (oc_driver_get_status(&ds) == OC_OK && ds.psp_model > 0) {
        return 0x03800000u; /* 0x08800000..0x0C000000 (PSP-2000/3000/Go 64MB) */
    }
    return 0x01800000u; /* 0x08800000..0x0A000000 (PSP-1000 32MB safe cap) */
}
#endif

static void ensure_vblank_hooks(void) {
    if (!s_is_game || s_hooks_installed) return;
    u32 k1 = pspSdkSetK1(0);
    void *p;
    if ((p = find_disp_fn(0x40F1469C))) { real_WaitMulti         = (FnWaitMulti)p;   sctrlHENPatchSyscall(p, (void *)hook_WaitMulti); }
    if ((p = find_disp_fn(0x77ED8B3A))) { real_WaitMultiCB       = (FnWaitMulti)p;   sctrlHENPatchSyscall(p, (void *)hook_WaitMultiCB); }
    if ((p = find_disp_fn(0x984C27E7))) { real_WaitSingle        = (FnWaitSingle)p;  sctrlHENPatchSyscall(p, (void *)hook_WaitSingle); }
    if ((p = find_disp_fn(0x46F186C3))) { real_WaitSingleCB      = (FnWaitSingle)p;  sctrlHENPatchSyscall(p, (void *)hook_WaitSingleCB); }
    if ((p = find_disp_fn(0x36CDFADE))) { real_WaitVblank        = (FnWaitSingle)p;  sctrlHENPatchSyscall(p, (void *)hook_WaitVblank); }
    if ((p = find_disp_fn(0x8EB9EC49))) { real_WaitVblankCB      = (FnWaitSingle)p;  sctrlHENPatchSyscall(p, (void *)hook_WaitVblankCB); }
    if ((p = find_disp_fn(0x9C6EAAD7))) { real_GetVcount         = (FnGetVcount)p;   sctrlHENPatchSyscall(p, (void *)hook_GetVcount); }
    if ((p = (void *)(uintptr_t)sctrlHENFindFunction("sceThreadManager", "ThreadManForUser", 0x68DA9E36))) {
        real_DelayThreadCB = (FnDelayThread)p;
        sctrlHENPatchSyscall(p, (void *)hook_DelayThreadCB);
    }
    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    s_hooks_installed = 1;
    s_hooks_pending = 0;
    pspSdkSetK1(k1);
}

void fps_unlock_shutdown(void) {
    s_mode = FPS_MODE_OFF;
    s_hooks_pending = 0;
#ifndef NEXUS_HOST_SIM
    if (s_db.saved_count > 0) {
        u32 k1 = pspSdkSetK1(0);
        fps_db_restore(&s_db, (uint8_t *)(uintptr_t)0x08800000u, db_user_ram_size(), db_cache_flush);
        pspSdkSetK1(k1);
    }
#endif
    if (!s_hooks_installed) return;
    u32 k1 = pspSdkSetK1(0);
    if (real_WaitMulti)         sctrlHENPatchSyscall((void *)hook_WaitMulti,         (void *)real_WaitMulti);
    if (real_WaitMultiCB)       sctrlHENPatchSyscall((void *)hook_WaitMultiCB,       (void *)real_WaitMultiCB);
    if (real_WaitSingle)        sctrlHENPatchSyscall((void *)hook_WaitSingle,        (void *)real_WaitSingle);
    if (real_WaitSingleCB)      sctrlHENPatchSyscall((void *)hook_WaitSingleCB,      (void *)real_WaitSingleCB);
    if (real_WaitVblank)        sctrlHENPatchSyscall((void *)hook_WaitVblank,        (void *)real_WaitVblank);
    if (real_WaitVblankCB)      sctrlHENPatchSyscall((void *)hook_WaitVblankCB,      (void *)real_WaitVblankCB);
    if (real_GetVcount)         sctrlHENPatchSyscall((void *)hook_GetVcount,         (void *)real_GetVcount);
    if (real_DelayThreadCB)     sctrlHENPatchSyscall((void *)hook_DelayThreadCB,     (void *)real_DelayThreadCB);
    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    s_hooks_installed = 0;
    pspSdkSetK1(k1);
}
#else
/* Host sim harness: no systemctrl_kernel lib - hooks are no-ops,
 * real sceDisplay* symbols come from libpspdisplay at link time. */
static void ensure_vblank_hooks(void) { }
void fps_unlock_shutdown(void) { s_mode = FPS_MODE_OFF; }
#endif

void fps_unlock_flush_hooks(void) {
    if (s_hooks_pending && !s_hooks_installed) ensure_vblank_hooks();
}

void fps_unlock_tick(void) {
    int irq = sceKernelCpuSuspendIntr();
    int notify = s_pace.notify;
    s_pace.notify = 0;
    sceKernelCpuResumeIntr(irq);
    if (notify)
        hud_trigger_custom_toast("FRAME PACE",
            NX_TEXT(i18n_get_language(), "Native timing restored", "Возврат к норме", "もとの そくど に もどす"),
            2200, COLOR_YELLOW);
#ifndef NEXUS_HOST_SIM
    if (s_is_game && g_dbg_fb_ok >= 120u && s_db.op_count > 0) {
        int want_db = nexus_module_enabled(NEXUS_MOD_FPS) &&
                      (s_mode == FPS_MODE_AUTO || s_mode == FPS_MODE_VBLANK || s_mode == FPS_MODE_VCOUNT);
        uint32_t ram_sz = db_user_ram_size();
        if (want_db) {
            u32 k1 = pspSdkSetK1(0);
            int w = fps_db_apply(&s_db, (uint8_t *)(uintptr_t)0x08800000u, ram_sz, db_cache_flush);
            pspSdkSetK1(k1);
            if (w > 0 && !s_db_toasted) {
                s_db_toasted = 1;
                hud_trigger_custom_toast("60 FPS PATCH", s_game_id, 2400, COLOR_GREEN);
            }
        } else if (s_db.saved_count > 0) {
            u32 k1 = pspSdkSetK1(0);
            fps_db_restore(&s_db, (uint8_t *)(uintptr_t)0x08800000u, ram_sz, db_cache_flush);
            pspSdkSetK1(k1);
            s_db_toasted = 0;
        }
    }
#endif
}

int fps_unlock_set_mode(FpsUnlockMode mode) {
    if ((unsigned)mode >= FPS_MODE_COUNT) return -1;
    if (mode == FPS_MODE_VBLANK || mode == FPS_MODE_VCOUNT || mode == FPS_MODE_AUTO) {
        extern int nexus_worker_paused(void);
        if (nexus_worker_paused()) s_hooks_pending = 1;
        else ensure_vblank_hooks();
    }
    int irq = sceKernelCpuSuspendIntr();
    if (s_mode != mode) {
        /* Only an explicit mode change re-arms a tripped guard. */
        s_pace.tripped = s_pace.hard_tripped = s_pace.notify = s_pace.have_time = s_pace.have_vc = 0;
        s_pace.wait_frames = 0;
        s_pace.vblank_done = 0;
        s_pace.delay_cut = 0;
        s_pace.recover_frames = 0;
        s_wait_thid = -1;
        s_cand_thid = -1;
        s_cand_hits = 0;
        s_mode = mode;
    }
    sceKernelCpuResumeIntr(irq);
    return 0;
}

/* ---- Smart FPS Unlock v2 API ---- */

static uint32_t cap2_period_us(FpsCap2Mode cap) {
    switch (cap) {
        case FPS_CAP2_30: return 33333u;
        case FPS_CAP2_40: return 25000u;
        case FPS_CAP2_45: return 22222u;
        case FPS_CAP2_60: return 16667u;
        default:          return 0u;
    }
}

int fps_unlock_set_cap2(FpsCap2Mode cap) {
    if ((unsigned)cap >= FPS_CAP2_COUNT) return -1;
    s_cap2 = cap;
    s_cap2_us = cap2_period_us(cap);
    return 0;
}

FpsCap2Mode fps_unlock_get_cap2(void) { return s_cap2; }

uint32_t fps_present_period(uint32_t fallback) {
    if (s_mode == FPS_MODE_LOCK30) return 33333;
    return s_cap2_us ? s_cap2_us : fallback;
}
const char *fps_unlock_cap2_name(FpsCap2Mode cap) {
    switch (cap) {
        case FPS_CAP2_30: return "30 FPS";
        case FPS_CAP2_40: return "40 FPS";
        case FPS_CAP2_45: return "45 FPS";
        case FPS_CAP2_60: return "60 FPS";
        default:          return "OFF";
    }
}

FpsGameProfile fps_unlock_get_profile(void) { return s_profile; }

const char *fps_unlock_profile_name(FpsGameProfile p) {
    switch (p) {
        case FPS_PROFILE_FIXED:  return "FIXED";
        case FPS_PROFILE_TIMER:  return "TIMER";
        case FPS_PROFILE_RHYTHM: return "RHYTHM";
        default:                 return "DELTA";
    }
}

FpsUnlockMode fps_unlock_get_mode(void) { return s_mode; }

const char *fps_unlock_mode_name(FpsUnlockMode mode) {
    switch (mode) {
        case FPS_MODE_AUTO:   return "AUTO 60";
        case FPS_MODE_VBLANK: return "VBLANK 60";
        case FPS_MODE_VCOUNT: return "VBLANK+VC";
        case FPS_MODE_LOCK30: return "LOCK 30";
        default:              return "OFF";
    }
}

const char *fps_unlock_get_game_id(void) { return s_game_id; }
