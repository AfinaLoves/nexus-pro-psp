#include <pspkernel.h>
#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspsdk.h>
#include <systemctrl.h>
#include <pspinit.h>
#include <stdio.h>
#include <string.h>

#include "hooks.h"
#include "ram_budget.h"
#include "bridge_internal.h"
#include "runtime.h"
#include "mod_loader.h"
#include "i18n/i18n.h"
#include "config.h"
#include "profiles.h"
#include "../ui/hud.h"
#include "../ui/menu.h"
#include "../ui/bgm_drawer.h"
#include "../ui/renderer.h"
#include "../plugins/oc_bus/oc_driver.h"
#include "../plugins/brightness/brightness.h"
#include "../plugins/hot_reload/hot_reload.h"
#include "../plugins/fps_unlock/fps_unlock.h"
#include "../plugins/auto_tuner/auto_tuner.h"
#include "../plugins/input_pro/input_pro.h"
#include "../plugins/screenshot/screenshot_pro.h"
#include "../plugins/gallery/gallery_pro.h"
#include "../plugins/graphs/graphs.h"
#include "../plugins/osd_pro/osd_pro.h"
#include "../plugins/playtime/playtime.h"
#include "../plugins/night_rider/night_rider.h"

PSP_MODULE_INFO("ProjectNexusCore", PSP_MODULE_KERNEL | PSP_MODULE_NO_STOP, 4, 0);

extern void nexus_poll_input(void);

static SceUID g_main_thid = -1;
static volatile int g_running = 1;
static volatile int s_shutdown_done = 0;

static int is_vsh_session(void) {
    int api = sceKernelInitApitype();
    return (sceKernelFindModuleByName("vsh_module") != NULL || (api >= 0x200 && api < 0x300));
}

static int s_published_ui = 0;
static int s_reading_ui = -1;
static int s_cached_is_vsh = 0;

static volatile NexusExtRenderFn s_ext_render_cb;
static int s_render_owner = -1;
static const char *s_storage = "ms0:";

const char *nexus_storage(void) { return s_storage; }

int nexus_callback_owner(const void *addr) {
    if (!addr) return -1;
    unsigned pc = (unsigned)(uintptr_t)addr;
    SceModule *m = sceKernelFindModuleByAddress(pc);
    if (!m || !(m->attribute & PSP_MODULE_KERNEL) || pc - m->text_addr >= m->text_size)
        return -1;
    return m->modid;
}

__attribute__((noinline))
int nexus_ext_register_render(NexusExtRenderFn cb) {
    int owner = nexus_callback_owner(cb ? (const void *)cb : __builtin_return_address(0));
    if (owner < 0) return -1;
    int irq = sceKernelCpuSuspendIntr();
    if (!cb && owner != s_render_owner) {
        sceKernelCpuResumeIntr(irq);
        return 0;
    }
    if (!cb) owner = -1;
    s_render_owner = owner;
    s_ext_render_cb = cb;
    sceKernelCpuResumeIntr(irq);
    return 0;
}

int nexus_ext_get_abi_version(void) { return NEXUS_BRIDGE_ABI; }

int nexus_ext_get_hw_info(NexusHwInfo *info) {
    if (!info || info->size < sizeof(*info)) return -1;
    unsigned model = ram_budget_model();
    *info = (NexusHwInfo){ .size = sizeof(*info), .model = model,
        .ram_mb = model == 1 ? 32 : 64, .free_ram = ram_budget_free(),
        .low_ram = ram_budget_low(), .lang = nexus_config_get()->lang };
    snprintf(info->storage, sizeof(info->storage), "%s", nexus_storage());
    return 0;
}

__attribute__((noinline))
int nexus_ext_register_panel(const NexusPanel *panel) {
    if (panel && panel->size < sizeof(*panel)) return -1;
    const void *pc = panel ? (const void *)panel->callback : __builtin_return_address(0);
    return nexus_panel_set(nexus_callback_owner(pc), panel);
}

__attribute__((noinline))
int nexus_ext_register_bgm_drawer(const NexusBgmDrawer *drawer) {
    if (drawer && drawer->size < sizeof(*drawer)) return -1;
    const void *pc = drawer ? (const void *)drawer->get_state : __builtin_return_address(0);
    return bgm_drawer_register(nexus_callback_owner(pc), drawer);
}

/* Only invoked with the reload gate closed, after the last callback exits. */
void nexus_ext_forget_module(int modid) {
    nx_runtime_forget(modid);
    nexus_panel_set(modid, NULL);
    bgm_drawer_forget(modid);
    int irq = sceKernelCpuSuspendIntr();
    if (s_render_owner == modid) {
        s_ext_render_cb = NULL;
        s_render_owner = -1;
    }
    sceKernelCpuResumeIntr(irq);
}

static volatile unsigned toast_count;
unsigned nexus_toast_count(void) { return toast_count; }
void nexus_ext_toast(const char *title, const char *sub, unsigned int col) {
    if (title && sub) {
        ++toast_count;
        hud_trigger_custom_toast(title, sub, 1600, col ? col : COLOR_CYAN);
    }
}

int nexus_ext_is_vsh(void) {
    return s_cached_is_vsh;
}

/* --- Pause/resume of USER threads while menu is open --- */
#define MAX_PAUSED_THREADS 128
static SceUID s_paused_thids[MAX_PAUSED_THREADS];
static int    s_paused_count = 0;
static volatile int s_bg_paused;
int nexus_worker_paused(void) {
    return s_bg_paused && nexus_is_overlay_active();
}

static void pause_user_threads(void) {
    if (s_bg_paused) return;
    /* Wait briefly for any in-flight GE shader list before suspending user threads
     * so we never deadlock the GE hardware against a suspended render thread. */
    for (int w = 0; w < 50 && nx_runtime_shader_busy(); w++) {
        sceKernelDelayThread(1000);
    }
    if (!nexus_display_lock()) return;
    if (hot_reload_begin() < 0) { nexus_display_unlock(); return; }
    u32 k1 = pspSdkSetK1(0);
    SceUID thids[MAX_PAUSED_THREADS];
    int count = 0;
    s_paused_count = 0;
    if (sceKernelGetThreadmanIdList(SCE_KERNEL_TMID_Thread, thids, MAX_PAUSED_THREADS, &count) >= 0) {
        if (count > MAX_PAUSED_THREADS) count = MAX_PAUSED_THREADS;
        for (int i = 0; i < count; i++) {
            if (thids[i] == g_main_thid) continue;
            SceKernelThreadInfo info;
            memset(&info, 0, sizeof(info));
            info.size = sizeof(info);
            if (sceKernelReferThreadStatus(thids[i], &info) == 0) {
                /* Suspend ONLY active user-mode threads (skip already suspended/stopped/kernel threads) */
                if ((info.attr & PSP_THREAD_ATTR_USER) != 0 &&
                    !(info.status & (PSP_THREAD_SUSPEND | PSP_THREAD_STOPPED | PSP_THREAD_KILLED)) &&
                    s_paused_count < MAX_PAUSED_THREADS) {
                    if (sceKernelSuspendThread(thids[i]) >= 0) {
                        s_paused_thids[s_paused_count++] = thids[i];
                    }
                }
            }
        }
        s_bg_paused = 1;
    }
    pspSdkSetK1(k1);
    hot_reload_end();
    nexus_display_unlock();
}

static void resume_user_threads(void) {
    if (!s_bg_paused) return;
    u32 k1 = pspSdkSetK1(0);
    for (int i = 0; i < s_paused_count; i++) {
        sceKernelResumeThread(s_paused_thids[i]);
    }
    s_paused_count = 0;
    s_bg_paused = 0;
    pspSdkSetK1(k1);
}

typedef int (*FnGetFB)(void **topaddr, int *bufferwidth, int *pixelformat, int sync);
static FnGetFB s_fn_getfb = NULL;
static int     s_fn_getfb_tried = 0;

static void render_menu_direct_while_paused(int slot) {
    u32 k1 = pspSdkSetK1(0);
    if (!s_fn_getfb_tried) {
        s_fn_getfb = (FnGetFB)sctrlHENFindFunction("sceDisplay_Service", "sceDisplay", 0xEEDA2E54);
        if (!s_fn_getfb) {
            s_fn_getfb = (FnGetFB)sctrlHENFindFunction("sceDisplay_driver", "sceDisplay_driver", 0xEEDA2E54);
        }
        s_fn_getfb_tried = 1;
    }
    void *top = NULL;
    int bw = 512, pf = PSP_DISPLAY_PIXEL_FORMAT_8888;
    if (s_fn_getfb && sceDisplayWaitVblankStart() >= 0 && nexus_display_lock()) {
        if (!nx_runtime_shader_busy() && s_fn_getfb(&top, &bw, &pf, PSP_DISPLAY_SETBUF_IMMEDIATE) >= 0) {
            void *fb = overlay_framebuffer(top,bw,pf);
            if (fb) {
                renderer_set_framebuffer(fb,bw,pf);
                /* Overlay/VSH drawer is worker-only while paused. */
                nexus_display_unlock();
                if (gallery_is_open()) {
                    gallery_render();
                } else if (nexus_is_overlay_active()) {
                    dashboard_render(slot);
                    hud_render_toast(slot, 1);
                } else if (bgm_drawer_is_visible()) {
                    bgm_drawer_render(slot);
                }
                pspSdkSetK1(k1);
                return;
            }
        }
        nexus_display_unlock();
    }
    pspSdkSetK1(k1);
}

static void nexus_prepare_ui(void) {
    int irq = sceKernelCpuSuspendIntr();
    int slot = s_published_ui ^ 1;
    int busy = (slot == s_reading_ui);
    sceKernelCpuResumeIntr(irq);
    if (busy) return;

    hud_prepare_frame(slot);
    bgm_drawer_prepare(slot);
    if (nexus_is_overlay_active()) {
        dashboard_prepare(slot);
    }

    irq = sceKernelCpuSuspendIntr();
    s_published_ui = slot;
    sceKernelCpuResumeIntr(irq);
}

static void nexus_master_render(void *topaddr, int bufferwidth, int pixelformat) {
    if (!g_running || !topaddr || nx_runtime_shader_busy()) return;
    if (nexus_is_overlay_active()) return;
    NexusExtRenderFn ext = s_ext_render_cb;

    int irq = sceKernelCpuSuspendIntr();
    int slot = s_published_ui;
    s_reading_ui = slot;
    sceKernelCpuResumeIntr(irq);

    renderer_set_framebuffer(topaddr, bufferwidth, pixelformat);
    if (ext) ext(topaddr, bufferwidth, pixelformat, s_cached_is_vsh, 0);
    if (gallery_is_open()) {
        gallery_render();
    } else {
        hud_render_frame(slot);
        hud_render_toast(slot, 0);
        nx_runtime_shader_apply(topaddr, bufferwidth, pixelformat, 1);
        bgm_drawer_render(slot);
    }

    irq = sceKernelCpuSuspendIntr();
    s_reading_ui = -1;
    sceKernelCpuResumeIntr(irq);
}


static int nexus_worker_thread(SceSize args, void *argp) {
    for (int i=0; i<30 && g_running; ++i) sceKernelDelayThread(50000);
    if (!g_running) return 0;
    ram_budget_init();
    if (ram_budget_model() == 5) {
        SceIoStat st;
        int from_ms = args >= 4 && argp && !memcmp(argp, "ms0:", 4);
        int from_ef = args >= 4 && argp && !memcmp(argp, "ef0:", 4);
        if (!from_ms && (from_ef || sceIoGetstat("ef0:/seplugins/nexus_core.prx",&st) >= 0 ||
                         sceIoGetstat("ms0:/",&st) < 0))
            s_storage = "ef0:";
    }
    static const char *const dirs[] = {"/seplugins", "/seplugins/nexus_mods", "/PICTURE"};
    for (unsigned i=0; i<sizeof(dirs)/sizeof(dirs[0]); ++i) {
        char path[48];
        snprintf(path, sizeof(path), "%s%s", s_storage, dirs[i]);
        sceIoMkdir(path, 0777);
    }
    NexusConfig *cfg = nexus_config_get();
    nexus_config_load(cfg);
    i18n_set_language((NexusLanguage)cfg->lang);
    nexus_cal_load_passport();
    hud_init();
    int is_vsh = is_vsh_session();
    s_cached_is_vsh = is_vsh;
    if (!is_vsh) nx_runtime_init_game_audio(); /* idempotent fallback if module_start missed it */
    brightness_init();
    fps_unlock_init(!is_vsh);
    if (nexus_module_enabled(NEXUS_MOD_FPS)) {
        if (!is_vsh) fps_unlock_set_mode((FpsUnlockMode)cfg->fps_mode);
        /* Smart FPS Unlock v2: apply saved cap schedule (OFF/30/40/45/60) */
        if (!is_vsh && cfg->fps_cap2 >= 0 && cfg->fps_cap2 < FPS_CAP2_MENU_COUNT) {
            fps_unlock_set_cap2((FpsCap2Mode)cfg->fps_cap2);
        }
    }
    input_pro_init();
    input_pro_set_stick_mode(cfg->stick_mode);
    input_pro_set_swap_xo(cfg->swap_xo);
    input_pro_set_swap_dpad(cfg->swap_dpad);
    input_pro_set_xmb_stick(cfg->xmb_stick);
    input_pro_set_remap(cfg->remap_preset);
    nexus_menu_init();
    graphs_set_enabled(nexus_module_enabled(NEXUS_MOD_GRAPHS));
    osd_pro_init();
    hud_set_mode((HudMode)cfg->hud_mode);
    hud_set_brightness(brightness_get_step11());

    if (!sceKernelFindModuleByName("NexusCalibrator")) {
        (void)oc_driver_init();
    }
    nexus_cal_load_passport();
    if (is_vsh && nexus_cal_consume_autofinalized()) {
        int c_mhz = 444, b_mhz = 222, c_ok = 0;
        nexus_get_calibrated_max(&c_mhz, &b_mhz, &c_ok);
        char msg[48];
        snprintf(msg, sizeof(msg), "Safe Max: %d/%d MHz", c_mhz, b_mhz);
        hud_trigger_custom_toast("CALIBRATION DONE", msg, 4000, COLOR_GREEN);
    }
    auto_tuner_init(!is_vsh);
    if (cfg->power_mode != NEXUS_POWER_ECO) oc_driver_enforce_vsh_floor();
    playtime_init(is_vsh, fps_unlock_get_game_id());
    night_rider_init();
    if (cfg->night_rider) night_rider_set(1);
    /* Per-Game Profiles v2: apply saved profile for this GAME_ID once at startup */
    {
        const char *gid = fps_unlock_get_game_id();
        if (gid && *gid && game_profiles_apply(gid)) {
            if (!is_vsh && nexus_module_enabled(NEXUS_MOD_FPS))
                fps_unlock_set_mode((FpsUnlockMode)cfg->fps_mode);
            /* Profile may override input settings: re-apply to Input Pro hot-path */
            input_pro_set_stick_mode(cfg->stick_mode);
            input_pro_set_swap_xo(cfg->swap_xo);
            input_pro_set_swap_dpad(cfg->swap_dpad);
            input_pro_set_remap(cfg->remap_preset);
            hud_trigger_custom_toast("PROFILE LOADED", gid, 2400, COLOR_CYAN);
        }
    }

    nexus_set_render_callback(nexus_master_render);
    if (nexus_hooks_init() < 0) {
        g_running = 0;
        nexus_set_render_callback(NULL);
        osd_pro_shutdown();
        ram_budget_shutdown(); hud_shutdown(); fps_unlock_shutdown();
        nx_runtime_shader_release_ge(); oc_driver_shutdown();
        return -1;
    }
    mod_loader_autoload();

    /* Skip heavy startup toast in games to avoid EDRAM AT3+ audio crackle at boot */
    if (is_vsh) {
        hud_trigger_custom_toast("NEXUS PRO", "Ready [L+R+SELECT]", 1400, COLOR_CYAN);
    }

    unsigned int pause_idle_ticks = 0;
    int prev_toast_active = 0;
    int panic_pending = 0;
    int trim_pending = 0;
    int had_vsh=0;
    unsigned check_vsh=0;
    /* 3.5s boot grace in games: zero uncached VRAM writes while intro/AT3+ starts */
    u64 boot_grace_until = is_vsh ? 0ULL : (sceKernelGetSystemTimeWide() + 3500000ULL);

    while (g_running) {
        nexus_poll_input();

        int open = nexus_is_overlay_active();
        int in_grace = (!is_vsh && !open && boot_grace_until != 0ULL && sceKernelGetSystemTimeWide() < boot_grace_until);
        if (!in_grace) boot_grace_until = 0ULL;
        /* EDRAM contention fix: menu closed + HUD module off / HUD hidden /
         * HUD mode OFF => ZERO uncached VRAM writes from the display hook. */
        int hud_off = in_grace || !nexus_module_enabled(NEXUS_MOD_HUD) || !hud_is_visible() || hud_get_mode() == HUD_MODE_OFF;
        nexus_set_hud_off(!open && !bgm_drawer_is_visible() && !gallery_is_open() && hud_off && (in_grace || !hud_is_toast_active()) &&
            !(is_vsh && cfg->pt_badge && nexus_module_enabled(NEXUS_MOD_PLAYTIME)) &&
            !(s_ext_render_cb != NULL && !in_grace) &&
            !(!in_grace && nx_runtime_shader_active()));
        /* Always use smooth alpha-blend (never Bayer stipple dots on HUD/drawer/menu). */
        int drawer_open = bgm_drawer_is_open();
        renderer_set_stipple_mode(0);
        /* Option B: full menu always freezes background; BGM side drawer freezes VSH
         * (so XMB cannot move/click behind it) while keeping gameplay live in GAME! */
        int want_pause = open || gallery_is_open() || (is_vsh && drawer_open);
        if (want_pause && !s_bg_paused) {
            if (!is_vsh) playtime_save();
            pause_user_threads();
            nexus_menu_mark_dirty();
            bgm_drawer_mark_dirty();
            pause_idle_ticks = 0;
        } else if (!want_pause && s_bg_paused) {
            resume_user_threads();
            pause_idle_ticks = 0;
        }

        int req_mode = -1;
        if (nexus_consume_power_mode(&req_mode)) {
            int rc = nexus_apply_power_mode(req_mode);
            if (rc == 0) {
                /* Immediately update HUD & Menu MHz display! */
                int cal_cpu = 444, cal_bus = 222, cal_ok = 0;
                nexus_get_calibrated_max(&cal_cpu, &cal_bus, &cal_ok);
                (void)cal_ok;
                int m_cpu[NEXUS_POWER_COUNT] = { 333, 333, 450, 510, cal_cpu, 450, 366 };
                int m_bus[NEXUS_POWER_COUNT] = { 166, 166, 225, 255, cal_bus, 225, 183 };
                if (req_mode >= 0 && req_mode < NEXUS_POWER_COUNT) {
                    int dc = m_cpu[req_mode], db = m_bus[req_mode];
                    if (dc > cal_cpu) dc = cal_cpu;
                    if (db > cal_bus) db = cal_bus;
                    hud_force_clocks(dc, db);
                }
                hud_sample_clocks();
            }
            char err_msg[32];
            if (rc != 0) {
                snprintf(err_msg, sizeof(err_msg), "FAIL: %s", oc_status_name(oc_driver_last_status()));
            }
            hud_trigger_custom_toast("POWER MODE",
                rc == 0 ? nexus_power_mode_name(req_mode) : err_msg,
                2200, rc == 0 ? COLOR_GREEN : COLOR_RED);
        }
        int req_hr = -1;
        if (nexus_consume_hot_reload(&req_hr)) {
            /* Always unfreeze user threads before any disk I/O, LoadModule, Suspend, or Exit */
            if (s_bg_paused) {
                resume_user_threads();
                s_bg_paused = 0;
            }
            nexus_set_overlay_active(0);
            if (req_hr == HOT_RELOAD_RESTART_VSH) {
                nexus_hooks_shutdown();
                (void)mod_loader_unload_all();
                (void)hot_reload_shutdown();
                nx_runtime_shutdown();
                (void)nx_runtime_shader_release_ge();
                oc_driver_shutdown();
            }
            int rc = hot_reload_execute(req_hr);
            if (req_hr != HOT_RELOAD_RESTART_VSH || rc != 0) {
                hud_trigger_custom_toast("HOT RELOAD",
                    rc == 0 ? hot_reload_action_name(req_hr) :
                    rc == -7 ? NX_TEXT(cfg->lang,"LOW RAM","Мало ОЗУ","メモリぶそく") :
                    rc == -4 ? NX_TEXT(cfg->lang,"Hook timeout","Хуки заняты","タイムアウト") :
                    rc == -5 ? "PRX STOP FAILED" : rc == -6 ? "PRX UNLOAD FAILED" :
                    (rc == -2 && req_hr == HOT_RELOAD_CALIBRATOR ? "Missing PSP/GAME/NexusCalV2" : "Not found / err"),
                    2000, rc == 0 ? COLOR_GREEN : COLOR_YELLOW);
            }
        }

        if (!s_bg_paused && screenshot_pro_consume_request()) {
            void *top = NULL;
            int bw = 512, pf = PSP_DISPLAY_PIXEL_FORMAT_8888;
            u32 k1 = pspSdkSetK1(0);
            if (!s_fn_getfb_tried) {
                s_fn_getfb = (FnGetFB)sctrlHENFindFunction("sceDisplay_Service", "sceDisplay", 0xEEDA2E54);
                if (!s_fn_getfb) s_fn_getfb = (FnGetFB)sctrlHENFindFunction("sceDisplay_driver", "sceDisplay_driver", 0xEEDA2E54);
                s_fn_getfb_tried = 1;
            }
            int got = (s_fn_getfb && s_fn_getfb(&top, &bw, &pf, PSP_DISPLAY_SETBUF_IMMEDIATE) >= 0 && top);
            pspSdkSetK1(k1);
            char fname[32];
            void *fb = got ? overlay_framebuffer(top,bw,pf) : NULL;
            int cap_rc = -1;
            if (fb) {
                pause_user_threads();
                cap_rc = screenshot_pro_capture(fb, bw, pf, fname, sizeof(fname));
                resume_user_threads();
            }
            if (cap_rc == 0) {
                hud_trigger_custom_toast("SCREENSHOT SAVED", fname, 2000, COLOR_GREEN);
            } else {
                hud_trigger_custom_toast("SCREENSHOT", "Failed to save BMP", 1800, COLOR_RED);
            }
        }

        gallery_tick();

        extern volatile u32 g_dbg_ctrl_calls;
        if (nexus_module_enabled(NEXUS_MOD_FPS)) {
            if (!s_bg_paused) fps_unlock_flush_hooks();
            fps_unlock_tick();
        }
        auto_tuner_tick(open, g_dbg_ctrl_calls > 120u);
        {
            static u64 next_sec;
            u64 now = sceKernelGetSystemTimeWide();
            if (!next_sec || now > next_sec + 5000000ULL) next_sec = now + 1000000;
            if (now >= next_sec) {
                next_sec += 1000000;
                playtime_tick_1s(open || s_bg_paused);
            }
        }
        {
            static unsigned vsh_floor_ticks = 0;
            if (!s_bg_paused && cfg->power_mode != NEXUS_POWER_ECO && !oc_driver_is_oc_active() && ++vsh_floor_ticks >= 6u) {
                vsh_floor_ticks = 0;
                oc_driver_enforce_vsh_floor();
            }
        }
        {
            static unsigned clk_ticks = 30;
            if (++clk_ticks >= 30u) {
                clk_ticks = 0;
                if (!s_bg_paused && !is_vsh) oc_driver_keep_clocks();
                hud_sample_clocks();
            }
        }
        /* Reclaim even during audio startup grace, strictly while user threads are NOT paused. */
        if (ram_budget_tick()) {
            panic_pending = 1;
            trim_pending = 1;
        }
        if (trim_pending && !s_bg_paused) {
            trim_pending = 0;
            mod_loader_trim(0);
        }
        if (is_vsh && ++check_vsh>=30) {
            check_vsh=0;
            if (sceKernelFindModuleByName("vsh_module")) had_vsh=1;
            else if (had_vsh) {
                if (!s_bg_paused) mod_loader_trim(1);
                s_cached_is_vsh=is_vsh=0;
            }
        }
        if (!in_grace && panic_pending) {
            panic_pending = 0;
            hud_trigger_panic(NX_TEXT(cfg->lang, "LOW RAM", "МАЛО ОЗУ", "メモリぶそく"),
                              NX_TEXT(cfg->lang, "Heavy extras paused", "Эффекты отключены", "エフェクトをていし"));
            nexus_menu_mark_dirty();
        }
        if (!s_bg_paused) {
            if (mod_loader_consume_scan()) {
                mod_loader_scan();
            }
            int tog_idx = -1;
            if (mod_loader_consume_toggle(&tog_idx)) {
                const char *mname = mod_loader_name(tog_idx);
                const char *reason = mod_loader_restriction(tog_idx);
                unsigned before = nexus_toast_count();
                int was = mod_loader_loaded(tog_idx);
                int ok = mod_loader_toggle_live(tog_idx);
                int now_on = mod_loader_loaded(tog_idx);
                if (before == nexus_toast_count()) {
                    hud_trigger_custom_toast(mname,
                        ok ? (now_on ? "PRX LOADED" : "PRX UNLOADED") :
                        reason ? reason : was ? "PRX STOP FAILED" : ram_budget_low() ? "LOW RAM" : "PRX ERROR",
                        1500, ok == 1 ? COLOR_GREEN : COLOR_RED);
                }
            }
            int auto_idx = -1;
            if (mod_loader_consume_autoload_toggle(&auto_idx)) {
                const char *mname = mod_loader_name(auto_idx);
                int ok = mod_loader_toggle_autoload(auto_idx);
                int aon = mod_loader_autoload_enabled(auto_idx);
                hud_trigger_custom_toast(mname,
                    ok == 2 ? "INI WRITE FAILED" :
                    ok == 1 ? (aon ? "AUTOSTART: ON" : "AUTOSTART: OFF") : "NO AUTOSTART",
                    1500, ok == 1 ? (aon ? COLOR_GREEN : COLOR_YELLOW) : COLOR_RED);
            }
            if (nexus_consume_save_all()) {
                int s_rc = nexus_config_save(cfg);
                graphs_save_day();
                auto_tuner_save_manual(cfg->power_mode, fps_unlock_get_mode());
                hud_trigger_custom_toast("SAVED",
                    s_rc == 0 ? NX_TEXT(cfg->lang, "Config, Profile & Day Graphs", "Конфиг, профиль и графики", "設定・プロファイル・日別グラフ")
                              : "SAVE ERROR",
                    1600, s_rc == 0 ? COLOR_GREEN : COLOR_RED);
            }
            auto_tuner_flush_safe();
            (void)nexus_config_flush();
            /* Hard 333/166 MHz floor: never let Sony XMB/USB drop CPU down to 222 MHz */
            {
                static unsigned floor_ticks = 0;
                if (++floor_ticks >= 30u) {
                    floor_ticks = 0;
                    if (cfg->power_mode != NEXUS_POWER_ECO) oc_driver_enforce_vsh_floor();
                }
            }
        }
        hud_update();
        nexus_prepare_ui();

        if (s_bg_paused) {
            pause_idle_ticks++;
            if (open) {
                int toast_now = hud_is_toast_active();
                int dirty = nexus_menu_consume_dirty();
                int on_input_tab = ((int)nexus_menu_get_tab() == 3);
                if (dirty || toast_now || prev_toast_active ||
                    (on_input_tab && (pause_idle_ticks % 6u) == 0u) ||
                    (pause_idle_ticks % 60u) == 0u) {
                    render_menu_direct_while_paused(s_published_ui);
                }
                prev_toast_active = toast_now;
            } else if (gallery_is_open()) {
                if ((pause_idle_ticks % 8u) == 0u) {
                    render_menu_direct_while_paused(s_published_ui);
                }
                prev_toast_active = 0;
            } else if (bgm_drawer_is_visible()) {
                int dirty = bgm_drawer_consume_dirty();
                if (dirty || (pause_idle_ticks % 10u) == 0u) {
                    render_menu_direct_while_paused(s_published_ui);
                }
                prev_toast_active = 0;
            }
        } else {
            prev_toast_active = 0;
        }

        sceKernelDelayThread(16666);
    }

    resume_user_threads();
    return 0;
}

int module_start(SceSize args, void *argp) {
    /* Hook game audio syscalls synchronously BEFORE EBOOT.PBP starts so
     * sceAudioChReserve / Output2Reserve / SRCChReserve are never missed. */
    int is_vsh = is_vsh_session();
    s_cached_is_vsh = is_vsh;
    if (!is_vsh) nx_runtime_init_game_audio();
    /* Background worker. Its stack includes the largest sequential I/O call. */
    g_main_thid = sceKernelCreateThread("nexus_core_th", nexus_worker_thread, 0x30, 0x3000, 0, NULL);
    if (g_main_thid < 0) return g_main_thid;
    int rc = sceKernelStartThread(g_main_thid, args, argp);
    if (rc < 0) { sceKernelDeleteThread(g_main_thid); g_main_thid = -1; return rc; }
    return 0;
}

int module_reboot_before(SceSize args, void *argp) {
    (void)args; (void)argp;
    int irq = sceKernelCpuSuspendIntr();
    int previous = s_shutdown_done;
    if (!previous) { s_shutdown_done = 1; g_running = 0; }
    sceKernelCpuResumeIntr(irq);
    if (previous) return previous == 2 ? 0 : -1;
    resume_user_threads();
    if (g_main_thid >= 0) {
        SceUInt to = 300000;
        if (sceKernelGetThreadId() == g_main_thid || sceKernelWaitThreadEnd(g_main_thid, &to) < 0)
            sceKernelTerminateDeleteThread(g_main_thid);
        else
            sceKernelDeleteThread(g_main_thid);
        g_main_thid = -1;
    }
    (void)nexus_hooks_shutdown();
    int unload_busy = mod_loader_unload_all() < 0 || hot_reload_shutdown() < 0;
    nx_runtime_shutdown();
    int ge_busy = nx_runtime_shader_release_ge();
    if (hud_release_ge() < 0) ge_busy = -1;
    resume_user_threads();
    night_rider_set(0); /* restore MS/WLAN LEDs on shutdown */
    brightness_set_screen_off(0);
    osd_pro_shutdown();
    ram_budget_shutdown();
    hud_shutdown();
    fps_unlock_shutdown();
    oc_driver_shutdown();
    if (unload_busy || ge_busy) {
        s_shutdown_done = 2;
        return 0; /* Never wedge PSP exit/reboot waiting on a stuck thread */
    }
    s_shutdown_done = 2;
    return 0;
}

int module_stop(SceSize args, void *argp) {
    (void)args; (void)argp;
    return -1; /* No hot unload of syscall targets. */
}
