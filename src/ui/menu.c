#include "menu.h"
#include "i18n/i18n.h"
#include "bridge_internal.h"
#include "ram_budget.h"
#include "renderer.h"
#include "hud.h"
#include "../core/config.h"
#include "../plugins/input_pro/input_pro.h"
#include "../plugins/screenshot/screenshot_pro.h"
#include "../plugins/graphs/graphs.h"
#include "../plugins/osd_pro/osd_pro.h"
#include "../plugins/playtime/playtime.h"
#include "../plugins/gallery/gallery_pro.h"
#include "../plugins/night_rider/night_rider.h"
#include "../plugins/mod_loader/mod_loader.h"
#ifdef NEXUS_HOST_SIM
/* HOST SIM: profiles backend is PSP-only (ms0: I/O); no-op stubs for harness.
 * game_profiles_apply is referenced by the real config-load path too. */
static inline int game_profiles_save(const char *game_id) { (void)game_id; return 0; }
static inline int game_profiles_apply(const char *game_id) { (void)game_id; return 0; }
#else
#include "../core/profiles.h"
#endif

#ifndef NEXUS_HOST_SIM
#include "../core/hooks.h"
#include "../plugins/oc_bus/oc_driver.h"
#include "../plugins/brightness/brightness.h"
#include "../plugins/hot_reload/hot_reload.h"
#include "../plugins/fps_unlock/fps_unlock.h"
#include "../plugins/auto_tuner/auto_tuner.h"
#include <pspctrl.h>
#include <psppower.h>
#include <pspkernel.h>
#else
#define PSP_CTRL_UP       0x000010
#define PSP_CTRL_RIGHT    0x000020
#define PSP_CTRL_DOWN     0x000040
#define PSP_CTRL_LEFT     0x000080
#define PSP_CTRL_LTRIGGER 0x000100
#define PSP_CTRL_RTRIGGER 0x000200
#define PSP_CTRL_CROSS    0x004000
#define PSP_CTRL_SQUARE   0x008000
#define PSP_CTRL_CIRCLE   0x002000
#define PSP_CTRL_TRIANGLE 0x001000
#define PSP_CTRL_START    0x000008
/* HOST SIM: scePower stubs (no -lpsppower in showcase harness).
 * psp-gcc always defines __PSP__, so <psppower.h> declares these extern;
 * we must NOT define conflicting static inline stubs. Instead provide real
 * non-inline definitions here (linker prefers them over libpsppower.a).
 * This block lives inside #else of #ifndef NEXUS_HOST_SIM. */
#ifdef NEXUS_HOST_SIM
int scePowerGetBatteryLifePercent(void)      { return 85; }
int scePowerGetBatteryVolt(void)             { return 4080; }
int scePowerGetBatteryTemp(void)             { return 26; }
int scePowerGetBatteryLifeTime(void)         { return 195; }
int scePowerIsBatteryCharging(void)          { return 0; }
int scePowerGetBatteryRemainCapacity(void)   { return 1020; }
int scePowerGetBatteryFullCapacity(void)     { return 1200; }
#endif
/* HOST SIM: minimal FpsCap2Mode mirror (plugin header is PSP-only) */
typedef enum {
    FPS_CAP2_OFF   = 0,
    FPS_CAP2_30    = 1,
    FPS_CAP2_40    = 2,
    FPS_CAP2_45    = 3,
    FPS_CAP2_60    = 4,
    FPS_CAP2_COUNT = 5
} FpsCap2Mode;
static inline const char *fps_unlock_get_game_id(void) { return "ULJM05681"; }
static inline const char *fps_unlock_cap2_name(FpsCap2Mode cap) {
    switch (cap) {
        case FPS_CAP2_30: return "30 FPS";
        case FPS_CAP2_40: return "40 FPS";
        case FPS_CAP2_45: return "45 FPS";
        case FPS_CAP2_60: return "60 FPS";
        default:          return "OFF";
    }
}
#endif

#include <stdio.h>
#include <string.h>

static NexusMenuState s_menu;
static int s_tab = 0;
static int s_row = 0;
static int s_mod_scroll = 0;
static int s_panel_uid = -1;
static int s_panel_row;
static int s_sel_mode = NEXUS_POWER_STOCK;
static int s_sel_reload = 0;
static int s_graph_scale = 0;
static int s_fx_active = 0;
#ifndef NEXUS_HOST_SIM
static int s_nr_saved_brt;
#endif
static u32 s_anim_tick = 0;
static volatile int s_menu_dirty = 1;

void nexus_menu_mark_dirty(void) { s_menu_dirty = 1; }
int  nexus_menu_consume_dirty(void) {
    int d = s_menu_dirty;
    s_menu_dirty = 0;
    return d;
}

static const char *const s_tab_names[NEXUS_TAB_COUNT] = {
    "PERF", "DISP", "AUDIO", "INPUT", "GRAPH", "MODS", "SYS"
};
static const char *const s_tab_names_jp[NEXUS_TAB_COUNT] = {
    "パワー", "がめん", "おと", "そうさ", "グラフ", "MODS", "せってい"
};
static const char *const s_tab_names_ru[NEXUS_TAB_COUNT] = {
    "ПРОИЗВ", "ЭКРАН", "ЗВУК", "УПРАВЛ", "ГРАФИК", "МОДУЛИ", "СИСТЕМ"
};

/* MODULES tab row count is dynamic: built-in modules + scanned external .prx.
 * Static helper only - NO Disk I/O here (scan happens in nexus_menu_set_tab). */
static int nexus_mod_tab_rows(void) {
    if (s_tab == NEXUS_TAB_MODULES) {
        int ext = mod_loader_count();
        return NEXUS_MOD_COUNT + ext;
    }
    return 9; /* 6 SYSTEM: Lang, Save, Screenshot, Gallery, Hot Reload, Reset, LCD Test, Battery Doctor, Save Profile */
}

static const int s_tab_rows[NEXUS_TAB_COUNT] = {
    6, /* 0 PERF: Power Mode, FPS Unlock, FPS Cap, Safety Guard, Smart Governor, Silicon Check */
    10, /* 1 DISPLAY: Brightness(11), GE Shader, AA, HUD Style, HUD Position, HUD Opacity, OSD Mode, UI Theme(12), Night Rider, Ambient FX */
    3, /* 2 AUDIO: Console Volume (30-step), Audio 3D DSP, BGM Music Player */
    5, /* 3 INPUT: Anti-Drift, Swap X/O, Swap D-Pad, XMB Stick, Remap */
    1, /* 4 GRAPHS: Time Scale selector (1m / 1h / Day 24h) */
    NEXUS_MOD_COUNT, /* 5 MODULES: built-in toggles (external .prx rows added dynamically) */
    9 /* 6 SYSTEM */
};

/* ============================================================================
 * LCD Dead-Pixel Test (full-screen color fills for PSP-3000 matrix check)
 * Steps: 0 RED, 1 GREEN, 2 BLUE, 3 WHITE, 4 BLACK, 5 GRID
 * ============================================================================ */
#define LCD_TEST_STEPS 6
static int s_lcd_test_active = 0;
static int s_lcd_test_step = 0;

static void lcd_test_render(void) {
    static const u32 colors[] = {0xFF0000FFu, 0xFF00FF00u, 0xFFFF0000u, 0xFFFFFFFFu, 0xFF000000u};
    int grid = s_lcd_test_step == 5;
    renderer_fill_rect(0,0,480,272,grid ? 0xFF000000u : colors[s_lcd_test_step]);
    if (grid) {
        for (int x=0;x<480;x+=32) renderer_fill_rect(x,0,1,272,0xFFFFFFFFu);
        for (int y=0;y<272;y+=32) renderer_fill_rect(0,y,480,1,0xFFFFFFFFu);
    }
}

static void lcd_test_next(void) {
    s_lcd_test_step = (s_lcd_test_step + 1) % LCD_TEST_STEPS;
}

static void lcd_test_exit(void) {
    s_lcd_test_active = 0;
#ifndef NEXUS_HOST_SIM
    nexus_set_overlay_active(1);
#endif
}

#ifdef NEXUS_HOST_SIM
static int s_sim_brt = 8;
static int s_sim_fps_mode = 1;
static int s_sim_vcore = 0x500;
static int s_sim_overlay = 1;
static int s_sim_free_kb = 294;
static const char* sim_fps_name(int m) {
    static const char *n[5] = { "OFF", "AUTO 60", "VBLANK 60", "VCOUNT x2", "LOCK 30" };
    return n[(m >= 0 && m < 5) ? m : 0];
}
static const char* sim_reload_name(int a) {
    static const char *n[3] = { "RELOAD CONFIG", "RESTART VSH", "EXIT TO XMB" };
    return n[(a >= 0 && a < 3) ? a : 0];
}
#endif

void nexus_menu_init(void) {
    memset(&s_menu, 0, sizeof(s_menu));
    s_tab = 0;
    s_row = 0;
    s_sel_mode = nexus_config_get()->power_mode;
    s_sel_reload = 0;
    s_anim_tick = 0;
}

void nexus_menu_cleanup(void) { s_menu.is_open = false; }
void nexus_menu_open(void) {
    s_menu.is_open = true;
#ifndef NEXUS_HOST_SIM
    nexus_set_overlay_active(1);
#else
    s_sim_overlay = 1;
#endif
}
void nexus_menu_close(void) {
    s_menu.is_open = false;
    s_panel_uid = -1;
#ifndef NEXUS_HOST_SIM
    nexus_set_overlay_active(0);
#else
    s_sim_overlay = 0;
#endif
}
void nexus_menu_toggle(void) {
#ifndef NEXUS_HOST_SIM
    nexus_toggle_overlay();
    s_menu.is_open = nexus_is_overlay_active() != 0;
#else
    s_sim_overlay = !s_sim_overlay;
    s_menu.is_open = s_sim_overlay != 0;
#endif
}
bool nexus_menu_is_open(void) {
#ifndef NEXUS_HOST_SIM
    return nexus_is_overlay_active() != 0;
#else
    return s_sim_overlay != 0;
#endif
}
void nexus_menu_set_tab(NexusTab tab) {
    if ((int)tab >= 0 && (int)tab < NEXUS_TAB_COUNT) {
        s_panel_uid = -1;
        s_mod_scroll = 0;
        s_tab = (int)tab;
        s_menu.current_tab = tab;
        s_row = 0;
        /* Mod Loader: defer disk rescan when background threads are paused
         * so FatMs cannot deadlock while the overlay freezes user I/O. */
#ifdef NEXUS_HOST_SIM
        if (tab == NEXUS_TAB_MODULES) mod_loader_scan();
#else
        if (tab == NEXUS_TAB_MODULES) mod_loader_request_scan();
#endif
    }
}
static const char *mod_display_name(int ext) {
    return mod_loader_name(ext);
}

NexusTab nexus_menu_get_tab(void) { return (NexusTab)s_tab; }
int nexus_menu_open_panel(const char *mod_name) {
    if (!mod_name || !*mod_name) return -1;
    nexus_menu_set_tab(NEXUS_TAB_MODULES);
    int n = mod_loader_count();
    for (int i = 0; i < n; i++) {
        const char *m = mod_loader_name(i);
        const char *a = m, *b = mod_name;
        while (*a && *b) {
            unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
            if (ca >= 'A' && ca <= 'Z') ca += 32;
            if (cb >= 'A' && cb <= 'Z') cb += 32;
            if (ca != cb) { a = NULL; break; }
        }
        if (!a || *a || *b) continue;
        if (mod_loader_uid(i) < 0) {
            const char *why = mod_loader_restriction(i);
            if (why || mod_loader_toggle(i) == 0) {
                NexusConfig *cfg = nexus_config_get();
                hud_trigger_custom_toast(m, why ? why : (ram_budget_low() ? "LOW RAM" : "LOAD ERROR"), 1500, COLOR_RED);
                (void)cfg;
                return -1;
            }
        }
        int uid = mod_loader_uid(i);
        if (nexus_panel_rows(uid, NULL, 0) > 0) {
            s_row = NEXUS_MOD_COUNT + i;
            if (s_row >= s_mod_scroll + 6) s_mod_scroll = s_row - 5;
            s_panel_uid = uid;
            s_panel_row = 0;
            return 0;
        }
        return -1;
    }
    hud_trigger_custom_toast(mod_name, "PRX not found", 1400, COLOR_RED);
    return -1;
}
NexusMenuState* nexus_menu_get_state(void) { return &s_menu; }

static int find_mod_idx_ci(const char *mod_name) {
    int n = mod_loader_count();
    for (int i = 0; i < n; i++) {
        const char *m = mod_loader_name(i);
        const char *a = m, *b = mod_name;
        while (*a && *b) {
            unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
            if (ca >= 'A' && ca <= 'Z') ca += 32;
            if (cb >= 'A' && cb <= 'Z') cb += 32;
            if (ca != cb) { a = NULL; break; }
        }
        if (a && !*a && !*b) return i;
    }
    return -1;
}

static int ensure_mod_uid(const char *mod_name, int auto_load, const char **out_why) {
    if (out_why) *out_why = NULL;
    int idx = find_mod_idx_ci(mod_name);
#ifdef NEXUS_HOST_SIM
    if (idx < 0 && auto_load) {
        mod_loader_scan();
        idx = find_mod_idx_ci(mod_name);
    }
#endif
    if (idx < 0) {
        if (out_why) *out_why = "PRX missing";
        return -1;
    }
    int uid = mod_loader_uid(idx);
    if (uid >= 0) return uid;
    if (!auto_load) return -1;
    const char *why = mod_loader_restriction(idx);
    if (why) {
        if (out_why) *out_why = why;
        return -1;
    }
#ifdef NEXUS_HOST_SIM
    if (mod_loader_toggle(idx) == 0) {
        if (out_why) *out_why = ram_budget_low() ? "LOW RAM" : "LOAD FAILED";
        return -1;
    }
    return mod_loader_uid(idx);
#else
    if (mod_loader_request_toggle(idx) == 0) {
        if (out_why) *out_why = "Loading on exit menu";
    } else if (out_why) {
        *out_why = ram_budget_low() ? "LOW RAM" : "LOAD FAILED";
    }
    return -1;
#endif
}

static int ensure_shaders_uid(int auto_load, const char **out_why) {
    return ensure_mod_uid("nexus_shaders", auto_load, out_why);
}

static void apply_input_to_cfg(NexusConfig *cfg) {
    input_pro_set_stick_mode(cfg->stick_mode);
    input_pro_set_swap_xo(cfg->swap_xo);
    input_pro_set_swap_dpad(cfg->swap_dpad);
    input_pro_set_xmb_stick(cfg->xmb_stick);
    input_pro_set_remap(cfg->remap_preset);
}

void nexus_menu_handle_input(uint32_t pressed, uint32_t held) {
    (void)held;
    NexusConfig *cfg = nexus_config_get();

    /* LCD Pixel Test owns the input while active: X/R = next color, O = exit */
    if (s_lcd_test_active) {
        if (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_START)) {
            lcd_test_exit();
        } else if (pressed & (PSP_CTRL_CROSS | PSP_CTRL_RTRIGGER)) {
            lcd_test_next();
        }
        return;
    }

    /* Gallery viewer owns the input while open: L/R or Left/Right = prev/next, O = back, TRI = delete */
    if (gallery_is_open()) {
        if (pressed & (PSP_CTRL_LEFT | PSP_CTRL_LTRIGGER))       gallery_prev();
        else if (pressed & (PSP_CTRL_RIGHT | PSP_CTRL_RTRIGGER)) gallery_next();
        else if (pressed & PSP_CTRL_CIRCLE)                      gallery_close();
        else if (pressed & PSP_CTRL_TRIANGLE)                    gallery_delete_current();
        return;
    }

    if (s_panel_uid >= 0) {
        int n = nexus_panel_rows(s_panel_uid, NULL, 0);
        if (!n || (pressed & (PSP_CTRL_CIRCLE | PSP_CTRL_SQUARE))) {
            s_panel_uid = -1;
            return;
        }
        if (pressed & PSP_CTRL_UP) s_panel_row = (s_panel_row+n-1)%n;
        if (pressed & PSP_CTRL_DOWN) s_panel_row = (s_panel_row+1)%n;
        int action = pressed & PSP_CTRL_CROSS ? NX_PANEL_APPLY :
                     pressed & PSP_CTRL_LEFT ? NX_PANEL_PREV :
                     pressed & PSP_CTRL_RIGHT ? NX_PANEL_NEXT : NX_PANEL_READ;
        char label[64], value[64];
        if (action && nexus_panel_call(s_panel_uid,s_panel_row,action,cfg->lang,label,value)<0)
            hud_trigger_custom_toast("MODS", NX_TEXT(cfg->lang,"Action failed","Ошибка","エラー"),1200,COLOR_RED);
        return;
    }
    if (s_tab == NEXUS_TAB_MODULES && s_row >= NEXUS_MOD_COUNT && (pressed & PSP_CTRL_SQUARE)) {
        int uid = mod_loader_uid(s_row - NEXUS_MOD_COUNT);
        if (nexus_panel_rows(uid,NULL,0)) {
            s_panel_uid = uid;
            s_panel_row = 0;
        } else {
            hud_trigger_custom_toast("MODS", NX_TEXT(cfg->lang,"No active panel","Панель недоступна","パネルなし"),1300,COLOR_YELLOW);
        }
        return;
    }
    if (pressed & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) {
        int step = pressed & PSP_CTRL_LTRIGGER ? -1 : 1;
        nexus_menu_set_tab((NexusTab)((s_tab + NEXUS_TAB_COUNT + step) % NEXUS_TAB_COUNT));
        return;
    }

    int rows = s_tab_rows[s_tab];
    if (s_tab == NEXUS_TAB_MODULES) rows = nexus_mod_tab_rows();
    else if (s_tab == NEXUS_TAB_FPS && s_fx_active) rows = 11;
    if (s_row >= rows) s_row = rows - 1;
    if (pressed & PSP_CTRL_UP)   s_row = (s_row + rows - 1) % rows;
    if (pressed & PSP_CTRL_DOWN) s_row = (s_row + 1) % rows;
    if (rows <= 6) {
        s_mod_scroll = 0;
    } else {
        if (s_row < s_mod_scroll) s_mod_scroll = s_row;
        else if (s_row >= s_mod_scroll + 6) s_mod_scroll = s_row - 5;
        if (s_mod_scroll > rows - 6) s_mod_scroll = rows - 6;
        if (s_mod_scroll < 0) s_mod_scroll = 0;
    }

    int delta = (pressed & PSP_CTRL_RIGHT) ? 1 : ((pressed & PSP_CTRL_LEFT) ? -1 : 0);
    int act   = (pressed & PSP_CTRL_CROSS) ? 1 : 0;

    if (s_tab == 0) {
        /* PERF TAB */
        if (s_row == 0) {
            if (delta) s_sel_mode = (s_sel_mode + NEXUS_POWER_COUNT + delta) % NEXUS_POWER_COUNT;
            if (act) {
                int cal_ok = 0;
                nexus_get_calibrated_max(NULL, NULL, &cal_ok);
                if (!cal_ok && s_sel_mode != NEXUS_POWER_STOCK && s_sel_mode != NEXUS_POWER_ECO) {
                    hud_trigger_custom_toast(
                        NX_TEXT(cfg->lang, "CALIBRATE FIRST", "СНАЧАЛА КАЛИБРОВКА", "キャリブレーション必須"),
                        NX_TEXT(cfg->lang, "Run Check Silicon (Cal)!", "Запусти Check Silicon (Cal)!", "Check Silicon を実行!"),
                        2500, COLOR_YELLOW);
                } else {
#ifndef NEXUS_HOST_SIM
                    nexus_request_power_mode(s_sel_mode);
#else
                    cfg->power_mode = s_sel_mode;
#endif
                    hud_trigger_custom_toast("POWER MODE", nexus_power_mode_desc(s_sel_mode), 1500, COLOR_CYAN);
                }
            }
        } else if (s_row == 1) {
            if (delta || act) {
#ifndef NEXUS_HOST_SIM
                int next = ((int)fps_unlock_get_mode() + (delta ? (FPS_MODE_COUNT + delta) : 1)) % FPS_MODE_COUNT;
                fps_unlock_set_mode((FpsUnlockMode)next);
                cfg->fps_mode = next;
                hud_trigger_custom_toast("FPS UNLOCK", fps_unlock_mode_name((FpsUnlockMode)next), 1400, COLOR_CYAN);
#else
                s_sim_fps_mode = (s_sim_fps_mode + (delta ? (5 + delta) : 1)) % 5;
                cfg->fps_mode = s_sim_fps_mode;
#endif
            }
        } else if (s_row == 2) {
            if (delta || act) {
                /* Smart FPS Unlock v2 (VOL13): cycle OFF/30/40/45/60 */
                int next = (cfg->fps_cap2 + (delta ? (FPS_CAP2_MENU_COUNT + delta) : 1)) % FPS_CAP2_MENU_COUNT;
                cfg->fps_cap2 = next;
#ifndef NEXUS_HOST_SIM
                fps_unlock_set_cap2((FpsCap2Mode)next);
#endif
                hud_trigger_custom_toast("FPS CAP", fps_unlock_cap2_name((FpsCap2Mode)next), 1400, COLOR_CYAN);
            }
        } else if (s_row == 3) {
            if (delta || act) {
                cfg->thermal_guard = !cfg->thermal_guard;
                hud_trigger_custom_toast("SAFETY GUARD", cfg->thermal_guard ? "Batt & Temp Guard ON" : "Guard Disabled", 1400, cfg->thermal_guard ? COLOR_GREEN : COLOR_YELLOW);
            }
        } else if (s_row == 4) {
            if (act) {
                int cal_ok = 0;
                nexus_get_calibrated_max(NULL, NULL, &cal_ok);
                if (!cal_ok) {
                    hud_trigger_custom_toast(
                        NX_TEXT(cfg->lang, "CALIBRATE FIRST", "СНАЧАЛА КАЛИБРОВКА", "キャリブレーション必須"),
                        NX_TEXT(cfg->lang, "Run Check Silicon (Cal)!", "Запусти Check Silicon (Cal)!", "Check Silicon を実行!"),
                        2500, COLOR_YELLOW);
                } else {
#ifndef NEXUS_HOST_SIM
                    auto_tuner_retune();
                    s_sel_mode = NEXUS_POWER_SMART;
#else
                    cfg->power_mode = NEXUS_POWER_SMART;
                    s_sel_mode = NEXUS_POWER_SMART;
                    hud_trigger_custom_toast("SMART GOVERNOR", "Dynamic scaling active", 1500, COLOR_CYAN);
#endif
                }
            }
        } else if (s_row == 5) {
            if (act) {
#ifndef NEXUS_HOST_SIM
                nexus_request_hot_reload(HOT_RELOAD_CALIBRATOR);
#endif
                hud_trigger_custom_toast("CALIBRATOR", NX_TEXT(cfg->lang, "Launching NexusCalV2...", "Запуск NexusCalV2...", "NexusCalV2 起動中..."), 2000, COLOR_CYAN);
            }
        }
    } else if (s_tab == 1) {
        /* DISPLAY TAB */
        if (s_row == 0) {
#ifndef NEXUS_HOST_SIM
            if (delta > 0) brightness_step_up();
            else if (delta < 0) brightness_step_down();
#else
            s_sim_brt += delta;
            if (s_sim_brt < 1) s_sim_brt = 1;
            if (s_sim_brt > 11) s_sim_brt = 11;
            hud_set_brightness(s_sim_brt);
            /* Keep cfg in sync so the slider label and HUD toast always
             * show the same brightness step (single source of truth). */
            if (cfg) cfg->brightness_step = s_sim_brt;
#endif
        } else if ((s_row == 1 || s_row == 2) && (delta || act)) {
            int panel_row = (s_row == 1) ? 0 : 1;
            const char *why = NULL;
            int uid = ensure_shaders_uid(1, &why);
            if (uid >= 0) {
                char lbl[64], val[64];
                int p_act = delta < 0 ? NX_PANEL_PREV : delta > 0 ? NX_PANEL_NEXT : NX_PANEL_APPLY;
                if (nexus_panel_call(uid, panel_row, p_act, cfg->lang, lbl, val) == 0) {
                    hud_trigger_custom_toast(s_row == 1 ? "GE SHADER" : "AA / SMOOTH", val, 1400, COLOR_CYAN);
                }
            } else {
                hud_trigger_custom_toast("GE SHADER", why ? why : "GAME ONLY", 1500, COLOR_YELLOW);
            }
        } else if (s_row == 3) {
            if (delta || act) {
                int next = ((int)hud_get_mode() + (delta ? (HUD_MODE_COUNT + delta) : 1)) % HUD_MODE_COUNT;
                hud_set_mode((HudMode)next);
                cfg->hud_mode = next;
            }
        } else if (s_row == 4) {
            if (delta || act) {
                cfg->hud_pos = (cfg->hud_pos + (delta ? (HUD_POS_COUNT + delta) : 1)) % HUD_POS_COUNT;
            }
        } else if (s_row == 5) {
            if (delta || act) {
                cfg->hud_opacity = (cfg->hud_opacity + (delta ? (7 + delta) : 1)) % 7;
            }
        } else if (s_row == 6) {
            if (delta || act) {
                int next = (cfg->osd_mode == OSD_MODE_SONY) ? OSD_MODE_NEXUS_ISLAND : OSD_MODE_SONY;
                osd_pro_set_mode(next);
                hud_trigger_custom_toast("OSD MODE", nexus_osd_mode_name(next), 1400, COLOR_CYAN);
            }
        } else if (s_row == 7) {
            if (delta || act) {
                cfg->ui_theme = (cfg->ui_theme + (delta ? (NEXUS_THEME_COUNT + delta) : 1)) % NEXUS_THEME_COUNT;
                hud_trigger_custom_toast("UI THEME", renderer_get_theme(cfg->ui_theme)->name, 1200, renderer_get_theme(cfg->ui_theme)->accent);
            }
        } else if (s_row == 8 && (delta || act)) {
            /* NIGHT RIDER (VOL10 sec 2.4): warm GE filter + dim + MS/WLAN LEDs off */
            cfg->night_rider = !cfg->night_rider;
#ifndef NEXUS_HOST_SIM
            night_rider_set(cfg->night_rider);
            if (cfg->night_rider) {
                s_nr_saved_brt = brightness_get_step11();
                if (s_nr_saved_brt > 4) brightness_set_step11(4); /* dim for night */
            } else {
                if (s_nr_saved_brt >= 1 && s_nr_saved_brt <= 11)
                    brightness_set_step11(s_nr_saved_brt); /* restore */
            }
            hud_set_brightness(brightness_get_step11());
#endif
            nexus_config_request_save();
            hud_trigger_custom_toast("NIGHT RIDER",
                cfg->night_rider
                    ? (NX_TEXT(cfg->lang, "Night mode: LEDs OFF", "Ночной режим: LED OFF", "夜間モード: LED 消灯"))
                    : (NX_TEXT(cfg->lang, "LEDs restored", "LED восстановлены", "LEDを復元")),
                1500, cfg->night_rider ? COLOR_CYAN : COLOR_GREEN);
        } else if (s_row == 9 && (delta || act)) {
            if (act && !delta) {
                (void)nexus_menu_open_panel("ambient_fx");
            } else {
                const char *why = NULL;
                int uid = ensure_mod_uid("ambient_fx", 1, &why);
                if (uid >= 0) {
                    char lbl[64], val[64];
                    int p_act = delta < 0 ? NX_PANEL_PREV : NX_PANEL_NEXT;
                    if (nexus_panel_call(uid, 0, p_act, cfg->lang, lbl, val) == 0) {
                        s_fx_active = (strcmp(val, "OFF") != 0 && strcmp(val, "Выкл") != 0);
                        hud_trigger_custom_toast("AMBIENT FX", val, 1400, COLOR_CYAN);
                    }
                } else {
                    hud_trigger_custom_toast("AMBIENT FX", why ? why : "UNAVAILABLE", 1500, COLOR_YELLOW);
                }
            }
        } else if (s_row == 10 && (delta || act)) {
            const char *why = NULL;
            int uid = ensure_mod_uid("ambient_fx", 1, &why);
            if (uid >= 0) {
                char lbl[64], val[64];
                int p_act = delta < 0 ? NX_PANEL_PREV : delta > 0 ? NX_PANEL_NEXT : NX_PANEL_APPLY;
                if (nexus_panel_call(uid, 1, p_act, cfg->lang, lbl, val) == 0) {
                    hud_trigger_custom_toast("FX QUALITY", val, 1400, COLOR_CYAN);
                }
            } else {
                hud_trigger_custom_toast("FX QUALITY", why ? why : "UNAVAILABLE", 1500, COLOR_YELLOW);
            }
        }
    } else if (s_tab == 2) {
        /* AUDIO TAB: 30-step Volume + Audio 3D DSP + BGM Music Player */
        if (s_row == 0 && delta) {
            osd_pro_step_volume30(delta);
        } else if (s_row == 1 && (delta || act)) {
            const char *why = NULL;
            int uid = ensure_mod_uid("nexus_audio3d", 1, &why);
            if (uid >= 0) {
                char lbl[64], val[64];
                int p_act = delta < 0 ? NX_PANEL_PREV : delta > 0 ? NX_PANEL_NEXT : NX_PANEL_APPLY;
                if (nexus_panel_call(uid, 0, p_act, cfg->lang, lbl, val) == 0) {
                    hud_trigger_custom_toast("3D AUDIO", val, 1400, COLOR_CYAN);
                }
            } else {
                hud_trigger_custom_toast("3D AUDIO", why ? why : "GAME ONLY", 1500, COLOR_YELLOW);
            }
        } else if (s_row == 2 && act) {
            const char *why = NULL;
            int uid = ensure_mod_uid("nexus_bgm", 1, &why);
            if (uid >= 0) {
                s_panel_uid = uid;
                s_panel_row = 0;
            } else {
                hud_trigger_custom_toast("BGM PLAYER", why ? why : "Enabling on exit...", 1600, COLOR_YELLOW);
            }
        }
    } else if (s_tab == 3) {
        /* INPUT TAB (Turbo removed) */
        if (s_row == 0 && (delta || act)) {
            cfg->stick_mode = (cfg->stick_mode + (delta ? (STICK_DZ_COUNT + delta) : 1)) % STICK_DZ_COUNT;
            apply_input_to_cfg(cfg);
        } else if (s_row == 1 && (delta || act)) {
            cfg->swap_xo = !cfg->swap_xo;
            apply_input_to_cfg(cfg);
        } else if (s_row == 2 && (delta || act)) {
            cfg->swap_dpad = !cfg->swap_dpad;
            apply_input_to_cfg(cfg);
        } else if (s_row == 3) {
            /* XMB Analog Stick: X toggles, L/R resets wear diagnostics */
            if (act) {
                cfg->xmb_stick = !cfg->xmb_stick;
                apply_input_to_cfg(cfg);
            } else if (delta) {
                input_pro_reset_diag();
            }
        } else if (s_row == 4 && (delta || act)) {
            cfg->remap_preset = (cfg->remap_preset + (delta ? (REMAP_COUNT + delta) : 1)) % REMAP_COUNT;
            apply_input_to_cfg(cfg);
        }
    } else if (s_tab == 4) {
        /* GRAPHS TAB: Left/Right switches 1 MIN / 1 HOUR / DAY 24H */
        if (delta || act) {
            s_graph_scale = (s_graph_scale + (delta ? (GRAPH_SCALE_COUNT + delta) : 1)) % GRAPH_SCALE_COUNT;
        }
    } else if (s_tab == 5) {
        /* MODULES TAB: built-in toggles (rows 0..NEXUS_MOD_COUNT-1)
         * + dynamic external .prx rows (Mod Loader, static table, no malloc) */
        if (s_row < s_mod_scroll) s_mod_scroll = s_row;
        if (s_row >= s_mod_scroll + 6) s_mod_scroll = s_row - 5;
        if ((pressed & PSP_CTRL_TRIANGLE) && s_row >= NEXUS_MOD_COUNT) {
            int ext = s_row - NEXUS_MOD_COUNT;
            const char *mname = mod_display_name(ext);
#ifdef NEXUS_HOST_SIM
            int ok = mod_loader_toggle_autoload(ext);
            int aon = mod_loader_autoload_enabled(ext);
            hud_trigger_custom_toast(mname, ok == 1 ? (aon ? "AUTOSTART: ON" : "AUTOSTART: OFF") : "INI ERROR",
                                     1500, ok == 1 ? COLOR_GREEN : COLOR_RED);
#else
            if (mod_loader_request_autoload_toggle(ext) == 0) {
                int aon = !mod_loader_autoload_enabled(ext);
                hud_trigger_custom_toast(mname,
                    aon ? NX_TEXT(cfg->lang, "Autostart -> ON (on close)", "Автозапуск -> ВКЛ", "自動起動 -> ON")
                        : NX_TEXT(cfg->lang, "Autostart -> OFF (on close)", "Автозапуск -> ВЫКЛ", "自動起動 -> OFF"),
                    1500, COLOR_CYAN);
            }
#endif
            return;
        }
        if (delta || act) {
            if (s_row < NEXUS_MOD_COUNT) {
                uint32_t bit = (1u << (unsigned)s_row);
                if (ram_budget_low() && bit == NEXUS_MOD_GRAPHS) {
                    hud_trigger_custom_toast("LOW RAM",NX_TEXT(cfg->lang,"Paused","Приостановлено","オフ"),1400,COLOR_YELLOW);
                    return;
                }
                int now_on = !nexus_module_enabled(bit);
                nexus_module_set_enabled(bit, now_on);
                if (bit == NEXUS_MOD_GRAPHS) graphs_set_enabled(now_on);
                if (bit == NEXUS_MOD_OSD_VOL || bit == NEXUS_MOD_BRIGHTNESS) osd_pro_set_mode(cfg->osd_mode);
                const char *mname = nexus_module_name(s_row, cfg->lang);
                hud_trigger_custom_toast(mname,
                    now_on ? (nexus_module_needs_restart(s_row)
                            ? NX_TEXT(cfg->lang,"ON (Restart game)","ВКЛ (перезапуск)","オン (さいきどう)")
                            : NX_TEXT(cfg->lang,"Module ENABLED","Модуль включён","オン"))
                           : (nexus_module_needs_restart(s_row)
                            ? NX_TEXT(cfg->lang,"OFF (Restart game)","ВЫКЛ (перезапуск)","オフ (さいきどう)")
                            : NX_TEXT(cfg->lang,"Module DISABLED","Модуль выключен","オフ")),
                    1400, now_on ? COLOR_GREEN : COLOR_YELLOW);
            } else {
                /* External .prx row: only X persists a change. */
                if (!(pressed & PSP_CTRL_CROSS)) return;
                int ext = s_row - NEXUS_MOD_COUNT;
                const char *mname = mod_display_name(ext);
                const char *reason = mod_loader_restriction(ext);
#ifdef NEXUS_HOST_SIM
                unsigned before=nexus_toast_count();
                int was=mod_loader_loaded(ext);
                int ok=mod_loader_toggle(ext);
                int now_on=mod_loader_loaded(ext);
                if (before==nexus_toast_count() || ok==2)
                    hud_trigger_custom_toast(mname,
                        ok==2 ? "INI WRITE FAILED" :
                        ok ? (now_on ? "PRX LOADED" : "PRX UNLOADED") :
                        reason ? reason : was ? "PRX STOP FAILED" : ram_budget_low() ? "LOW RAM" : "PRX ERROR",
                        1500, ok==1 ? COLOR_GREEN : COLOR_RED);
#else
                int was = mod_loader_loaded(ext);
                if (reason) {
                    hud_trigger_custom_toast(mname, reason, 1500, COLOR_RED);
                } else if (mod_loader_request_toggle(ext) == 0) {
                    hud_trigger_custom_toast(mname,
                        was ? NX_TEXT(cfg->lang, "Unloads on close", "Выгрузится при выходе", "閉じて停止")
                            : NX_TEXT(cfg->lang, "Loads on close", "Загрузится при выходе", "閉じて読込"),
                        1500, COLOR_CYAN);
                } else {
                    hud_trigger_custom_toast(mname, "PRX ERROR", 1500, COLOR_RED);
                }
#endif
            }
        }
    } else if (s_tab == 6) {
        /* SYSTEM TAB */
        if (s_row == 0 && (delta || act)) {
            cfg->lang = (cfg->lang + NEXUS_LANG_COUNT + (delta ? delta : 1)) % NEXUS_LANG_COUNT;
            i18n_set_language((NexusLanguage)cfg->lang);
            nexus_config_request_save();
            hud_trigger_custom_toast(NX_TEXT(cfg->lang, "LANGUAGE / EN", "LANGUAGE / RU", "LANGUAGE / JP"),
                                     NX_TEXT(cfg->lang, "English UI active", "Русский интерфейс", "日本語に変更しました"), 1300, COLOR_CYAN);
        } else if (s_row == 1 && act) {
#ifndef NEXUS_HOST_SIM
            nexus_request_save_all();
#endif
            hud_trigger_custom_toast("SAVED", NX_TEXT(cfg->lang, "Queued (writes on close)", "В очереди (сохр. при выходе)", "終了時に保存"), 1600, COLOR_GREEN);
        } else if (s_row == 2 && act) {
            if (nexus_module_enabled(NEXUS_MOD_SCREENSHOT)) {
                screenshot_pro_request();
                hud_trigger_custom_toast("SCREENSHOT", NX_TEXT(cfg->lang, "Saving BMP to ms0:/PICTURE...", "Сохраняю BMP...", "BMPを保存中..."), 1600, COLOR_GREEN);
            } else {
                hud_trigger_custom_toast("SCREENSHOT", NX_TEXT(cfg->lang, "Enable in MODULES tab", "Включи в МОДУЛИ", "MODSで有効にしてください"), 1400, COLOR_YELLOW);
            }
        } else if (s_row == 3 && act) {
            /* Screenshot Gallery viewer (ms0:/PICTURE BMP files): VSH only so game FatMs I/O cannot deadlock */
#ifndef NEXUS_HOST_SIM
            if (!nexus_ext_is_vsh()) {
                hud_trigger_custom_toast("GALLERY", NX_TEXT(cfg->lang, "Available in XMB (VSH)", "Доступно в XMB (VSH)", "XMBのみ対応"), 1500, COLOR_YELLOW);
                return;
            }
#endif
            if (ram_budget_low()) {
                hud_trigger_custom_toast("LOW RAM",NX_TEXT(cfg->lang,"Gallery paused","Галерея отключена","ギャラリー オフ"),1600,COLOR_YELLOW);
                return;
            }
            gallery_open();
            if (gallery_is_open()) {
#ifndef NEXUS_HOST_SIM
                extern void nexus_set_overlay_active(int active);
                nexus_set_overlay_active(0);
#endif
            } else if (!ram_budget_low()) {
                hud_trigger_custom_toast("GALLERY", NX_TEXT(cfg->lang, "No BMP files in ms0:/PICTURE", "Нет BMP в ms0:/PICTURE", "ms0:/PICTUREにBMPなし"), 1400, COLOR_YELLOW);
            }
        } else if (s_row == 4) {
            if (delta) {
#ifndef NEXUS_HOST_SIM
                s_sel_reload = (s_sel_reload + HOT_RELOAD_COUNT + delta) % HOT_RELOAD_COUNT;
#else
                s_sel_reload = (s_sel_reload + 3 + delta) % 3;
#endif
            }
            if (act) {
#ifndef NEXUS_HOST_SIM
                nexus_request_hot_reload(s_sel_reload);
#endif
                hud_trigger_custom_toast("HOT RELOAD", NX_TEXT(cfg->lang, "Executing...", "Выполняется...", "実行中..."), 1300, COLOR_CYAN);
            }
        } else if (s_row == 5 && act) {
            nexus_config_init_defaults(cfg);
            i18n_set_language((NexusLanguage)cfg->lang);
            apply_input_to_cfg(cfg);
            osd_pro_set_mode(cfg->osd_mode);
            graphs_set_enabled(nexus_module_enabled(NEXUS_MOD_GRAPHS));
            hud_set_mode((HudMode)cfg->hud_mode);
            s_sel_mode = cfg->power_mode;
            hud_trigger_custom_toast("RESET", NX_TEXT(cfg->lang, "Safe defaults restored", "Безопасные настройки", "安全な初期設定に戻しました"), 1600, COLOR_YELLOW);
        } else if (s_row == 6 && act) {
            s_lcd_test_active = 1;
            s_lcd_test_step = 0;
            hud_trigger_custom_toast("LCD TEST", NX_TEXT(cfg->lang, "X/R = color, O = exit", "X/R - цвет, O - выход", "X/R: 色変更  O: 終了"), 1600, COLOR_CYAN);
        } else if (s_row == 7 && act) {
            /* BATTERY DOCTOR: one-shot deep battery report (Zero-IO: scePower only,
             * no fopen/malloc - safe even with Partition 1 nearly full) */
            int pct = scePowerGetBatteryLifePercent();
            int mv  = scePowerGetBatteryVolt();
            int tc  = scePowerGetBatteryTemp();
            int lt  = scePowerGetBatteryLifeTime();
            int chg = scePowerIsBatteryCharging();
            int rem = scePowerGetBatteryRemainCapacity(); /* mAh */
            int full = scePowerGetBatteryFullCapacity();  /* mAh, design capacity */
            int health = (full > 0) ? (rem * 100) / full : 0;
            /* Physics-based discharge current estimate: I = Q / t (zero extra IO) */
            int ma = 0;
            if (!chg && lt > 5 && rem > 0) {
                ma = (rem * 60) / lt;
                if (ma < 120) ma = 120;
                if (ma > 950) ma = 950;
            }
            char rep[48];
            u32 col;
            if (pct < 0) {
                snprintf(rep, sizeof(rep), "%s", "AC / No battery data");
                col = COLOR_YELLOW;
            } else if (health >= 80) {
                snprintf(rep, sizeof(rep), "%d%% %dmV %dC %s %d%%", pct, mv, tc, chg ? "CHG" : "DISH", health);
                col = COLOR_GREEN;
            } else if (health >= 60) {
                snprintf(rep, sizeof(rep), "%d%% %dmV %dC %s WORN %d%%", pct, mv, tc, chg ? "CHG" : "DISH", health);
                col = COLOR_YELLOW;
            } else {
                snprintf(rep, sizeof(rep), "%d%% %dmV %dC %s DEGRADED %d%%", pct, mv, tc, chg ? "CHG" : "DISH", health);
                col = COLOR_RED;
            }
            /* Voltage sanity line: Li-Ion cell window 3300-4200 mV (PSP-3000 battery) */
            char vln[48];
            u32 vcol;
            if (mv <= 0) {
                snprintf(vln, sizeof(vln), "%s", "Voltage: N/A (AC?)");
                vcol = COLOR_YELLOW;
            } else if (mv < 3300) {
                snprintf(vln, sizeof(vln), "%s: %dmV DEEP DISCHARGE!", NX_TEXT(cfg->lang, "Voltage", "Напряжение", "電圧"), mv);
                vcol = COLOR_RED;
            } else if (mv > 4200) {
                snprintf(vln, sizeof(vln), "%s: %dmV OVERVOLT?", NX_TEXT(cfg->lang, "Voltage", "Напряжение", "電圧"), mv);
                vcol = COLOR_RED;
            } else if (tc >= 45) {
                snprintf(vln, sizeof(vln), "%s: %dmV %dC HOT - stop load!", NX_TEXT(cfg->lang, "Voltage", "Напряжение", "電圧"), mv, tc);
                vcol = COLOR_YELLOW;
            } else if (tc <= 5) {
                snprintf(vln, sizeof(vln), "%s: %dmV %dC COLD - low cap", NX_TEXT(cfg->lang, "Voltage", "Напряжение", "電圧"), mv, tc);
                vcol = COLOR_YELLOW;
            } else {
                snprintf(vln, sizeof(vln), "%s: %dmV %dC OK", NX_TEXT(cfg->lang, "Voltage", "Напряжение", "電圧"), mv, tc);
                vcol = COLOR_GREEN;
            }
            hud_trigger_custom_toast("BATTERY DOCTOR", rep, 2600, col);
            hud_trigger_custom_toast("BATTERY DOCTOR", vln, 2600, vcol);
            char sub[48];
            if (lt > 0) {
                snprintf(sub, sizeof(sub), "%s: ~%dh %02dm  %dmAh/%dmAh",
                         NX_TEXT(cfg->lang, "Runtime", "Остаток", "残り"), lt / 60, lt % 60, rem, full);
            } else {
                snprintf(sub, sizeof(sub), "%s: %dmAh / %dmAh",
                         NX_TEXT(cfg->lang, "Capacity", "Ёмкость", "容量"), rem, full);
            }
            hud_trigger_custom_toast("BATTERY DOCTOR", sub, 2600, COLOR_CYAN);
            /* Current draw line: measured estimate or charge current */
            char iln[48];
            if (chg) {
                snprintf(iln, sizeof(iln), "%s: %s %dmAh", NX_TEXT(cfg->lang, "Current", "Ток", "電流"), "CHG", rem);
            } else if (ma > 0) {
                snprintf(iln, sizeof(iln), "%s: ~%dmA  %dmW", NX_TEXT(cfg->lang, "Current", "Ток", "電流"), ma, (ma * mv) / 1000);
            } else {
                snprintf(iln, sizeof(iln), "%s: N/A", NX_TEXT(cfg->lang, "Current", "Ток", "電流"));
            }
            hud_trigger_custom_toast("BATTERY DOCTOR", iln, 2600, COLOR_CYAN);
        } else if (s_row == 8 && act) {
            /* Per-Game Profile save (game_profiles backend).
             * Disk I/O here is safe: menu worker thread, never a hot-loop hook. */
            if (game_profiles_save(fps_unlock_get_game_id())) {
                hud_trigger_custom_toast("PROFILE SAVED", NX_TEXT(cfg->lang, "Game profile saved", "Профиль игры сохранён", "ゲーム設定を保存しました"), 1600, COLOR_GREEN);
            } else {
                hud_trigger_custom_toast("PROFILE FAIL", NX_TEXT(cfg->lang, "ms0: write failed", "Ошибка записи ms0:/seplugins", "ms0: 書き込み失敗"), 1800, COLOR_RED);
            }
        }
    }

    if (pressed & PSP_CTRL_START) {
#ifndef NEXUS_HOST_SIM
        nexus_config_save(cfg);
        graphs_save_day();
        auto_tuner_save_manual(cfg->power_mode, fps_unlock_get_mode());
#endif
        hud_trigger_custom_toast("NEXUS PRO", "Config + Day Graphs saved", 1600, COLOR_GREEN);
    }
}

/* ============================================================================
 * Worker Menu Snapshot
 * ============================================================================ */

typedef struct {
    int  tab;
    int  row;
    int  lang;
    int  theme_id;
    int  is_vsh;
    int  fps_int;
    int  fps_low;
    int  ft_ms10;
    int  cpu_mhz;
    int  bus_mhz;
    int  vcore;
    int  batt_pct;
    int  batt_mv;
    int  batt_temp;
    int  batt_ma;
    int  batt_mw;
    int  batt_rem_mah;
    int  batt_full_mah;
    int  batt_health_pct;
    int  batt_charging;
    int  batt_life_min;
    int  brt_step;
    int  brt_pct;
    int  vol_step;
    int  hud_mode;
    int  hud_pos;
    int  hud_opacity;
    int  osd_mode;
    int  graphs_enabled;
    int  graph_scale;
    int  power_mode_sel;
    int  power_mode_act;
    int  cal_ok;
    int  cal_cpu;
    int  cal_bus;
    int  thermal_guard;
    int  guard_state;
    int  fps_mode;
    int  fps_cap;
    int  fps_guarded;
    int  stick_mode;
    int  swap_xo;
    int  swap_dpad;
    int  xmb_stick;
    int  remap_preset;
    int  night_rider;
    uint32_t enabled_modules;
    int  mod_scroll;
    int  reload_sel;
    u32  session_sec;
    int  free_p1_kb;
    int  free_p2_kb;
    char game_id[16];
    char guard_str[24];
    char reload_str[24];
    char fps_str[24];
    char playtime_str[20];
    char league_str[24];
    char shader_val[24];
    char aa_val[24];
    char fx_val[24];
    char fx_tier_val[24];
    int  fx_active;
    char audio3d_val[24];
    int  bgm_loaded;
    InputLiveState stick;
    u16  ft_hist[HUD_FT_HIST_LEN];
    int  ft_head;
    u32  anim_tick;
} MenuSnap;

static MenuSnap s_snapshots[2]; /* Double-buffered snapshot: worker writes slot^1, VSH/worker reads slot. */

void dashboard_prepare(int slot) {
    MenuSnap *s = &s_snapshots[slot & 1];
    NexusConfig *cfg = nexus_config_get();
    HudStats st;
    hud_get_stats(&st);

    s_anim_tick++;
    s->tab            = s_tab;
    s->row            = s_row;
    s->lang           = cfg->lang;
    s->theme_id       = cfg->ui_theme;
    s->is_vsh         = st.is_vsh;
    s->fps_int        = (st.fps_x10 + 5) / 10;
    s->fps_low        = st.fps_low_int;
    s->ft_ms10        = st.frametime_ms10;
    s->cpu_mhz        = st.cpu_mhz;
    s->bus_mhz        = st.bus_mhz;
    s->batt_pct       = st.batt_pct;
    s->batt_mv        = st.batt_mv;
    s->batt_temp      = st.batt_temp;
    s->batt_ma        = st.batt_ma;
    s->batt_mw        = st.batt_mw;
    s->batt_rem_mah   = st.batt_rem_mah;
    s->batt_full_mah  = st.batt_full_mah;
    s->batt_health_pct = st.batt_health_pct;
    s->batt_charging  = st.batt_charging;
    s->batt_life_min  = st.batt_life_min;
    s->vol_step       = hud_get_volume();
    s->hud_mode       = (int)hud_get_mode();
    s->hud_pos        = cfg->hud_pos;
    s->hud_opacity    = cfg->hud_opacity;
    s->osd_mode       = cfg->osd_mode;
    s->graphs_enabled = cfg->graphs_enabled;
    s->graph_scale    = s_graph_scale;
    s->power_mode_sel = s_sel_mode;
    s->power_mode_act = cfg->power_mode;
    nexus_get_calibrated_max(&s->cal_cpu, &s->cal_bus, &s->cal_ok);
    s->thermal_guard  = cfg->thermal_guard;
    s->fps_cap        = cfg->fps_cap2; /* v2: menu shows Smart cap2 schedule */
    s->stick_mode      = cfg->stick_mode;
    s->swap_xo         = cfg->swap_xo;
    s->swap_dpad       = cfg->swap_dpad;
    s->xmb_stick       = cfg->xmb_stick;
    s->remap_preset    = cfg->remap_preset;
    s->night_rider     = cfg->night_rider;
    s->enabled_modules = cfg->enabled_modules;
    if (ram_budget_low()) s->enabled_modules &= ~NEXUS_MOD_GRAPHS;
    s->mod_scroll      = s_mod_scroll;
    s->reload_sel      = s_sel_reload;
    s->session_sec    = st.session_sec;
    s->anim_tick      = s_anim_tick;

    /* DISPLAY tab inline GE Shader & AA readout (from nexus_shaders.prx when loaded) */
    if (s->is_vsh) {
        snprintf(s->shader_val, sizeof(s->shader_val), "%s", NX_TEXT(s->lang, "GAME ONLY", "В ИГРЕ", "ゲームのみ"));
        snprintf(s->aa_val, sizeof(s->aa_val), "%s", NX_TEXT(s->lang, "GAME ONLY", "В ИГРЕ", "ゲームのみ"));
    } else {
        int suid = ensure_shaders_uid(0, NULL);
        char slbl[64], sval[64];
        if (suid >= 0 && nexus_panel_call(suid, 0, NX_PANEL_READ, s->lang, slbl, sval) == 0)
            snprintf(s->shader_val, sizeof(s->shader_val), "%.22s", sval);
        else
            snprintf(s->shader_val, sizeof(s->shader_val), "OFF");
        if (suid >= 0 && nexus_panel_call(suid, 1, NX_PANEL_READ, s->lang, slbl, sval) == 0)
            snprintf(s->aa_val, sizeof(s->aa_val), "%.22s", sval);
        else
            snprintf(s->aa_val, sizeof(s->aa_val), "OFF");
    }
    {
        int auid = ensure_mod_uid("nexus_audio3d", 0, NULL);
        char albl[64], aval[64];
        if (auid >= 0 && nexus_panel_call(auid, 0, NX_PANEL_READ, s->lang, albl, aval) == 0)
            snprintf(s->audio3d_val, sizeof(s->audio3d_val), "%.22s", aval);
        else
            snprintf(s->audio3d_val, sizeof(s->audio3d_val), "OFF");
        s->bgm_loaded = (ensure_mod_uid("nexus_bgm", 0, NULL) >= 0) ? 1 : 0;
        if (s->tab == 1) {
            int fuid = ensure_mod_uid("ambient_fx", 0, NULL);
            char flbl[64], fval[64];
            if (fuid >= 0 && nexus_panel_call(fuid, 0, NX_PANEL_READ, s->lang, flbl, fval) == 0) {
                snprintf(s->fx_val, sizeof(s->fx_val), "%.22s", fval);
                s->fx_active = (strcmp(fval, "OFF") != 0 && strcmp(fval, "Выкл") != 0);
            } else {
                snprintf(s->fx_val, sizeof(s->fx_val), "OFF");
                s->fx_active = 0;
            }
            s_fx_active = s->fx_active;
            if (fuid >= 0 && s->fx_active && nexus_panel_call(fuid, 1, NX_PANEL_READ, s->lang, flbl, fval) == 0)
                snprintf(s->fx_tier_val, sizeof(s->fx_tier_val), "%.22s", fval);
            else
                snprintf(s->fx_tier_val, sizeof(s->fx_tier_val), "LITE");
        }
    }

    input_pro_get_live(&s->stick);
    hud_get_frametime_hist(s->ft_hist, &s->ft_head);

#ifndef NEXUS_HOST_SIM
    OcDriverStatus ds;
    s->vcore = (oc_driver_get_status(&ds) == OC_OK && ds.vcore_supported) ? ds.vcore_current : 0;
    s->brt_step      = brightness_get_step11();
    s->brt_pct       = brightness_get_level();
    s->guard_state   = auto_tuner_get_guard_state();
    s->fps_mode      = (int)fps_unlock_get_mode();
    s->fps_guarded = fps_unlock_guarded();
    s->free_p1_kb  = (int)(ram_budget_free_part(1) / 1024u);
    s->free_p2_kb  = (int)(ram_budget_free() / 1024u);
    snprintf(s->game_id, sizeof(s->game_id), "%s", fps_unlock_get_game_id());
    snprintf(s->guard_str, sizeof(s->guard_str), "%s", auto_tuner_status_text());
    snprintf(s->reload_str, sizeof(s->reload_str), "%s", hot_reload_action_name(s_sel_reload));
    snprintf(s->fps_str, sizeof(s->fps_str), "%s", fps_unlock_mode_name((FpsUnlockMode)s->fps_mode));
    playtime_format_str(playtime_get_current_sec(), s->playtime_str, (int)sizeof(s->playtime_str));
    snprintf(s->league_str, sizeof(s->league_str), "%s Lv%d",
             playtime_get_rank(), playtime_get_level());
#else
    s->vcore         = s_sim_vcore;
    snprintf(s->playtime_str, sizeof(s->playtime_str), "12h 40m");
    snprintf(s->league_str, sizeof(s->league_str), "HACKER Lv12");
    /* Reverse-sync: LCD slider must always match the OSD toast brightness */
    if (cfg->brightness_step >= 1 && cfg->brightness_step <= 11) {
        s_sim_brt = cfg->brightness_step;
    }
    s->brt_step      = s_sim_brt;
    s->brt_pct       = s_sim_brt * 10;
    s->guard_state   = 0;
    s->fps_mode      = s_sim_fps_mode;
    s->fps_guarded = 0;
    s->free_p1_kb  = 320;
    s->free_p2_kb  = s_sim_free_kb;
    snprintf(s->game_id, sizeof(s->game_id), "ULJM05681");
    snprintf(s->guard_str, sizeof(s->guard_str), "%s", cfg->power_mode == NEXUS_POWER_SMART ? "DYNAMIC ACTIVE" : "SAFE LOCKED");
    snprintf(s->reload_str, sizeof(s->reload_str), "%s", sim_reload_name(s_sel_reload));
    snprintf(s->fps_str, sizeof(s->fps_str), "%s", sim_fps_name(s->fps_mode));
#endif
}

/* ============================================================================
 * Commercial UI Rendering Helpers
 * ============================================================================ */

static void draw_row_card(int x, int y, int w, int h, int selected, const NexusTheme *th) {
    if (selected) {
        renderer_fill_round_rect_grad_v(x, y, w, h, 6, th->card_sel_top, th->card_sel_bot);
        renderer_draw_round_rect(x, y, w, h, 6, th->border_hi);
        renderer_fill_round_rect(x + 3, y + 4, 3, h - 8, 1, th->accent);
    } else {
        renderer_fill_round_rect(x, y, w, h, 6, th->card_bg);
        renderer_draw_round_rect(x, y, w, h, 6, th->border);
    }
}

static void draw_row_selector(int x, int y, int w, int h, int sel, const char *label, const char *val, const NexusTheme *th) {
    draw_row_card(x, y, w, h, sel, th);
    renderer_draw_text_font(x + 12, y + 6, label, sel ? th->text_main : th->text_dim, NEXUS_FONT_BODY);
    int vw = renderer_get_text_width_font(val, NEXUS_FONT_BODY);
    u32 vc = sel ? th->accent : th->text_main;
    renderer_draw_text_font(x + w - vw - 12, y + 6, val, vc, NEXUS_FONT_BODY);
}

static void draw_row_toggle(int x, int y, int w, int h, int sel, const char *label, int on, const NexusTheme *th) {
    draw_row_card(x, y, w, h, sel, th);
    renderer_draw_text_font(x + 12, y + 6, label, sel ? th->text_main : th->text_dim, NEXUS_FONT_BODY);
    renderer_draw_toggle(x + w - 38, y + (h - 14) / 2, on, th->accent);
}

static void draw_row_slider(int x, int y, int w, int h, int sel, const char *label, int val, int max_v, const char *tag, const NexusTheme *th) {
    draw_row_card(x, y, w, h, sel, th);
    renderer_draw_text_font(x + 12, y + 6, label, sel ? th->text_main : th->text_dim, NEXUS_FONT_BODY);
    renderer_draw_slider(x + w - 126, y + (h - 6) / 2, 78, 6, val, max_v, th->accent, COLOR_RGBA(38, 46, 64, 255));
    int tw = renderer_get_text_width_font(tag, NEXUS_FONT_MICRO);
    renderer_draw_text_font(x + w - tw - 10, y + 7, tag, sel ? th->accent : th->text_main, NEXUS_FONT_MICRO);
}

static void draw_row_action(int x, int y, int w, int h, int sel, const char *label, const char *badge, const NexusTheme *th) {
    draw_row_card(x, y, w, h, sel, th);
    renderer_draw_text_font(x + 12, y + 6, label, sel ? th->text_main : th->text_dim, NEXUS_FONT_BODY);
    int bw = renderer_get_text_width_font(badge, NEXUS_FONT_MICRO) + 14;
    renderer_draw_pill(x + w - bw - 8, y + 5, bw, 16, sel ? th->accent : th->accent_soft,
                       th->accent, badge, sel ? COLOR_BLACK : th->accent, NEXUS_FONT_MICRO);
}

/* ============================================================================
 * Right-Side Contextual Live Telemetry Cards
 * ============================================================================ */

static void draw_wrapped_micro(int x, int y, int max_w, int lines, const char *desc, u32 col) {
    for (int line = 0; line < lines && *desc; ++line) {
        char part[80];
        unsigned n = 0, space = 0;
        while (desc[n]) {
            unsigned next = n + 1;
            while ((desc[next] & 0xc0) == 0x80) ++next;
            if (next >= sizeof(part)) break;
            memcpy(part + n, desc + n, next - n);
            part[next] = 0;
            if (renderer_get_text_width_font(part, NEXUS_FONT_MICRO) > max_w) {
                if (space) n = space;
                break;
            }
            if (desc[n] == ' ') space = n;
            n = next;
        }
        part[n] = 0;
        renderer_draw_text_font(x, y + 13 * line, part, col, NEXUS_FONT_MICRO);
        desc += n;
        while (*desc == ' ') ++desc;
    }
}

static void draw_right_card(const MenuSnap *s, const NexusTheme *th, int rx, int ry, int rw, int rh) {
    renderer_fill_round_rect(rx, ry, rw, rh, 8, th->card_bg);
    renderer_draw_round_rect(rx, ry, rw, rh, 8, th->border);

    char buf[48];
    if (s->tab == 0) {
        /* PERF LIVE TELEMETRY + SPARKLINE */
        renderer_draw_text_font(rx + 10, ry + 8, NX_TEXT(s->lang,"LIVE TELEMETRY","ТЕЛЕМЕТРИЯ","モニター"), th->accent, NEXUS_FONT_MICRO);
        renderer_draw_line(rx + 8, ry + 21, rx + rw - 8, ry + 21, th->border);

        snprintf(buf, sizeof(buf), "%d / %d MHz", s->cpu_mhz, s->bus_mhz);
        renderer_draw_text_font(rx + 10, ry + 26, "CPU / BUS", th->text_dim, NEXUS_FONT_MICRO);
        renderer_draw_text_font(rx + 10, ry + 37, buf, th->text_main, NEXUS_FONT_BODY);

        snprintf(buf, sizeof(buf), "0x%X  (%s)", s->vcore ? s->vcore : 0x500, nexus_power_mode_name(s->power_mode_act));
        renderer_draw_text_font(rx + 10, ry + 54, "VCORE / ACTIVE", th->text_dim, NEXUS_FONT_MICRO);
        renderer_draw_text_font(rx + 10, ry + 65, buf, th->ok, NEXUS_FONT_BODY);

        renderer_draw_text_font(rx + 10, ry + 82, NX_TEXT(s->lang,"GOVERNOR","РЕГУЛЯТОР","クロックせいぎょ"), th->text_dim, NEXUS_FONT_MICRO);
        renderer_draw_text_font(rx + 10, ry + 93, s->guard_str,
                                s->guard_state ? th->warn : th->accent, NEXUS_FONT_MICRO);

        /* Frametime Sparkline + 1% Low */
        snprintf(buf, sizeof(buf), "%d.%dms  1%%Low:%d", s->ft_ms10 / 10, s->ft_ms10 % 10, s->fps_low);
        renderer_draw_text_font(rx + 10, ry + 108, buf, th->text_dim, NEXUS_FONT_MICRO);
        renderer_fill_round_rect(rx + 8, ry + 120, rw - 16, 30, 4, COLOR_RGBA(8, 12, 20, 255));
        renderer_draw_sparkline(rx + 10, ry + 122, rw - 20, 26, s->ft_hist, HUD_FT_HIST_LEN, s->ft_head, th->accent);
    } else if (s->tab == 1) {
        /* DISPLAY THEME & HUD POSITION PREVIEW */
        renderer_draw_text_font(rx + 10, ry + 8, NX_TEXT(s->lang,"THEME PREVIEW","ПРЕВЬЮ ТЕМЫ","テーマ"), th->accent, NEXUS_FONT_MICRO);
        renderer_draw_line(rx + 8, ry + 21, rx + rw - 8, ry + 21, th->border);

        renderer_draw_text_font(rx + 10, ry + 27, th->name, th->text_main, NEXUS_FONT_BODY);
        /* Palette swatches */
        u32 swatches[4] = { th->accent, th->card_sel_top, th->ok, th->warn };
        for (int i = 0; i < 4; i++) {
            renderer_fill_round_rect(rx + 10 + i * 28, ry + 45, 22, 14, 4, swatches[i]);
            renderer_draw_round_rect(rx + 10 + i * 28, ry + 45, 22, 14, 4, th->border);
        }

        /* Mini screen showing HUD anchor (6 positions: corners + top/bot center) */
        renderer_draw_text_font(rx + 10, ry + 68, NX_TEXT(s->lang,"HUD ANCHOR","ПОЗИЦИЯ HUD","HUD のいち"), th->text_dim, NEXUS_FONT_MICRO);
        int sx = rx + 14, sy = ry + 82, sw = rw - 28, sh = 56;
        renderer_fill_round_rect(sx, sy, sw, sh, 5, COLOR_RGBA(8, 11, 18, 255));
        renderer_draw_round_rect(sx, sy, sw, sh, 5, th->border);
        int pw = (s->hud_mode == HUD_MODE_FPS_ONLY) ? 20 : 32;
        int px;
        if (s->hud_pos == HUD_POS_TOP_LEFT || s->hud_pos == HUD_POS_BOT_LEFT) px = sx + 5;
        else if (s->hud_pos == HUD_POS_TOP_CENTER || s->hud_pos == HUD_POS_BOT_CENTER) px = sx + (sw - pw) / 2;
        else px = sx + sw - pw - 5;
        int py = (s->hud_pos == HUD_POS_BOT_LEFT || s->hud_pos == HUD_POS_BOT_CENTER || s->hud_pos == HUD_POS_BOT_RIGHT)
                 ? (sy + sh - 17) : (sy + 5);
        if (s->hud_mode != HUD_MODE_OFF) {
            u8 opa = nexus_hud_opacity_alpha(s->hud_opacity);
            u32 pc = (th->accent & 0x00FFFFFFu) | ((u32)opa << 24);
            renderer_fill_round_rect(px, py, pw, 12, 3, pc);
        }
        renderer_draw_text_font(rx + 10, ry + 142, hud_pos_name(s->hud_pos), th->text_dim, NEXUS_FONT_MICRO);
    } else if (s->tab == 2) {
        /* VOLUME SYNC CARD */
        renderer_draw_text_font(rx + 10, ry + 8, "AUDIO & VOL SYNC", th->accent, NEXUS_FONT_MICRO);
        renderer_draw_line(rx + 8, ry + 21, rx + rw - 8, ry + 21, th->border);
        snprintf(buf, sizeof(buf), "%d / 30", s->vol_step);
        renderer_draw_text_font(rx + 10, ry + 32, buf, th->text_main, NEXUS_FONT_TITLE);
        renderer_draw_text_font(rx + 10, ry + 58, "30-step Sony OSD sync", th->text_dim, NEXUS_FONT_MICRO);
        renderer_draw_text_font(rx + 10, ry + 86, "3D DSP -> MODS PRX:", th->text_dim, NEXUS_FONT_MICRO);
        renderer_draw_text_font(rx + 10, ry + 100, "nexus_audio3d.prx", th->accent, NEXUS_FONT_MICRO);
        snprintf(buf, sizeof(buf), "VOL SYNC: %d/30", s->vol_step);
        renderer_draw_text_font(rx + 10, ry + 142, buf, th->ok, NEXUS_FONT_MICRO);
    } else if (s->tab == 3) {
        /* LIVE ANALOG STICK RADAR */
        renderer_draw_text_font(rx + 10, ry + 8, NX_TEXT(s->lang,"STICK RADAR","РАДАР СТИКА","スティック"), th->accent, NEXUS_FONT_MICRO);
        renderer_draw_line(rx + 8, ry + 21, rx + rw - 8, ry + 21, th->border);

        int cx = rx + rw / 2;
        int cy = ry + 72;
        int rad = 40;
        renderer_fill_circle(cx, cy, rad, COLOR_RGBA(8, 12, 20, 255));
        renderer_draw_circle(cx, cy, rad, th->border);
        renderer_draw_line(cx - rad + 4, cy, cx + rad - 4, cy, COLOR_RGBA(40, 50, 70, 255));
        renderer_draw_line(cx, cy - rad + 4, cx, cy + rad - 4, COLOR_RGBA(40, 50, 70, 255));

        /* Deadzone ring */
        int dz_r = (s->stick_mode == STICK_DZ_10) ? 5 :
                   (s->stick_mode == STICK_DZ_20) ? 10 :
                   (s->stick_mode == STICK_DZ_30) ? 15 : 0;
        if (dz_r > 0) {
            renderer_draw_circle(cx, cy, dz_r, th->warn);
        }

        /* Raw dot (gray) + Filtered dot (accent) */
        int rdx = (((int)s->stick.raw_x - 128) * (rad - 4)) / 128;
        int rdy = (((int)s->stick.raw_y - 128) * (rad - 4)) / 128;
        int odx = (((int)s->stick.out_x - 128) * (rad - 4)) / 128;
        int ody = (((int)s->stick.out_y - 128) * (rad - 4)) / 128;
        renderer_fill_circle(cx + rdx, cy + rdy, 3, COLOR_GRAY);
        renderer_fill_circle(cx + odx, cy + ody, 4, th->accent);

        snprintf(buf, sizeof(buf), "RAW: %d, %d", (int)s->stick.raw_x, (int)s->stick.raw_y);
        renderer_draw_text_font(rx + 10, ry + 122, buf, th->text_dim, NEXUS_FONT_MICRO);
        snprintf(buf, sizeof(buf), "OUT: %d, %d", (int)s->stick.out_x, (int)s->stick.out_y);
        renderer_draw_text_font(rx + 10, ry + 136, buf, th->ok, NEXUS_FONT_MICRO);
    } else if (s->tab == 5) {
        if (s->row >= NEXUS_MOD_COUNT) {
            int ext = s->row-NEXUS_MOD_COUNT;
            int uid = mod_loader_uid(ext);
            const char *why=mod_loader_restriction(ext);
            const char *why_ui = why;
            if (why && s->lang == 1) {
                if (!strcmp(why, "GAME only")) why_ui = "Только в игре";
                else if (!strcmp(why, "VSH only")) why_ui = "Только в XMB";
                else if (!strcmp(why, "64 MB required")) why_ui = "Нужно 64 МБ ОЗУ";
            } else if (why && s->lang == 2) {
                if (!strcmp(why, "GAME only")) why_ui = "ゲームのみ対応";
                else if (!strcmp(why, "VSH only")) why_ui = "XMBのみ対応";
                else if (!strcmp(why, "64 MB required")) why_ui = "64MB必須";
            }
            renderer_draw_text_font(rx+10,ry+8,mod_display_name(ext),th->accent,NEXUS_FONT_BODY);
            renderer_draw_line(rx+8,ry+23,rx+rw-8,ry+23,th->border);
            draw_wrapped_micro(rx+10,ry+30,rw-18,3,mod_loader_desc(ext, s->lang),th->text_dim);
            renderer_draw_text_font(rx+10,ry+76,why_ui ? why_ui : uid>=0 ? NX_TEXT(s->lang,"[X] Unload","[X] Выгрузить","[X] アンロード")
                : NX_TEXT(s->lang,"[X] Load","[X] Загрузить","[X] ロード"),why ? th->warn : th->text_main,NEXUS_FONT_BODY);
            if (nexus_panel_rows(uid, NULL, 0))
                renderer_draw_text_font(rx+10,ry+96,NX_TEXT(s->lang,"[SQUARE] Panel","[SQUARE] Настройки","[SQUARE] パネル"),th->ok,NEXUS_FONT_BODY);
            snprintf(buf,sizeof(buf),"%.4s / PRX",mod_loader_path(ext));
            renderer_draw_text_font(rx+10,ry+136,buf,th->text_dim,NEXUS_FONT_MICRO);
            return;
        }
        /* MODULES INFO CARD */
        int lang = s->lang;
        int idx = (s->row >= 0 && s->row < NEXUS_MOD_COUNT) ? s->row : 0;
        int on = (s->enabled_modules & (1u << (unsigned)idx)) != 0u;
        renderer_draw_text_font(rx + 10, ry + 8, NX_TEXT(lang, "MODULE INFO", "О МОДУЛЕ", "モジュール情報"), th->accent, NEXUS_FONT_MICRO);
        renderer_draw_line(rx + 8, ry + 21, rx + rw - 8, ry + 21, th->border);

        renderer_draw_text_font(rx + 10, ry + 28, nexus_module_name(idx, lang), th->text_main, NEXUS_FONT_BODY);
        renderer_draw_pill(rx + 10, ry + 46, 56, 14, on ? th->accent_soft : th->card_bg,
                           on ? th->ok : th->border, on ? "ACTIVE" : "OFF",
                           on ? th->ok : th->text_dim, NEXUS_FONT_MICRO);

        draw_wrapped_micro(rx+10,ry+68,rw-18,2,nexus_module_desc(idx, lang),th->text_dim);

        if (nexus_module_needs_restart(idx)) {
            renderer_draw_text_font(rx + 10, ry + 100, NX_TEXT(lang, "Restart game/VSH!", "Нужен перезапуск!", "ゲーム/VSHの再起動が必要"), th->warn, NEXUS_FONT_MICRO);
        } else {
            renderer_draw_text_font(rx + 10, ry + 100, NX_TEXT(lang, "Instant toggle", "Применится сразу", "すぐに反映"), th->ok, NEXUS_FONT_MICRO);
        }

        renderer_draw_line(rx + 8, ry + 118, rx + rw - 8, ry + 118, th->border);
        renderer_draw_text_font(rx + 10, ry + 124, NX_TEXT(lang, "CORE (ALWAYS ON):", "ЯДРО (ВСЕГДА ВКЛ):", "コア (常に有効):"), th->text_dim, NEXUS_FONT_MICRO);
        renderer_draw_text_font(rx + 10, ry + 137, "OC & Power + UI", th->accent, NEXUS_FONT_MICRO);
    } else {
        /* SYSTEM HARDWARE & SESSION INFO */
        renderer_draw_text_font(rx + 10, ry + 8, NX_TEXT(s->lang,"HARDWARE INFO","СИСТЕМА","システム"), th->accent, NEXUS_FONT_MICRO);
        renderer_draw_line(rx + 8, ry + 21, rx + rw - 8, ry + 21, th->border);

        snprintf(buf,sizeof(buf),"PSP %02dg / %d MB",ram_budget_model(),ram_budget_model()==1 ? 32 : 64);
        renderer_draw_text_font(rx + 10, ry + 26, buf, th->text_main, NEXUS_FONT_BODY);
        snprintf(buf, sizeof(buf), "ID: %s", s->game_id);
        renderer_draw_text_font(rx + 10, ry + 42, buf, th->accent, NEXUS_FONT_MICRO);

        snprintf(buf, sizeof(buf), "Batt: %dmV  %d\xC2\xB0" "C", s->batt_mv, s->batt_temp);
        renderer_draw_text_font(rx + 10, ry + 58, buf, th->text_main, NEXUS_FONT_MICRO);

        snprintf(buf, sizeof(buf), "P1:%dK  P2:%dK", s->free_p1_kb, s->free_p2_kb);
        renderer_draw_text_font(rx + 10, ry + 74, buf, s->free_p1_kb < 16 ? th->warn : th->ok, NEXUS_FONT_MICRO);

        u32 mins = s->session_sec / 60u;
        u32 secs = s->session_sec % 60u;
        if (s->batt_life_min > 0) {
            snprintf(buf, sizeof(buf), "Est: ~%dh %02dm  (%02u:%02u)",
                     s->batt_life_min / 60, s->batt_life_min % 60, (unsigned)mins, (unsigned)secs);
        } else {
            snprintf(buf, sizeof(buf), "Session: %02u:%02u", (unsigned)mins, (unsigned)secs);
        }
        renderer_draw_text_font(rx + 10, ry + 90, buf, th->text_dim, NEXUS_FONT_MICRO);

        renderer_draw_line(rx + 8, ry + 106, rx + rw - 8, ry + 106, th->border);
        if (!s->is_vsh && s->playtime_str[0]) {
            snprintf(buf, sizeof(buf), "Played: %s", s->playtime_str);
            renderer_draw_text_font(rx + 10, ry + 112, buf, th->accent, NEXUS_FONT_MICRO);
        } else {
            renderer_draw_text_font(rx + 10, ry + 112, nexus_storage(), th->text_dim, NEXUS_FONT_MICRO);
        }
        /* NEXUS LEAGUE rank line (VOL11 sec 2.1), RU/EN */
        snprintf(buf, sizeof(buf), "%s: %s", NX_TEXT(s->lang, "LEAGUE", "ЛИГА", "リーグ"), s->league_str);
        renderer_draw_text_font(rx + 10, ry + 126, buf, th->ok, NEXUS_FONT_MICRO);
        renderer_draw_text_font(rx + 10, ry + 140, ram_budget_low() ? "LOW RAM" : "NexusBridge v2", th->text_dim, NEXUS_FONT_MICRO);
    }
}

void dashboard_render(int slot) {
    if (s_lcd_test_active) {
        lcd_test_render();
        return;
    }
    if (gallery_is_open()) {
        gallery_render();
        return;
    }
    const MenuSnap *s = &s_snapshots[slot & 1];
    const NexusTheme *th = renderer_get_theme(s->theme_id);
    const int wx = 14, wy = 12, ww = 452, wh = 248;

    /* 1. Panel drop shadow + Rounded gradient body (write-only opaque center for 60Hz pause stability) */
    renderer_draw_shadow_round_rect(wx, wy, ww, wh, 10, 3, 120);
    renderer_fill_round_rect_grad_v(wx, wy, ww, wh, 10, th->bg_top, th->bg_bot);
    renderer_draw_round_rect(wx, wy, ww, wh, 10, th->border_hi);

    /* 2. Header Bar */
    renderer_draw_text_font(wx + 14, wy + 8, "NEXUS PRO", th->accent, NEXUS_FONT_TITLE);
    renderer_draw_pill(wx + 94, wy + 9, 34, 14, th->accent_soft, th->accent, "v4.0", th->accent, NEXUS_FONT_MICRO);
    renderer_draw_pill(wx + 134, wy + 9, 68, 14, th->card_bg, th->border,
                       s->is_vsh ? "XMB / VSH" : s->game_id, th->text_dim, NEXUS_FONT_MICRO);

    /* Top-right live status strip */
    char top_stat[32];
    u32 fps_col = (s->fps_int >= 55) ? th->ok : (s->fps_int >= 28 ? th->warn : th->err);
    snprintf(top_stat, sizeof(top_stat), "%d FPS", s->fps_int);
    renderer_draw_pill(wx + ww - 166, wy + 9, 48, 14, th->card_bg, fps_col, top_stat, fps_col, NEXUS_FONT_MICRO);
    snprintf(top_stat, sizeof(top_stat), "%dMHz", s->cpu_mhz);
    renderer_draw_pill(wx + ww - 112, wy + 9, 50, 14, th->card_bg, th->border, top_stat, th->text_main, NEXUS_FONT_MICRO);
    renderer_draw_battery_icon(wx + ww - 56, wy + 12, s->batt_pct, s->batt_charging ? th->ok : th->text_dim);
    if (s->batt_charging) renderer_draw_battery_charging_bolt(wx + ww - 56, wy + 12);
    snprintf(top_stat, sizeof(top_stat), "%d%%", s->batt_pct);
    renderer_draw_text_font(wx + ww - 34, wy + 10, top_stat, s->batt_charging ? th->ok : th->text_main, NEXUS_FONT_MICRO);

    /* 3. Tab Bar (7 tabs with L/R pills) */
    int ty = wy + 30;
    renderer_draw_pill(wx + 10, ty + 2, 16, 16, th->card_bg, th->border, "L", th->text_dim, NEXUS_FONT_MICRO);
    int tab_w = 53;
    int tab_x0 = wx + 31;
    for (int i = 0; i < NEXUS_TAB_COUNT; i++) {
        int tx = tab_x0 + i * (tab_w + 3);
        int active = (i == s->tab);
        if (active) {
            renderer_fill_round_rect_grad_v(tx, ty, tab_w, 20, 6, th->card_sel_top, th->card_sel_bot);
            renderer_draw_round_rect(tx, ty, tab_w, 20, 6, th->accent);
        } else {
            renderer_fill_round_rect(tx, ty, tab_w, 20, 6, th->card_bg);
            renderer_draw_round_rect(tx, ty, tab_w, 20, 6, th->border);
        }
        const char *tname = NX_TEXT(s->lang,s_tab_names[i],s_tab_names_ru[i],s_tab_names_jp[i]);
        int tw = renderer_get_text_width_font(tname, NEXUS_FONT_MICRO);
        renderer_draw_text_font(tx + (tab_w - tw) / 2, ty + 5, tname,
                                active ? th->accent : th->text_dim, NEXUS_FONT_MICRO);
    }
    renderer_draw_pill(wx + ww - 26, ty + 2, 16, 16, th->card_bg, th->border, "R", th->text_dim, NEXUS_FONT_MICRO);

    /* 4. Content Area: Left Controls (278px) + Right Live Card (142px) */
    int lx = wx + 12, ly = wy + 58, lw = 278, row_h = 26, gap = 5;
    int lang = s->lang;
    char val_buf[64];

    if (s->tab == NEXUS_TAB_MODULES && s_panel_uid >= 0) {
        char title[48], label[64], value[64];
        int rows = nexus_panel_rows(s_panel_uid,title,sizeof(title));
        if (rows) {
            if (s_panel_row >= rows) s_panel_row=0;
            renderer_draw_text_font(lx+6, ly, title, th->accent, NEXUS_FONT_BODY);
            for (int i=0; i<rows; ++i) {
                int rc = nexus_panel_call(s_panel_uid,i,NX_PANEL_READ,lang,label,value);
                draw_row_selector(lx,ly+17+i*23,ww-24,21,i==s_panel_row,
                                  rc < 0 ? "ERROR" : label,rc < 0 ? "-" : value,th);
            }
            renderer_draw_text_font(lx,wy+wh-22,
                NX_TEXT(lang,"[UP/DN] Select   [< >] Adjust   [X] Apply   [O] Back",
                        "[UP/DN] Выбор   [< >] Изменить   [X] Применить   [O] Назад",
                        "[UP/DN] えらぶ   [< >] へんこう   [X] けってい   [O] もどる"),
                th->text_dim,NEXUS_FONT_MICRO);
            return;
        }
        s_panel_uid = -1;
    }

    if (s->tab == 0) {
        int prh = 23, pgap = 3;
        if (!s->cal_ok && s->power_mode_sel != NEXUS_POWER_STOCK && s->power_mode_sel != NEXUS_POWER_ECO) {
            snprintf(val_buf, sizeof(val_buf), "%s [CAL]", nexus_power_mode_name(s->power_mode_sel));
        } else if (s->power_mode_sel != s->power_mode_act) {
            snprintf(val_buf, sizeof(val_buf), "%s [X]", nexus_power_mode_name(s->power_mode_sel));
        } else {
            snprintf(val_buf, sizeof(val_buf), "%s",
                     lang == NEXUS_LANG_RU ? nexus_power_mode_desc_ru(s->power_mode_sel)
                        : nexus_power_mode_desc(s->power_mode_sel));
        }
        draw_row_selector(lx, ly + 0 * (prh + pgap), lw, prh, s->row == 0,
                          NX_TEXT(lang, "Power Mode", "Режим питания", "電源モード"), val_buf, th);
        if (s->fps_guarded) {
            snprintf(val_buf, sizeof(val_buf), "[PACE SAFE]");
        } else {
            snprintf(val_buf, sizeof(val_buf), "< %s >", s->fps_str);
        }
        draw_row_selector(lx, ly + 1 * (prh + pgap), lw, prh, s->row == 1,
                          NX_TEXT(lang, "FPS Unlock", "Разлок FPS", "FPS制限解除"), val_buf, th);
        snprintf(val_buf, sizeof(val_buf), "< %s >", fps_unlock_cap2_name((FpsCap2Mode)s->fps_cap));
        draw_row_selector(lx, ly + 2 * (prh + pgap), lw, prh, s->row == 2,
                          NX_TEXT(lang, "FPS Cap (Sync)", "Лимит FPS", "FPS上限 (同期)"), val_buf, th);
        draw_row_toggle(lx, ly + 3 * (prh + pgap), lw, prh, s->row == 3,
                        NX_TEXT(lang, "Thermal & Batt Guard", "Защита батареи/темп.", "温度・電池保護"), s->thermal_guard, th);
        draw_row_action(lx, ly + 4 * (prh + pgap), lw, prh, s->row == 4,
                        NX_TEXT(lang, "Smart Dynamic Governor", "Умный авто-разгон", "自動クロック調整"), NX_TEXT(lang, "ACTIVATE [X]", "ВКЛ [X]", "有効化 [X]"), th);
        if (s->cal_ok) {
            snprintf(val_buf, sizeof(val_buf), "%d/%d [X]", s->cal_cpu, s->cal_bus);
        } else {
            snprintf(val_buf, sizeof(val_buf), "%s", NX_TEXT(lang, "CHECK [X]", "ТЕСТ [X]", "検査 [X]"));
        }
        draw_row_action(lx, ly + 5 * (prh + pgap), lw, prh, s->row == 5,
                        NX_TEXT(lang, "Check Silicon (Cal)", "Тест кристалла (Cal)", "チップ検査 (Cal)"), val_buf, th);
    } else if (s->tab == 1) {
        /* DISPLAY TAB: 6 visible rows per page (scroll across 10/11 items incl. GE Shader, AA & Ambient FX) */
        int drh = 23, dgap = 3;
        int total = s->fx_active ? 11 : 10;
        int top = s->mod_scroll;
        if (top < 0) top = 0;
        if (top > total - 6) top = total - 6;
        for (int vis = 0; vis < 6; vis++) {
            int idx = top + vis;
            int ry = ly + vis * (drh + dgap);
            int sel = (s->row == idx);
            if (idx == 0) {
                snprintf(val_buf, sizeof(val_buf), "%d/11", s->brt_step);
                draw_row_slider(lx, ry, lw, drh, sel, NX_TEXT(lang, "LCD Brightness (11)", "Яркость LCD (11)", "液晶の明るさ (11)"), s->brt_step, 11, val_buf, th);
            } else if (idx == 1) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", s->shader_val);
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "GE Post-Shader (7)", "GE Шейдер (7)", "GEシェーダー (7)"), val_buf, th);
            } else if (idx == 2) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", s->aa_val);
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "AA / Smooth", "Сглаживание (AA)", "スムージング (AA)"), val_buf, th);
            } else if (idx == 3) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", hud_mode_name(s->hud_mode));
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "HUD Style", "Стиль HUD", "HUDスタイル"), val_buf, th);
            } else if (idx == 4) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", hud_pos_name(s->hud_pos));
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "HUD Position", "Позиция HUD", "HUD位置"), val_buf, th);
            } else if (idx == 5) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", nexus_hud_opacity_name(s->hud_opacity));
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "HUD Opacity", "Прозрачн. HUD", "HUD不透明度"), val_buf, th);
            } else if (idx == 6) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", nexus_osd_mode_name(s->osd_mode));
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "OSD Mode", "Режим OSD", "OSDモード"), val_buf, th);
            } else if (idx == 7) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", th->name);
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "UI Theme (12)", "Тема меню (12)", "テーマ (12)"), val_buf, th);
            } else if (idx == 8) {
                draw_row_toggle(lx, ry, lw, drh, sel, NX_TEXT(lang, "NIGHT RIDER (LED OFF)", "Ночной режим (LED OFF)", "夜間モード (LED消灯)"), s->night_rider, th);
            } else if (idx == 9) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", s->fx_val);
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "Screen FX [X:Panel]", "Эффекты экрана [X]", "画面エフェクト [X]"), val_buf, th);
            } else if (idx == 10) {
                snprintf(val_buf, sizeof(val_buf), "< %s >", s->fx_tier_val);
                draw_row_selector(lx, ry, lw, drh, sel, NX_TEXT(lang, "  -> FX Quality", "  -> Качество FX", "  -> エフェクト品質"), val_buf, th);
            }
        }
    } else if (s->tab == 2) {
        snprintf(val_buf, sizeof(val_buf), "%d/30", s->vol_step);
        draw_row_slider(lx, ly + 0 * (row_h + gap), lw, row_h, s->row == 0,
                        NX_TEXT(lang, "Volume (30-step)", "Громкость (30)", "音量 (30段階)"), s->vol_step, 30, val_buf, th);
        snprintf(val_buf, sizeof(val_buf), "< %s >", s->audio3d_val);
        draw_row_selector(lx, ly + 1 * (row_h + gap), lw, row_h, s->row == 1,
                          NX_TEXT(lang, "3D Audio DSP", "3D Звук (DSP)", "3Dオーディオ DSP"), val_buf, th);
        draw_row_action(lx, ly + 2 * (row_h + gap), lw, row_h, s->row == 2,
                        NX_TEXT(lang, "Music Player (BGM)", "Музыка (BGM плеер)", "音楽プレイヤー (BGM)"),
                        s->bgm_loaded ? NX_TEXT(lang, "OPEN [X]", "ОТКР. [X]", "開く [X]")
                                      : NX_TEXT(lang, "ENABLE [X]", "ВКЛ [X]", "有効 [X]"), th);
        int iy = ly + 3 * (row_h + gap) + 4;
        renderer_fill_round_rect(lx, iy, lw, 56, 6, th->card_bg);
        renderer_draw_round_rect(lx, iy, lw, 56, 6, th->border);
        renderer_draw_text_font(lx + 12, iy + 8, "AUDIO HUB: VOL + 3D DSP + BGM", th->accent, NEXUS_FONT_MICRO);
        renderer_draw_text_font(lx + 12, iy + 24, NX_TEXT(lang, "Press NOTE+SELECT anytime for BGM drawer.", "NOTE+SELECT в любой момент - шторка музыки.", "NOTE+SELECT で音楽ドロワーを開閉。"), th->text_dim, NEXUS_FONT_MICRO);
        renderer_draw_text_font(lx + 12, iy + 39, NX_TEXT(lang, "3D DSP & BGM hot-load with zero RAM when OFF.", "3D DSP и BGM не едят ОЗУ когда выключены.", "3D DSPとBGMは無効時RAM消費ゼロ。"), th->ok, NEXUS_FONT_MICRO);
    } else if (s->tab == 3) {
        snprintf(val_buf, sizeof(val_buf), "< %s >", input_pro_stick_mode_name(s->stick_mode));
        draw_row_selector(lx, ly + 0 * (row_h + gap), lw, row_h, s->row == 0,
                          NX_TEXT(lang, "Analog Anti-Drift", "Анти-дрифт стика", "スティックのずれ補正"), val_buf, th);
        draw_row_toggle(lx, ly + 1 * (row_h + gap), lw, row_h, s->row == 1,
                        NX_TEXT(lang, "Swap X / O (JP Games)", "Поменять X / O", "X / O 入れ替え"), s->swap_xo, th);
        draw_row_toggle(lx, ly + 2 * (row_h + gap), lw, row_h, s->row == 2,
                        NX_TEXT(lang, "Swap D-Pad <-> Stick", "Крестовина <-> Стик", "方向キーとスティックの交換"), s->swap_dpad, th);
        draw_row_toggle(lx, ly + 3 * (row_h + gap), lw, row_h, s->row == 3,
                        NX_TEXT(lang, "XMB Analog Stick", "Стик в XMB", "XMBでスティックを使用"), s->xmb_stick, th);
        snprintf(val_buf, sizeof(val_buf), "< %s >", input_pro_remap_name(s->remap_preset, lang == NEXUS_LANG_RU));
        draw_row_selector(lx, ly + 4 * (row_h + gap), lw, row_h, s->row == 4,
                          NX_TEXT(lang, "Button Remap", "Ремап кнопок", "ボタン割り当て"), val_buf, th);
    } else if (s->tab == 4) {
        if (ram_budget_low())
            renderer_draw_text_font(lx+12,ly+24,NX_TEXT(lang,"LOW RAM / Graphs paused","Мало ОЗУ / Графики отключены","メモリぶそく / グラフ オフ"),th->warn,NEXUS_FONT_BODY);
        else graphs_render_tab(wx + 12, ly, ww - 24, 156, s->graph_scale, s->lang,
                          s->batt_ma, s->batt_mw, s->batt_rem_mah, s->batt_full_mah,
                          s->batt_health_pct, s->batt_charging, th);
    } else if (s->tab == 5) {
        /* MODULES TAB: 6 visible rows scrolling across built-in toggles
         * + dynamically scanned external .prx (Mod Loader). Zero Disk I/O here:
         * the table was filled by mod_loader_scan() on tab entry (UI context). */
        int mrh = 23, mgap = 3;
        int total = NEXUS_MOD_COUNT + mod_loader_count();
        int top = s->mod_scroll;
        if (top < 0) top = 0;
        if (top > total - 6 && total > 6) top = total - 6;
        for (int vis = 0; vis < 6; vis++) {
            int idx = top + vis;
            if (idx >= total) break;
            if (idx < NEXUS_MOD_COUNT) {
                int on = (s->enabled_modules & (1u << (unsigned)idx)) != 0u;
                draw_row_toggle(lx, ly + vis * (mrh + mgap), lw, mrh, s->row == idx,
                                nexus_module_name(idx, lang), on, th);
            } else {
                int ext = idx - NEXUS_MOD_COUNT;
                int on = mod_loader_loaded(ext);
                int aon = mod_loader_autoload_enabled(ext);
                char label[48];
                snprintf(label, sizeof(label), "%s%s",
                         mod_loader_title(ext, lang), aon ? " [A]" : "");
                draw_row_toggle(lx, ly + vis * (mrh + mgap), lw, mrh, s->row == idx,
                                label, on, th);
            }
        }
    } else {
        /* SYSTEM TAB: strict 6 visible rows per page (+1/-1 scroll across all 9 items) */
        int srh = 23, sgap = 3;
        int total = 9;
        int top = s->mod_scroll;
        if (top < 0) top = 0;
        if (top > total - 6) top = total - 6;
        for (int vis = 0; vis < 6; vis++) {
            int idx = top + vis;
            int ry = ly + vis * (srh + sgap);
            int sel = (s->row == idx);
            if (idx == 0) draw_row_selector(lx, ry, lw, srh, sel, NX_TEXT(lang, "UI Language", "Язык меню", "表示言語"), NX_TEXT(lang, "< English (EN) >", "< Русский (RU) >", "< 日本語 (JP) >"), th);
            else if (idx == 1) draw_row_action(lx, ry, lw, srh, sel, NX_TEXT(lang, "Save Config + Day Graphs", "Сохранить всё (ini+Day)", "設定と日別グラフを保存"), NX_TEXT(lang, "SAVE [X]", "СОХР. [X]", "保存 [X]"), th);
            else if (idx == 2) draw_row_action(lx, ry, lw, srh, sel, NX_TEXT(lang, "Safe BMP Screenshot", "Скриншот BMP", "画面撮影 (BMP)"), NX_TEXT(lang, "CAPTURE [X]", "СНЯТЬ [X]", "撮影 [X]"), th);
            else if (idx == 3) draw_row_action(lx, ry, lw, srh, sel, NX_TEXT(lang, "Screenshot Gallery", "Галерея скринов", "ギャラリー"), NX_TEXT(lang, "OPEN [X]", "ОТКРЫТЬ [X]", "開く [X]"), th);
            else if (idx == 4) { snprintf(val_buf, sizeof(val_buf), "< %s >", s->reload_str); draw_row_selector(lx, ry, lw, srh, sel, NX_TEXT(lang, "Hot Reload [X]", "Перезагрузка [X]", "再読み込み [X]"), val_buf, th); }
            else if (idx == 5) draw_row_action(lx, ry, lw, srh, sel, NX_TEXT(lang, "Restore Safe Defaults", "Сброс настроек", "初期設定に戻す"), NX_TEXT(lang, "RESET [X]", "СБРОС [X]", "初期化 [X]"), th);
            else if (idx == 6) draw_row_action(lx, ry, lw, srh, sel, NX_TEXT(lang, "LCD Pixel Test", "Тест экрана (пиксели)", "液晶ドットテスト"), NX_TEXT(lang, "START [X]", "СТАРТ [X]", "開始 [X]"), th);
            else if (idx == 7) draw_row_action(lx, ry, lw, srh, sel, NX_TEXT(lang, "Battery Doctor", "Доктор батареи", "バッテリー診断"), NX_TEXT(lang, "REPORT [X]", "ОТЧЁТ [X]", "結果 [X]"), th);
            else if (idx == 8) draw_row_action(lx, ry, lw, srh, sel, NX_TEXT(lang, "Save Game Profile", "Профиль игры", "ゲーム別設定を保存"), NX_TEXT(lang, "SAVE [X]", "СОХР. [X]", "保存 [X]"), th);
        }
    }

    if (s->tab == 3) {
        /* INPUT: compact radar card + STICK HEALTH card (both fit above footer) */
        int hx = wx + 298, hw = 142;
        /* -- compact stick radar (h=96) -- */
        renderer_fill_round_rect(hx, ly, hw, 96, 8, th->card_bg);
        renderer_draw_round_rect(hx, ly, hw, 96, 8, th->border);
        renderer_draw_text_font(hx + 10, ly + 6, NX_TEXT(s->lang,"STICK RADAR","РАДАР СТИКА","スティック"), th->accent, NEXUS_FONT_MICRO);
        int rcx = hx + hw / 2, rcy = ly + 48, rrad = 26;
        renderer_draw_circle(rcx, rcy, rrad, th->border);
        renderer_draw_circle(rcx, rcy, rrad / 2, th->border);
        renderer_draw_line(rcx - rrad, rcy, rcx + rrad, rcy, th->border);
        renderer_draw_line(rcx, rcy - rrad, rcx, rcy + rrad, th->border);
        int dx = (((int)s->stick.raw_x - 128) * rrad) / 128;
        int dy = (((int)s->stick.raw_y - 128) * rrad) / 128;
        renderer_fill_circle(rcx + dx, rcy + dy, 4, th->accent);
        snprintf(val_buf, sizeof(val_buf), "RAW: %d, %d", (int)s->stick.raw_x, (int)s->stick.raw_y);
        renderer_draw_text_font(hx + 10, ly + 76, val_buf, th->text_dim, NEXUS_FONT_MICRO);
        snprintf(val_buf, sizeof(val_buf), "OUT: %d, %d", (int)s->stick.out_x, (int)s->stick.out_y);
        renderer_draw_text_font(hx + 10, ly + 85, val_buf, th->accent, NEXUS_FONT_MICRO);
        /* -- stick health & wear inspector (h=52) -- */
        int hy = ly + 102, hh = 52;
        renderer_fill_round_rect(hx, hy, hw, hh, 8, th->card_bg);
        renderer_draw_round_rect(hx, hy, hw, hh, 8, th->border);
        renderer_draw_text_font(hx + 10, hy + 5, NX_TEXT(lang, "STICK HEALTH", "ЗДОРОВЬЕ СТИКА", "スティック診断"), th->accent, NEXUS_FONT_MICRO);
        InputDiag d;
        char hbuf[48];
        input_pro_get_diag(&d);
        u32 st_col = th->ok;
        if (d.status == 1) st_col = th->warn;
        else if (d.status == 2) st_col = th->err;
        snprintf(hbuf, sizeof(hbuf), "%s DZ%u", d.status == 0 ? "OK" : (d.status == 1 ? "DRIFT" : "WORN"), (unsigned)d.rec_dz);
        renderer_draw_text_font(hx + 10, hy + 18, hbuf, st_col, NEXUS_FONT_BODY);
        snprintf(hbuf, sizeof(hbuf), NX_TEXT(lang, "Rest %u%% Reach %u%%", "Покой %u%% Ход %u%%", "中心 %u%% 範囲 %u%%"),
                 (unsigned)d.rest_drift, (unsigned)d.reach_pct);
        renderer_draw_text_font(hx + 10, hy + 36, hbuf, th->text_dim, NEXUS_FONT_MICRO);
    } else if (s->tab != 4) {
        draw_right_card(s, th, wx + 298, ly, 142, 156);
    }

    /* 5. Footer Hints Bar */
    int fy = wy + wh - 22;
    renderer_draw_line(wx + 12, fy - 4, wx + ww - 12, fy - 4, th->border);
    renderer_draw_text_font(wx + 14, fy, NX_TEXT(lang,"[L/R] Tabs  [UP/DN] Select  [X] Apply  [START] Save  [L+R+SEL] Close",
        "[L/R] Вкладки  [UP/DN] Выбор  [X] ОК  [START] Сохранить  [L+R+SEL] Выход",
        "[L/R] タブ  [UP/DN] えらぶ  [X] けってい  [START] ほぞん  [L+R+SEL] とじる"),
                            th->text_dim, NEXUS_FONT_MICRO);
}
