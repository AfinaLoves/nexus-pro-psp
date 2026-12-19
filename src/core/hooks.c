#include "hooks.h"
#include "runtime.h"
#include "fps_unlock.h"
#include "hot_reload.h"
#include "config.h"
#include "../ui/menu.h"
#include "../ui/bgm_drawer.h"
#include "../ui/hud.h"
#include "../ui/renderer.h"
#include "../plugins/brightness/brightness.h"
#include "../plugins/input_pro/input_pro.h"
#include "../plugins/osd_pro/osd_pro.h"
#include "../plugins/screenshot/screenshot_pro.h"
#include "../plugins/gallery/gallery_pro.h"

#include <pspkernel.h>
#include <pspinit.h>
#include <pspdisplay.h>
#include <pspdisplay_kernel.h>
#include <pspctrl.h>
#include <pspsdk.h>
#include <systemctrl.h>
#include <string.h>

typedef struct {
    u32 TimeStamp;
    u32 Buttons;
    u8  Lx;
    u8  Ly;
    u8  Rsrv[6];
    u32 pressure_and_tilt[8];
} NexusCtrlData2;
_Static_assert(sizeof(NexusCtrlData2) == 48, "Ctrl2 ABI");

volatile u32 g_dbg_disp_calls = 0;
volatile u32 g_dbg_fb_ok = 0;
volatile u32 g_dbg_ctrl_calls = 0;
u32 g_dbg_addr_fb = 0, g_dbg_addr_rd = 0, g_dbg_addr_pk = 0;

static volatile int g_overlay_active = NEXUS_OVERLAY_CLOSED;
static u32 g_hotkey_combo = NEXUS_HOTKEY_DEFAULT;
static NexusFrameBufferInfo g_fb_info;
static NexusRenderCallback g_render_callback = NULL;

static SceUID g_display_sema = -1;
static volatile int g_initialized = 0;
static int g_is_vsh_mode = 0;
static u32 g_last_cap_us;
static u32 s_prev_buttons = 0;
static int s_combo_latched = 0;
static int s_screen_combo_latched = 0;
static int s_shot_combo_latched = 0;
#define NEXUS_SHOT_COMBO (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_START)
static int s_reassert_off_frames = 0;
/* EDRAM contention fix (VOL02): when menu is closed and HUD is OFF, the
 * per-frame render callback must NOT touch uncached VRAM at all - long AT3+
 * DMA streams (XMB SND0.AT3, Project DIVA) keep the EDRAM bus to themselves. */
static volatile int s_hud_off = 0;
void nexus_set_hud_off(int off) { s_hud_off = off ? 1 : 0; }
int  nexus_hud_off(void) { return s_hud_off; }
static int s_xmb_analog_applied = 0; /* one-shot: XMB analog sampling mode */
static int s_hold_eco_active = 0;
#define NEXUS_SCREEN_OFF_COMBO (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_SCREEN | PSP_CTRL_VOLDOWN)
#define NEXUS_SCREEN_ON_COMBO  (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_SCREEN | PSP_CTRL_VOLUP)
#define NEXUS_BGM_COMBO        (PSP_CTRL_NOTE | PSP_CTRL_SELECT)
static int s_bgm_combo_latched = 0;

/* Syscall patch table for clean init & shutdown */
typedef struct {
    u32   nid;
    void *hook;
    void *orig;
    u32   addr;
} CtrlPatch;

static int (*real_sceDisplaySetFrameBuf)(void *topaddr, int bufferwidth, int pixelformat, int sync) = NULL;
static int (*real_sceDisplaySetFrameBuf_drv)(void *topaddr, int bufferwidth, int pixelformat, int sync) = NULL;
typedef u32 (*FnCtrlSetIntercept)(u32 buttons, u32 mode);
static FnCtrlSetIntercept g_fn_set_intercept = NULL;
#define NEXUS_INTERCEPT_MASK 0x0001FFFFu /* D-pad, X/O/Sq/Tri, L/R, Start/Select (leaves VOL/SCREEN free!) */

static void apply_intercept(int enable) {
    if (!g_fn_set_intercept) return;
    u32 k1 = pspSdkSetK1(0);
    g_fn_set_intercept(NEXUS_INTERCEPT_MASK, enable ? 1u : 0u);
    pspSdkSetK1(k1);
}
static u32 g_addr_set_frame_buf = 0;
static u32 g_addr_set_frame_buf_drv = 0;
static int hook_sceDisplaySetFrameBuf_drv(void *topaddr, int bufferwidth, int pixelformat, int sync);

static int hook_rd_pos(SceCtrlData *p, int n);
static int hook_pk_pos(SceCtrlData *p, int n);
static int hook_rd_neg(SceCtrlData *p, int n);
static int hook_pk_neg(SceCtrlData *p, int n);
static int hook_rd_pos2(u32 port, void *p, int n);
static int hook_pk_pos2(u32 port, void *p, int n);
static int hook_rd_neg2(u32 port, void *p, int n);
static int hook_pk_neg2(u32 port, void *p, int n);
static int hook_pk_latch(SceCtrlLatch *l);
static int hook_rd_latch(SceCtrlLatch *l);

enum {
    IDX_RD_POS = 0, IDX_PK_POS, IDX_RD_NEG, IDX_PK_NEG,
    IDX_RD_POS2, IDX_PK_POS2, IDX_RD_NEG2, IDX_PK_NEG2,
    IDX_PK_LATCH, IDX_RD_LATCH, CTRL_PATCH_COUNT
};

static CtrlPatch g_ctrl_patches[CTRL_PATCH_COUNT] = {
    { 0x1F803938, hook_rd_pos,   NULL, 0 },
    { 0x3A622550, hook_pk_pos,   NULL, 0 },
    { 0x60B81F86, hook_rd_neg,   NULL, 0 },
    { 0xC152080A, hook_pk_neg,   NULL, 0 },
    { 0x1098030B, hook_rd_pos2,  NULL, 0 },
    { 0x5A36B1C2, hook_pk_pos2,  NULL, 0 },
    { 0x7C3675AB, hook_rd_neg2,  NULL, 0 },
    { 0x239A6BA7, hook_pk_neg2,  NULL, 0 },
    { 0xB1D0E5CD, hook_pk_latch, NULL, 0 },
    { 0x0B588501, hook_rd_latch, NULL, 0 },
};

#define PASS_SYS_BTNS (PSP_CTRL_VOLUP | PSP_CTRL_VOLDOWN | PSP_CTRL_SCREEN)

static int is_cfw_systemctrl_available(void) {
    if (sceKernelFindModuleByName("SystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("sceSystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("PRO_SystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("ME_SystemControl") != NULL) return 1;
    if (sceKernelFindModuleByName("ARK_SystemControl") != NULL) return 1;
    return 0;
}

int nexus_hooks_init(void) {
    if (g_initialized) return 0;
    memset(&g_fb_info, 0, sizeof(g_fb_info));
    g_fb_info.bufferwidth = 512;
    g_fb_info.pixelformat = PSP_DISPLAY_PIXEL_FORMAT_8888;
    s_prev_buttons = 0;
    s_combo_latched = 0;
    g_overlay_active = NEXUS_OVERLAY_CLOSED;
    g_display_sema = sceKernelCreateSema("NexusDispSema", 0, 1, 1, NULL);
    if (g_display_sema < 0) return -1;

    if (is_cfw_systemctrl_available()) {
        g_addr_set_frame_buf = sctrlHENFindFunction("sceDisplay_Service", "sceDisplay", 0x289D82FE);
        g_addr_set_frame_buf_drv = sctrlHENFindFunction("sceDisplay_driver", "sceDisplay_driver", 0x289D82FE);
        if (!g_addr_set_frame_buf && g_addr_set_frame_buf_drv) {
            g_addr_set_frame_buf = g_addr_set_frame_buf_drv;
            g_addr_set_frame_buf_drv = 0;
        } else if (g_addr_set_frame_buf_drv == g_addr_set_frame_buf) {
            g_addr_set_frame_buf_drv = 0;
        }
        if (g_addr_set_frame_buf) {
            real_sceDisplaySetFrameBuf = (int (*)(void *, int, int, int))g_addr_set_frame_buf;
            sctrlHENPatchSyscall((void *)g_addr_set_frame_buf, (void *)hook_sceDisplaySetFrameBuf);
        }
        if (g_addr_set_frame_buf_drv) {
            real_sceDisplaySetFrameBuf_drv = (int (*)(void *, int, int, int))g_addr_set_frame_buf_drv;
            sctrlHENPatchSyscall((void *)g_addr_set_frame_buf_drv, (void *)hook_sceDisplaySetFrameBuf_drv);
        }

        for (int i = 0; i < CTRL_PATCH_COUNT; i++) {
            u32 a = sctrlHENFindFunction("sceController_Service", "sceCtrl", g_ctrl_patches[i].nid);
            if (a) {
                g_ctrl_patches[i].addr = a;
                g_ctrl_patches[i].orig = (void *)a;
                sctrlHENPatchSyscall((void *)a, g_ctrl_patches[i].hook);
            }
        }
        sceKernelDcacheWritebackInvalidateAll();
        sceKernelIcacheInvalidateAll();
    }

    if (!g_addr_set_frame_buf) {
        g_initialized = 1;
        nexus_hooks_shutdown();
        return -1;
    }
    g_fn_set_intercept = (FnCtrlSetIntercept)sctrlHENFindFunction("sceController_Service", "sceCtrl_driver", 0xF8346777);
    if (!g_fn_set_intercept)
        g_fn_set_intercept = (FnCtrlSetIntercept)sctrlHENFindFunction("sceController_Service", "sceCtrl_driver", 0x7CA723DC);
    if (!g_fn_set_intercept)
        g_fn_set_intercept = (FnCtrlSetIntercept)sctrlHENFindFunction("sceCtrl_driver", "sceCtrl_driver", 0xF8346777);
    if (!g_fn_set_intercept)
        g_fn_set_intercept = (FnCtrlSetIntercept)sctrlHENFindFunction("sceCtrl_driver", "sceCtrl_driver", 0x7CA723DC);
    if (!g_fn_set_intercept)
        g_fn_set_intercept = (FnCtrlSetIntercept)sctrlHENFindFunction("sceController_Service", "sceCtrl", 0xA497B150);

    g_dbg_addr_fb = g_addr_set_frame_buf;
    g_dbg_addr_rd = g_ctrl_patches[IDX_RD_POS].addr;
    g_dbg_addr_pk = g_ctrl_patches[IDX_PK_POS].addr;
    int api = sceKernelInitApitype();
    g_is_vsh_mode = (sceKernelFindModuleByName("vsh_module") != NULL || (api >= 0x200 && api < 0x300));
    input_pro_set_vsh(g_is_vsh_mode);
    g_last_cap_us = 0;
    __asm__ volatile("sync" ::: "memory");
    g_initialized = 1;
    return 0;
}

int nexus_hooks_shutdown(void) {
    if (!g_initialized) return 0;
    SceUID sema = g_display_sema;
    if (sema >= 0) {
        SceUInt timeout = 500000;
        if (sceKernelWaitSema(sema, 1, &timeout) < 0) return 1;
    }
    g_initialized = 0;
    g_render_callback = NULL;
    __asm__ volatile("sync" ::: "memory");
    apply_intercept(0);
    if (is_cfw_systemctrl_available()) {
        if (g_addr_set_frame_buf && real_sceDisplaySetFrameBuf)
            sctrlHENPatchSyscall((void *)hook_sceDisplaySetFrameBuf, (void *)real_sceDisplaySetFrameBuf);
        if (g_addr_set_frame_buf_drv && real_sceDisplaySetFrameBuf_drv)
            sctrlHENPatchSyscall((void *)hook_sceDisplaySetFrameBuf_drv, (void *)real_sceDisplaySetFrameBuf_drv);
        for (int i = 0; i < CTRL_PATCH_COUNT; i++) {
            if (g_ctrl_patches[i].addr && g_ctrl_patches[i].orig) {
                sctrlHENPatchSyscall(g_ctrl_patches[i].hook, g_ctrl_patches[i].orig);
            }
            g_ctrl_patches[i].addr = 0;
            /* Preserve the original target for calls already dispatched. */
        }
        g_addr_set_frame_buf = 0;
        g_addr_set_frame_buf_drv = 0;
        sceKernelDcacheWritebackInvalidateAll();
        sceKernelIcacheInvalidateAll();
    }
    g_display_sema = -1;
    if (sema >= 0) {
        sceKernelDeleteSema(sema);
    }
    g_overlay_active = NEXUS_OVERLAY_CLOSED;
    s_prev_buttons = 0;
    s_combo_latched = 0;
    return 0;
}

int nexus_display_lock(void) {
    SceUID sema = g_display_sema;
    if (!g_initialized || sema < 0) return 0;
    SceUInt to = 2000;
    return (sceKernelWaitSema(sema, 1, &to) >= 0) ? 1 : 0;
}

void nexus_display_unlock(void) {
    SceUID sema = g_display_sema;
    if (sema >= 0) {
        sceKernelSignalSema(sema, 1);
    }
}

int  nexus_is_overlay_active(void) { return g_overlay_active; }
void nexus_set_overlay_active(int active) {
    if (active) {
        bgm_drawer_close();
        gallery_close();
    }
    g_overlay_active = active ? NEXUS_OVERLAY_OPEN : NEXUS_OVERLAY_CLOSED;
    apply_intercept(g_overlay_active || bgm_drawer_is_open() || gallery_is_open());
}
void nexus_toggle_overlay(void) { nexus_set_overlay_active(!g_overlay_active); }
void nexus_set_hotkey_combo(u32 combo) { g_hotkey_combo = combo; }
u32  nexus_get_hotkey_combo(void) { return g_hotkey_combo; }
void nexus_set_render_callback(NexusRenderCallback cb) { g_render_callback = cb; }

/* Instant 60Hz input poller run on nexus_worker_thread — NEVER drops or delays L+R+SELECT! */
void nexus_poll_input(void) {
    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));

    u32 k1 = pspSdkSetK1(0);

    /* XMB analog stick: in VSH Sony keeps the controller in DIGITAL mode,
       so the analog stick is dead. Switch to ANALOG exactly once, and ONLY
       in VSH with the INPUT module enabled and xmb_stick turned on.
       Never touch this in games! */
    if (g_is_vsh_mode && nexus_module_enabled(NEXUS_MOD_INPUT) &&
        input_pro_get_xmb_stick() && !s_xmb_analog_applied) {
        sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
        s_xmb_analog_applied = 1;
    } else if (!g_is_vsh_mode && s_xmb_analog_applied) {
        /* Left VSH (game boot): restore Sony DIGITAL mode so games are untouched */
        sceCtrlSetSamplingMode(PSP_CTRL_MODE_DIGITAL);
        s_xmb_analog_applied = 0;
    }

    int rc = sceCtrlPeekBufferPositive(&pad, 1);
    pspSdkSetK1(k1);
    if (rc <= 0) return;

    u32 cur = pad.Buttons;
    u32 pressed = cur & (~s_prev_buttons);
    u32 released = (~cur) & s_prev_buttons;
    s_prev_buttons = cur;

    /* Re-assert screen off briefly after L+R+SCREEN+- so impose.prx key-up cannot re-light LCD */
    if (s_reassert_off_frames > 0) {
        s_reassert_off_frames--;
        if (brightness_is_screen_off() && (s_reassert_off_frames == 0 || s_reassert_off_frames == 7)) {
            u32 bk1 = pspSdkSetK1(0);
            sceDisplaySetBrightness(0, 0);
            pspSdkSetK1(bk1);
        }
    }

    /* Smart HOLD+ Eco: physical HOLD switch turns screen OFF + drops to ECO power, restores on release! */
    if (nexus_module_enabled(NEXUS_MOD_HOLD_PLUS)) {
        int hold_now = ((cur & PSP_CTRL_HOLD) != 0u);
        if (hold_now && !s_hold_eco_active) {
            s_hold_eco_active = 1;
            brightness_set_screen_off(1);
            nexus_apply_physical_power_mode(NEXUS_POWER_ECO);
            return;
        } else if (!hold_now && s_hold_eco_active) {
            s_hold_eco_active = 0;
            brightness_set_screen_off(0);
            nexus_apply_power_mode(nexus_config_get()->power_mode);
        }
    } else if (s_hold_eco_active) {
        s_hold_eco_active = 0;
        brightness_set_screen_off(0);
        nexus_apply_power_mode(nexus_config_get()->power_mode);
    }

    /* Instant L+R+SCREEN+- (Screen OFF) and L+R+SCREEN++ (Screen ON) */
    if (nexus_module_enabled(NEXUS_MOD_BRIGHTNESS)) {
        if ((cur & NEXUS_SCREEN_OFF_COMBO) == NEXUS_SCREEN_OFF_COMBO) {
            if (!s_screen_combo_latched) {
                brightness_set_screen_off(1);
                s_reassert_off_frames = 18; /* ~300ms guard against impose.prx */
                s_screen_combo_latched = 1;
            }
            return;
        }
        if ((cur & NEXUS_SCREEN_ON_COMBO) == NEXUS_SCREEN_ON_COMBO) {
            if (!s_screen_combo_latched) {
                s_reassert_off_frames = 0;
                brightness_set_screen_off(0);
                s_screen_combo_latched = 1;
            }
            return;
        }
    }
    s_screen_combo_latched = 0;

    /* Quick BGM live translucent side drawer toggle: NOTE + SELECT (no game pause!) */
    if ((cur & g_hotkey_combo) != g_hotkey_combo && (cur & NEXUS_BGM_COMBO) == NEXUS_BGM_COMBO) {
        if (!s_bgm_combo_latched) {
            s_bgm_combo_latched = 1;
            if (g_overlay_active == NEXUS_OVERLAY_OPEN) {
                nexus_set_overlay_active(0);
                nexus_menu_mark_dirty();
            } else if (bgm_drawer_is_registered()) {
                bgm_drawer_toggle();
                apply_intercept(bgm_drawer_is_open());
            } else if (nexus_menu_open_panel("nexus_bgm") == 0) {
                nexus_set_overlay_active(1);
                nexus_menu_mark_dirty();
            }
        }
        return;
    }
    s_bgm_combo_latched = 0;

    /* Instant L+R+SELECT edge trigger (16ms response, zero holding needed!) */
    if ((cur & g_hotkey_combo) == g_hotkey_combo) {
        if (!s_combo_latched) {
            nexus_toggle_overlay();
            nexus_menu_mark_dirty();
            s_combo_latched = 1;
        }
        return;
    }
    s_combo_latched = 0;

    /* Instant L+R+START edge trigger: screenshot (zero disk I/O in hook!) */
    if (nexus_module_enabled(NEXUS_MOD_SCREENSHOT) &&
        g_overlay_active == NEXUS_OVERLAY_CLOSED &&
        (cur & NEXUS_SHOT_COMBO) == NEXUS_SHOT_COMBO) {
        if (!s_shot_combo_latched) {
            screenshot_pro_request();
            s_shot_combo_latched = 1;
        }
        return;
    }
    if ((cur & PSP_CTRL_START) != PSP_CTRL_START) s_shot_combo_latched = 0;

    /* Delegate VOL+/- (30 steps) and Brightness (11 steps) to osd_pro */
    osd_pro_poll_input(cur, pressed, released, pad.Lx, pad.Ly);

    /* Quick in-game HUD cycle: L + R + NOTE (zero disk I/O, instant) */
    if (nexus_module_enabled(NEXUS_MOD_HUD) &&
        g_overlay_active == NEXUS_OVERLAY_CLOSED &&
        (cur & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) == (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER) &&
        (pressed & PSP_CTRL_NOTE)) {
        int next = ((int)hud_get_mode() + 1) % HUD_MODE_COUNT;
        hud_set_mode((HudMode)next);
        nexus_config_get()->hud_mode = next;
        hud_trigger_custom_toast("HUD STYLE", hud_mode_name(next), 1200, COLOR_CYAN);
        return;
    }

    if (g_overlay_active == NEXUS_OVERLAY_CLOSED && gallery_is_open()) {
        if (pressed) {
            if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_LTRIGGER))       gallery_prev();
            else if (pressed & (PSP_CTRL_RIGHT | PSP_CTRL_RTRIGGER)) gallery_next();
            else if (pressed & PSP_CTRL_TRIANGLE)                    gallery_delete_current();
            else if (pressed & PSP_CTRL_CIRCLE) {
                gallery_close();
                apply_intercept(0);
            }
        }
        return;
    }

    if (g_overlay_active == NEXUS_OVERLAY_CLOSED && bgm_drawer_is_open()) {
        if (pressed) {
            bgm_drawer_handle_input(pressed, cur);
            if (!bgm_drawer_is_open()) apply_intercept(0);
        }
        return;
    }

    if (g_overlay_active == NEXUS_OVERLAY_OPEN) {
        input_pro_sample_menu_stick(pad.Lx, pad.Ly);
        if (pressed) {
            nexus_menu_handle_input(pressed, cur);
            nexus_menu_mark_dirty();
        }
    }
}

void *overlay_framebuffer(void *topaddr, int stride, int format) {
    if (!topaddr) return NULL;
    /* Strip KSEG0/KSEG1/uncached bits (0x04/0x44/0x84/0xA4 -> 0x04xxxxxx) so
     * RenderWare/GTA and driver-space callers are never rejected. */
    uintptr_t addr = (uintptr_t)topaddr & 0x1FFFFFFFu;
    if (addr < 0x04000000u || addr >= 0x04200000u || (addr & 15u) != 0 ||
        stride < SCREEN_WIDTH || stride > 1024 || (stride & (stride - 1)) != 0 ||
        (unsigned int)format > PSP_DISPLAY_PIXEL_FORMAT_8888) {
        return NULL;
    }
    unsigned bytes = format == PSP_DISPLAY_PIXEL_FORMAT_8888 ? 4 : 2;
    if (addr + ((SCREEN_HEIGHT - 1) * stride + SCREEN_WIDTH) * bytes > 0x04200000u) return NULL;
    return (void *)(addr | 0x40000000u);
}

static int hook_set_framebuf_common(void *topaddr, int bufferwidth, int pixelformat, int sync,
                                    int (*orig_fn)(void *, int, int, int)) {
    if (!hot_reload_enter())
        return orig_fn ? orig_fn(topaddr, bufferwidth, pixelformat, sync) : -1;
    u32 k1 = pspSdkSetK1(0);
    g_dbg_disp_calls++;
    void *fb = overlay_framebuffer(topaddr, bufferwidth, pixelformat);
    if (fb && g_initialized && !g_overlay_active) g_dbg_fb_ok++;
    SceUID sema = g_display_sema;
    if ((unsigned)sync <= 1 && topaddr && g_initialized && sema >= 0 && sceKernelPollSema(sema, 1) >= 0) {
        g_fb_info.frame_count++;
        hud_notify_vblank();
        if (!g_overlay_active) nx_runtime_present();
        /* While overlay is open, background threads are paused and worker renders directly. */
        if (g_render_callback && g_initialized && !g_overlay_active && fb && !s_hud_off) {
            g_render_callback(fb, bufferwidth, pixelformat);
        }
        sceKernelSignalSema(sema, 1);
    }
    pspSdkSetK1(k1);
    hot_reload_leave();
    int rc = orig_fn ? orig_fn(topaddr, bufferwidth, pixelformat, sync) : -1;

    /* Custom Smooth FPS Cap (20/30/40/45/50/60) — strictly in GAME, never in VSH or while paused */
    if (rc >= 0 && topaddr && g_initialized && !g_is_vsh_mode && !g_overlay_active &&
        nexus_module_enabled(NEXUS_MOD_FPS) && hot_reload_enter()) {
        u32 period = fps_present_period(nexus_fps_cap_us(nexus_config_get()->fps_cap));
        fps_unlock_note_render_thread((int)sceKernelGetThreadId());
        int irq = sceKernelCpuSuspendIntr();
        u32 now = sceKernelGetSystemTimeLow();
        fps_unlock_present(now);
        int remaining = period && g_last_cap_us ? (int)(g_last_cap_us + period - now) : 0;
        if (remaining > (int)period) remaining = period;
        if (remaining < 0) remaining = 0;
        g_last_cap_us = period ? now + remaining : 0;
        sceKernelCpuResumeIntr(irq);
        hot_reload_leave();
        if (remaining) sceKernelDelayThread(remaining);
    }
    return rc;
}

int hook_sceDisplaySetFrameBuf(void *topaddr, int bufferwidth, int pixelformat, int sync) {
    return hook_set_framebuf_common(topaddr, bufferwidth, pixelformat, sync, real_sceDisplaySetFrameBuf);
}

static int hook_sceDisplaySetFrameBuf_drv(void *topaddr, int bufferwidth, int pixelformat, int sync) {
    return hook_set_framebuf_common(topaddr, bufferwidth, pixelformat, sync, real_sceDisplaySetFrameBuf_drv);
}

/* --- All 10 sceCtrl hooks: mask ALL buttons from VSH/GAME while overlay is open! --- */
static void mask_batch(void *buf, int n, int negative, int extended) {
    if (!g_initialized || !buf || n <= 0 || n > 64) return;
    unsigned stride = extended ? sizeof(NexusCtrlData2) : sizeof(SceCtrlData);
    uintptr_t paddr = (uintptr_t)buf & 0x1FFFFFFFu;
    if (paddr < 0x08000000u || paddr + (unsigned)n * stride > 0x0C000000u) return;
    int open = g_overlay_active || bgm_drawer_is_open() || gallery_is_open();
    for (int i = 0; i < n; ++i) {
        SceCtrlData p;
        u8 *dst = (u8 *)buf + i * stride;
        memcpy(&p, dst, sizeof(p));
        unsigned int b = negative ? ~p.Buttons : p.Buttons;
        if (open) {
            b &= PASS_SYS_BTNS;
            p.Lx = p.Ly = 128;
        } else {
            nx_runtime_ctrl(&b,&p.Lx,&p.Ly);
            if ((b & g_hotkey_combo) == g_hotkey_combo) b &= ~g_hotkey_combo;
            if ((b & NEXUS_SCREEN_OFF_COMBO) == NEXUS_SCREEN_OFF_COMBO) b &= ~NEXUS_SCREEN_OFF_COMBO;
            if ((b & NEXUS_SCREEN_ON_COMBO) == NEXUS_SCREEN_ON_COMBO) b &= ~NEXUS_SCREEN_ON_COMBO;
            if ((b & NEXUS_SHOT_COMBO) == NEXUS_SHOT_COMBO) b &= ~NEXUS_SHOT_COMBO;
            if (osd_pro_should_mask_stick()) p.Lx = p.Ly = 128;
            int irq = sceKernelCpuSuspendIntr();
            if (nexus_module_enabled(NEXUS_MOD_INPUT))
                input_pro_process_raw(&b, &p.Lx, &p.Ly, 0);
            sceKernelCpuResumeIntr(irq);
            nx_runtime_ctrl_filter(&b, &p.Lx, &p.Ly, g_is_vsh_mode || open);
        }
        p.Buttons = negative ? ~b : b;
        memcpy(dst, &p, sizeof(p));
    }
}

static void mask_latch(SceCtrlLatch *l) {
    if (!l || !g_initialized) return;
    if (g_overlay_active == NEXUS_OVERLAY_OPEN || bgm_drawer_is_open() || gallery_is_open()) {
        l->uiMake    &= PASS_SYS_BTNS;
        l->uiBreak   &= PASS_SYS_BTNS;
        l->uiPress   &= PASS_SYS_BTNS;
        l->uiRelease &= PASS_SYS_BTNS;
    } else {
        if ((l->uiMake  & g_hotkey_combo) == g_hotkey_combo) l->uiMake  &= ~g_hotkey_combo;
        if ((l->uiPress & g_hotkey_combo) == g_hotkey_combo) l->uiPress &= ~g_hotkey_combo;
    }
}

static int hook_rd_pos(SceCtrlData *p, int n) {
    int (*fn)(SceCtrlData *, int) = (int (*)(SceCtrlData *, int))g_ctrl_patches[IDX_RD_POS].orig;
    int r = fn ? fn(p, n) : 0;
    if (r > 0 && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); g_dbg_ctrl_calls++; mask_batch(p, r, 0, 0); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_pk_pos(SceCtrlData *p, int n) {
    int (*fn)(SceCtrlData *, int) = (int (*)(SceCtrlData *, int))g_ctrl_patches[IDX_PK_POS].orig;
    int r = fn ? fn(p, n) : 0;
    if (r > 0 && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); g_dbg_ctrl_calls++; mask_batch(p, r, 0, 0); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_rd_neg(SceCtrlData *p, int n) {
    int (*fn)(SceCtrlData *, int) = (int (*)(SceCtrlData *, int))g_ctrl_patches[IDX_RD_NEG].orig;
    int r = fn ? fn(p, n) : 0;
    if (r > 0 && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_batch(p, r, 1, 0); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_pk_neg(SceCtrlData *p, int n) {
    int (*fn)(SceCtrlData *, int) = (int (*)(SceCtrlData *, int))g_ctrl_patches[IDX_PK_NEG].orig;
    int r = fn ? fn(p, n) : 0;
    if (r > 0 && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_batch(p, r, 1, 0); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_rd_pos2(u32 port, void *p, int n) {
    int (*fn)(u32, void *, int) = (int (*)(u32, void *, int))g_ctrl_patches[IDX_RD_POS2].orig;
    int r = fn ? fn(port, p, n) : 0;
    if (r > 0 && p && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_batch(p, r, 0, 1); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_pk_pos2(u32 port, void *p, int n) {
    int (*fn)(u32, void *, int) = (int (*)(u32, void *, int))g_ctrl_patches[IDX_PK_POS2].orig;
    int r = fn ? fn(port, p, n) : 0;
    if (r > 0 && p && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_batch(p, r, 0, 1); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_rd_neg2(u32 port, void *p, int n) {
    int (*fn)(u32, void *, int) = (int (*)(u32, void *, int))g_ctrl_patches[IDX_RD_NEG2].orig;
    int r = fn ? fn(port, p, n) : 0;
    if (r > 0 && p && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_batch(p, r, 1, 1); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_pk_neg2(u32 port, void *p, int n) {
    int (*fn)(u32, void *, int) = (int (*)(u32, void *, int))g_ctrl_patches[IDX_PK_NEG2].orig;
    int r = fn ? fn(port, p, n) : 0;
    if (r > 0 && p && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_batch(p, r, 1, 1); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_pk_latch(SceCtrlLatch *l) {
    int (*fn)(SceCtrlLatch *) = (int (*)(SceCtrlLatch *))g_ctrl_patches[IDX_PK_LATCH].orig;
    int r = fn ? fn(l) : 0;
    if (r >= 0 && l && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_latch(l); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}

static int hook_rd_latch(SceCtrlLatch *l) {
    int (*fn)(SceCtrlLatch *) = (int (*)(SceCtrlLatch *))g_ctrl_patches[IDX_RD_LATCH].orig;
    int r = fn ? fn(l) : 0;
    if (r >= 0 && l && hot_reload_enter()) { u32 k1 = pspSdkSetK1(0); mask_latch(l); pspSdkSetK1(k1); hot_reload_leave(); }
    return r;
}
