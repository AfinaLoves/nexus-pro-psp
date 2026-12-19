#include "xmb_turbo.h"
#include "../../core/config.h"
#include "../oc_bus/oc_driver.h"
#include "../../ui/hud.h"
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspiofilemgr.h>
#include <pspsdk.h>
#include <systemctrl.h>
#include <string.h>

/* ============================================================================
 * XMB Turbo v2 Sub-Plugin (VSH-only, 100% RAM-only, zero flash0 writes)
 *
 * 1. Dynamic XMB Burst OC: boosts CPU/BUS to 510/255 MHz on any XMB navigation
 *    button, drops back to configured power mode after 2.5s idle.
 * 2. VSH Delay Trimmer: trims artificial 30..450ms XMB delays down to 10ms
 *    while actively navigating.
 * 3. Smart Scroll Guard (ICON1.PMF / SND0.AT3): while rapidly scrolling with
 *    D-Pad (within ~400ms of last directional press), skips opening heavy
 *    animated video icons (ICON1.PMF) and background game music (SND0.AT3) so
 *    static icons scroll at locked 60 FPS. The instant you stop (~400ms),
 *    video & music load normally on the selected game!
 * ============================================================================ */

typedef int (*FnDelay)(SceUInt delay);
typedef SceUID (*FnIoOpen)(const char *file, int flags, SceMode mode);

static FnDelay  s_orig_delay    = NULL;
static FnDelay  s_orig_delay_cb = NULL;
static FnIoOpen s_orig_io_open  = NULL;
static u32      s_addr_delay    = 0;
static u32      s_addr_delay_cb = 0;
static u32      s_addr_io_open  = 0;

static int s_is_vsh       = 0;
static int s_inited       = 0;
static volatile int s_burst_frames        = 0; /* 2.5s @ 60Hz for 510MHz + delay trim */
static volatile int s_scroll_guard_frames = 0; /* ~400ms @ 60Hz for ICON1.PMF / SND0.AT3 skip */
static int s_clock_boosted = 0;

static int ends_with_ci(const char *s, const char *suffix) {
    if (!s || !suffix) return 0;
    size_t ls = strlen(s);
    size_t lf = strlen(suffix);
    if (ls < lf) return 0;
    const char *p = s + (ls - lf);
    for (size_t i = 0; i < lf; i++) {
        char a = p[i], b = suffix[i];
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b) return 0;
    }
    return 1;
}

static int hook_vsh_delay(SceUInt delay) {
    if (s_is_vsh && s_burst_frames > 0 && nexus_module_enabled(NEXUS_MOD_XMB_TURBO)) {
        if (delay >= 30000u && delay <= 450000u) {
            delay = 10000u;
        }
    }
    return s_orig_delay ? s_orig_delay(delay) : 0;
}

static int hook_vsh_delay_cb(SceUInt delay) {
    if (s_is_vsh && s_burst_frames > 0 && nexus_module_enabled(NEXUS_MOD_XMB_TURBO)) {
        if (delay >= 30000u && delay <= 450000u) {
            delay = 10000u;
        }
    }
    return s_orig_delay_cb ? s_orig_delay_cb(delay) : 0;
}

static SceUID hook_vsh_io_open(const char *file, int flags, SceMode mode) {
    if (s_is_vsh && s_scroll_guard_frames > 0 && file && nexus_module_enabled(NEXUS_MOD_XMB_TURBO)) {
        /* Only block heavy animated preview assets during rapid scrolling; keep ICON0.PNG & PARAM.SFO! */
        if (ends_with_ci(file, "ICON1.PMF") || ends_with_ci(file, "SND0.AT3")) {
            return (SceUID)0x80010002; /* SCE_KERNEL_ERROR_ERRNO_ENOENT */
        }
    }
    return s_orig_io_open ? s_orig_io_open(file, flags, mode) : (SceUID)-1;
}

void xmb_turbo_init(int is_vsh) {
    s_is_vsh = is_vsh ? 1 : 0;
    s_burst_frames = 0;
    s_scroll_guard_frames = 0;
    s_clock_boosted = 0;
    if (!s_is_vsh || s_inited) return;

    u32 k1 = pspSdkSetK1(0);
    s_addr_delay = sctrlHENFindFunction("sceThreadManager", "ThreadManForUser", 0xCEADEB47);
    if (s_addr_delay) {
        s_orig_delay = (FnDelay)s_addr_delay;
        sctrlHENPatchSyscall((void *)s_addr_delay, (void *)hook_vsh_delay);
    }
    s_addr_delay_cb = sctrlHENFindFunction("sceThreadManager", "ThreadManForUser", 0x68DA9E36);
    if (s_addr_delay_cb) {
        s_orig_delay_cb = (FnDelay)s_addr_delay_cb;
        sctrlHENPatchSyscall((void *)s_addr_delay_cb, (void *)hook_vsh_delay_cb);
    }
    s_addr_io_open = sctrlHENFindFunction("sceIOFileManager", "IoFileMgrForUser", 0x109F50BC);
    if (s_addr_io_open) {
        s_orig_io_open = (FnIoOpen)s_addr_io_open;
        sctrlHENPatchSyscall((void *)s_addr_io_open, (void *)hook_vsh_io_open);
    }
    pspSdkSetK1(k1);
    s_inited = 1;
}

void xmb_turbo_shutdown(void) {
    if (!s_inited) return;
    s_burst_frames = 0;
    s_scroll_guard_frames = 0;
    u32 k1 = pspSdkSetK1(0);
    if (s_addr_delay && s_orig_delay) {
        sctrlHENPatchSyscall((void *)hook_vsh_delay, (void *)s_orig_delay);
        s_addr_delay = 0;
    }
    if (s_addr_delay_cb && s_orig_delay_cb) {
        sctrlHENPatchSyscall((void *)hook_vsh_delay_cb, (void *)s_orig_delay_cb);
        s_addr_delay_cb = 0;
    }
    if (s_addr_io_open && s_orig_io_open) {
        sctrlHENPatchSyscall((void *)hook_vsh_io_open, (void *)s_orig_io_open);
        s_addr_io_open = 0;
    }
    pspSdkSetK1(k1);
    s_inited = 0;
}

void xmb_turbo_on_input(uint32_t buttons) {
    if (!s_is_vsh || !nexus_module_enabled(NEXUS_MOD_XMB_TURBO)) return;
    const uint32_t dir_mask = PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT;
    const uint32_t nav_mask = dir_mask | PSP_CTRL_CROSS | PSP_CTRL_CIRCLE |
                              PSP_CTRL_TRIANGLE | PSP_CTRL_SQUARE |
                              PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER;
    if (buttons & dir_mask) {
        s_scroll_guard_frames = 24; /* ~400ms guard while actively scrolling */
    }
    if (buttons & nav_mask) {
        s_burst_frames = 150; /* 2.5 seconds @ 60Hz */
    }
}

void xmb_turbo_tick(int overlay_open) {
    if (!s_is_vsh) return;

    if (!nexus_module_enabled(NEXUS_MOD_XMB_TURBO) || overlay_open) {
        if (s_clock_boosted) {
            s_clock_boosted = 0;
            nexus_apply_power_mode(nexus_config_get()->power_mode);
        }
        s_burst_frames = 0;
        s_scroll_guard_frames = 0;
        return;
    }

    if (s_scroll_guard_frames > 0) {
        s_scroll_guard_frames--;
    }

    if (s_burst_frames > 0) {
        s_burst_frames--;
        if (!s_clock_boosted) {
            HudStats st;
            hud_get_stats(&st);
            int safe = (!nexus_config_get()->thermal_guard) ||
                       ((st.batt_temp == 0 || st.batt_temp < 46) && (st.batt_mv == 0 || st.batt_mv > 3550));
            if (safe && oc_driver_is_hw_supported()) {
                if (oc_driver_set_clocks(510000U, 255000U, 516000U) == OC_OK) {
                    s_clock_boosted = 1;
                    hud_force_clocks(510, 255);
                }
            }
        }
    } else if (s_clock_boosted) {
        s_clock_boosted = 0;
        int pm = nexus_config_get()->power_mode;
        nexus_apply_power_mode(pm);
        hud_sample_clocks();
    }
}

int xmb_turbo_is_bursting(void) {
    return (s_is_vsh && s_burst_frames > 0 && nexus_module_enabled(NEXUS_MOD_XMB_TURBO));
}
