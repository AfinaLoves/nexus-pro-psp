#include "hud.h"
#include "renderer.h"
#include "../core/config.h"
#include "../plugins/graphs/graphs.h"
#include "../plugins/playtime/playtime.h"

#ifndef NEXUS_HOST_SIM
#include "../core/ram_budget.h"
#include "oc_driver.h"
#include "../plugins/brightness/brightness.h"
#include <psppower.h>
#include <pspinit.h>
#include <pspdisplay.h>
#include <pspsdk.h>
#endif

#include <stdio.h>
#include <string.h>
#include <stddef.h>

#define HUD_MAX_TOASTS 2

static HudStats s_stats;
static HudToast s_toasts[HUD_MAX_TOASTS];
static int      s_toast_slides[HUD_MAX_TOASTS];
static HudMode  s_mode = HUD_MODE_PRO;
static int      s_visible = 1;

static u64 s_boot_time_us = 0;
static u64 s_last_vblank_time = 0;
static u64 s_last_frame_us = 0;
static u64 s_last_graph_push_us = 0;
static volatile u32 s_vblank_count = 0;
static u32 s_last_vblank_count = 0;

static u16 s_ft_hist[HUD_FT_HIST_LEN];
static volatile int s_ft_head = 0;
static int s_vol_flash = 0;
static int s_brt_flash = 0;

typedef struct {
    HudToast toasts[HUD_MAX_TOASTS];
    int  toast_slides[HUD_MAX_TOASTS];
    int  mode;
    int  pos;
    int  opacity;
    int  osd_mode;
    int  theme_id;
    int  fps_int;
    int  ft_ms10;
    int  cpu_mhz;
    int  bus_mhz;
    int  batt_pct;
    int  batt_mv;
    int  batt_temp;
    int  batt_ma;
    int  batt_mw;
    int  batt_charging;
    int  vol20;
    int  brt10;
    int  vol_flash;
    int  brt_flash;
    int  visible;
    char mode_tag[12];
    char line1[48];
    char batt_sub[24];
    char pt_str[20];     /* Live XMB playtime pill text "05h 14m 30s" */
    int  pt_show;        /* 1 = draw bottom-right playtime badge */
    u16  ft_hist[HUD_FT_HIST_LEN];
    int  ft_head;
} HudFrame;

static HudFrame s_frames[2];

static int s_alert_batt_mask = 0; /* bit0: 20%, bit1: 10%, bit2: 5% */
static int s_alert_temp_lvl  = 0; /* 0=ok, 1=48C+, 2=60C+, 3=80C+ */

#ifdef NEXUS_HOST_SIM
extern u64 nexus_sim_time_us(void);
static u64 get_time_us(void) { return nexus_sim_time_us(); }
#else
static u64 get_time_us(void) { return sceKernelGetSystemTimeWide(); }
#endif

const char* hud_mode_name(int mode) {
    switch (mode) {
        case HUD_MODE_OFF:      return "OFF (TOASTS)";
        case HUD_MODE_FPS_ONLY: return "FPS ONLY";
        case HUD_MODE_MINI:     return "MINI PILL";
        case HUD_MODE_PRO:      return "PRO BAR";
        case HUD_MODE_GRAPH:    return "PRO + GRAPH";
        default:                return "PRO BAR";
    }
}

const char* hud_pos_name(int pos) {
    switch (pos) {
        case HUD_POS_TOP_CENTER: return "TOP-CENTER";
        case HUD_POS_TOP_LEFT:   return "TOP-LEFT";
        case HUD_POS_BOT_RIGHT:  return "BOTTOM-RIGHT";
        case HUD_POS_BOT_CENTER: return "BOTTOM-CENTER";
        case HUD_POS_BOT_LEFT:   return "BOTTOM-LEFT";
        default:                 return "TOP-RIGHT";
    }
}

int hud_init(void) {
    memset(&s_stats, 0, sizeof(s_stats));
    memset(s_toasts, 0, sizeof(s_toasts));
    memset(s_toast_slides, 0, sizeof(s_toast_slides));
    memset(s_ft_hist, 0, sizeof(s_ft_hist));
    for (int i = 0; i < HUD_FT_HIST_LEN; i++) s_ft_hist[i] = 166;
    s_ft_head = 0;

    s_stats.volume = 12;
    s_stats.brightness = 6;
    s_stats.cpu_mhz = 333;
    s_stats.bus_mhz = 166;
    s_stats.fps_x10 = 600;
    s_stats.fps_low_int = 58;
    s_stats.frametime_ms10 = 166;
    s_stats.batt_pct = 85;
    s_stats.batt_mv = 4080;
    s_stats.batt_temp = 26;
    s_stats.batt_ma = -320;
    s_stats.batt_mw = 1305;
    s_stats.batt_rem_mah = 960;
    s_stats.batt_full_mah = 1140;
    s_stats.batt_health_pct = 95;
    s_stats.batt_life_min = 225;

#ifndef NEXUS_HOST_SIM
    int api = sceKernelInitApitype();
    s_stats.is_vsh = (sceKernelFindModuleByName("vsh_module") != NULL || (api >= 0x200 && api < 0x300));
#else
    s_stats.is_vsh = 0;
#endif

    s_mode = HUD_MODE_PRO;
    s_visible = 1;
    s_boot_time_us = get_time_us();
    s_last_vblank_time = s_boot_time_us;
    s_last_frame_us = s_boot_time_us;
    s_last_graph_push_us = s_boot_time_us;
    s_last_vblank_count = s_vblank_count;
    return 0;
}

int hud_release_ge(void) {
    /* CPU write-only HUD holds zero GE lists and zero P2 memory. */
    return 0;
}

void hud_shutdown(void) {
    s_visible = 0;
    hud_release_ge();
}
void hud_cleanup(void)  { hud_shutdown(); }
int  hud_is_active(void) { return s_visible; }
void hud_set_mode(HudMode mode) { s_mode = mode; }
HudMode hud_get_mode(void) { return s_mode; }
void hud_set_visible(int visible) { s_visible = visible; }
int  hud_is_visible(void) { return s_visible; }
void hud_notify_vol_activity(void) { s_vol_flash = 90; }
void hud_notify_brt_activity(void) { s_brt_flash = 90; }

void hud_dismiss_toast(void) {
    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        s_toasts[i].active = 0;
        s_toast_slides[i] = 0;
    }
}

int hud_is_toast_active(void) {
    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        if (s_toasts[i].active) return 1;
    }
    return 0;
}

static int alloc_toast_slot(HudToastType type) {
    /* Reuse same type slot for VOLUME / BRIGHTNESS so rapid adjustments update smoothly in place */
    if (type == HUD_TOAST_VOLUME || type == HUD_TOAST_BRIGHTNESS) {
        for (int i = 0; i < HUD_MAX_TOASTS; i++) {
            if (s_toasts[i].active && s_toasts[i].type == type) return i;
        }
    }
    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        if (!s_toasts[i].active) return i;
    }
    /* Keep the panic banner until its timeout even during a volume burst. */
    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        if (s_toasts[i].type == HUD_TOAST_PANIC) return (i + 1) % HUD_MAX_TOASTS;
    }
    int oldest = 0;
    for (int i = 1; i < HUD_MAX_TOASTS; i++) {
        if (s_toasts[i].start_time_us < s_toasts[oldest].start_time_us) oldest = i;
    }
    return oldest;
}

void hud_trigger_toast(HudToastType type, int current_val, int max_val) {
    NexusConfig *cfg = nexus_config_get();
    if (cfg->osd_mode == OSD_MODE_SONY &&
        (type == HUD_TOAST_VOLUME || type == HUD_TOAST_BRIGHTNESS)) {
        return; /* In SONY STOCK mode, 100% native Sony OSD, zero Nexus overlay */
    }
    const NexusTheme *th = renderer_get_theme(cfg->ui_theme);
    int idx = alloc_toast_slot(type);
    HudToast *t = &s_toasts[idx];
    t->active = 1;
    t->type = type;
    t->current_val = current_val;
    t->max_val = (max_val > 0) ? max_val : 11;
    t->start_time_us = get_time_us();
    t->duration_ms = 1600;
    t->alpha = 240;
    t->accent_color = (type == HUD_TOAST_VOLUME) ? th->accent : th->warn;
    snprintf(t->title, sizeof(t->title), "%s", (type == HUD_TOAST_VOLUME) ? "VOLUME" : "BRIGHTNESS");
    snprintf(t->subtitle, sizeof(t->subtitle), "%d/%d", current_val, t->max_val);
}

static void text_toast(HudToastType type, const char *title, const char *subtitle, uint32_t duration_ms, uint32_t color) {
    int idx = alloc_toast_slot(type);
    HudToast *t = &s_toasts[idx];
    t->active = 1;
    t->type = type;
    t->current_val = 0;
    t->max_val = 0;
    t->start_time_us = get_time_us();
    t->duration_ms = duration_ms ? duration_ms : 1800;
    t->alpha = 245;
    t->accent_color = color;
    snprintf(t->title, sizeof(t->title), "%s", title ? title : "");
    snprintf(t->subtitle, sizeof(t->subtitle), "%s", subtitle ? subtitle : "");
}

void hud_trigger_custom_toast(const char *title, const char *subtitle, uint32_t duration_ms, uint32_t color) {
    text_toast(HUD_TOAST_GENERIC, title, subtitle, duration_ms, color);
}

void hud_trigger_panic(const char *title, const char *sub) {
    text_toast(HUD_TOAST_PANIC, title, sub, 4000, COLOR_YELLOW);
}

void hud_notify_vblank(void) {
    /* Strictly 1 instruction inside hook_sceDisplaySetFrameBuf: ZERO syscalls! */
    s_vblank_count++;
}

void hud_sample_clocks(void) {
#ifndef NEXUS_HOST_SIM
    OcLiveClocks live;
    /* In STOCK mode never hammer KSEG1 PLL MMIO registers or take g_oc_sema:
     * use standard scePower getters. Read hardware PLL only while OC is active. */
    if (oc_driver_is_oc_active() &&
        oc_driver_read_live_clocks(&live) == OC_OK && live.cpu_khz > 0u) {
        s_stats.cpu_mhz = (int)((live.cpu_khz + 500U) / 1000U);
        s_stats.bus_mhz = (int)((live.bus_khz + 500U) / 1000U);
    } else {
        int c = scePowerGetCpuClockFrequency();
        int b = scePowerGetBusClockFrequency();
        if (c > 0) s_stats.cpu_mhz = c;
        if (b > 0) s_stats.bus_mhz = b;
    }
#endif
}

void hud_force_clocks(int cpu_mhz, int bus_mhz) {
    if (cpu_mhz > 0) s_stats.cpu_mhz = cpu_mhz;
    if (bus_mhz > 0) s_stats.bus_mhz = bus_mhz;
}

void hud_update(void) {
    u64 now = get_time_us();
    if (now >= s_boot_time_us) {
        s_stats.session_sec = (u32)((now - s_boot_time_us) / 1000000ULL);
    }
    if (s_vol_flash > 0) s_vol_flash--;
    if (s_brt_flash > 0) s_brt_flash--;

    /* Safe frametime sampling in worker thread */
    static u32 s_prev_vb_ft = 0;
    u32 cur_vb = s_vblank_count;
    if (cur_vb != s_prev_vb_ft && s_last_frame_us != 0 && now > s_last_frame_us) {
        u32 frames = cur_vb - s_prev_vb_ft;
        u32 dt_us = (u32)(now - s_last_frame_us);
        u32 ms10 = (frames > 0u) ? (dt_us / (frames * 100u)) : 166u;
        if (ms10 < 10u) ms10 = 10u;
        if (ms10 > 500u) ms10 = 500u;
        int h = (s_ft_head + 1) & (HUD_FT_HIST_LEN - 1);
        s_ft_hist[h] = (u16)ms10;
        s_ft_head = h;
        s_stats.frametime_ms10 = (int)ms10;
        s_prev_vb_ft = cur_vb;
        s_last_frame_us = now;
    } else if (s_last_frame_us == 0) {
        s_last_frame_us = now;
        s_prev_vb_ft = cur_vb;
    }

    u64 elapsed = now - s_last_vblank_time;
    if (elapsed >= 500000ULL) {
        u32 cur = s_vblank_count;
        u32 diff = cur - s_last_vblank_count;
        u32 el_ms = (u32)(elapsed / 1000ULL);
        if (el_ms > 0u) {
            u32 fps10 = (diff * 10000u) / el_ms;
            if (fps10 > 999u) fps10 = 999u;
            s_stats.fps_x10 = (int)fps10;
        }
        u16 max_ms10 = 166;
        for (int i = 0; i < HUD_FT_HIST_LEN; i++) {
            if (s_ft_hist[i] > max_ms10) max_ms10 = s_ft_hist[i];
        }
        s_stats.fps_low_int = (max_ms10 > 0) ? (int)(10000u / (u32)max_ms10) : 60;
        if (s_stats.fps_low_int > 60) s_stats.fps_low_int = 60;
        s_last_vblank_count = cur;
        s_last_vblank_time = now;
    }

    /* Push 1-second analytics sample to Graphs module */
    if (now >= s_last_graph_push_us + 1000000ULL) {
        s_last_graph_push_us = now;
        graphs_push_1s((s_stats.fps_x10 + 5) / 10,
                       (s_stats.frametime_ms10 + 5) / 10,
                       s_stats.batt_ma,
                       s_stats.batt_mv,
                       s_stats.batt_temp,
                       s_stats.cpu_mhz);
    }

    /* Update all 3 toast animation curves */
    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        HudToast *t = &s_toasts[i];
        if (!t->active) { s_toast_slides[i] = 0; continue; }
        u64 ms = (now >= t->start_time_us) ? ((now - t->start_time_us) / 1000ULL) : 0ULL;
        if (ms >= t->duration_ms) {
            t->active = 0;
            s_toast_slides[i] = 0;
        } else {
            u32 dur = t->duration_ms;
            if (ms < 180ULL) {
                int p = (int)((ms * 100ULL) / 180ULL);
                s_toast_slides[i] = 100 - ((100 - p) * (100 - p)) / 100;
            } else if (dur > 240u && ms > (u64)(dur - 240u)) {
                u64 rem = (u64)dur - ms;
                int p = (int)((rem * 100ULL) / 240ULL);
                s_toast_slides[i] = (p * p) / 100;
            } else {
                s_toast_slides[i] = 100;
            }
        }
    }

    /* Smart Battery & Overheat Alerts (can stack alongside VOL/BRT toasts!) */
    int lang = nexus_config_get()->lang;
    int ru = lang == 1, jp = lang == 2;
    int bp = s_stats.batt_pct;
    int tc = s_stats.batt_temp;
    if (tc >= 80 && tc < 120 && s_alert_temp_lvl < 3) {
        s_alert_temp_lvl = 3;
        hud_trigger_custom_toast(jp ? "こうおん 80C!" : ru ? "ПЕРЕГРЕВ >80°C!" : "OVERHEAT >80°C!",
                                 jp ? "でんげんをきってください" : ru ? "PSP ГОРЯЧАЯ! Выключи!" : "PSP critical temp!", 3200, COLOR_RED);
    } else if (tc >= 60 && tc < 80 && s_alert_temp_lvl < 2) {
        s_alert_temp_lvl = 2;
        hud_trigger_custom_toast(jp ? "こうおん 60C+" : ru ? "ТЕМПЕРАТУРА 60°C+" : "TEMP HIGH 60°C+",
                                 jp ? "OC をさげてください" : ru ? "Снизь разгон!" : "Lower OC / cool down", 2600, COLOR_RED);
    } else if (tc >= 48 && tc < 60 && s_alert_temp_lvl < 1) {
        s_alert_temp_lvl = 1;
        hud_trigger_custom_toast(jp ? "おんど 48C+" : ru ? "НАГРЕВ 48°C+" : "WARM 48°C+",
                                 jp ? "でんちがあついです" : ru ? "Батарея греется" : "Battery warming up", 2200, COLOR_YELLOW);
    } else if (tc > 0 && tc < 44) {
        s_alert_temp_lvl = 0;
    }

    if (bp > 0 && bp <= 5 && !(s_alert_batt_mask & 4)) {
        s_alert_batt_mask |= 7;
        hud_trigger_custom_toast(jp ? "でんち 5%!" : ru ? "БАТАРЕЯ 5%!" : "BATTERY 5%!",
                                 jp ? "すぐにほぞんしてください" : ru ? "Сейчас вырубится!" : "Critical! Save now!", 2800, COLOR_RED);
    } else if (bp > 5 && bp <= 10 && !(s_alert_batt_mask & 2)) {
        s_alert_batt_mask |= 3;
        hud_trigger_custom_toast(jp ? "でんち 10%" : ru ? "БАТАРЕЯ 10%" : "BATTERY 10%",
                                 jp ? "じゅうでんしてください" : ru ? "Срочно на зарядку" : "Low battery!", 2400, COLOR_RED);
    } else if (bp > 10 && bp <= 20 && !(s_alert_batt_mask & 1)) {
        s_alert_batt_mask |= 1;
        hud_trigger_custom_toast(jp ? "でんち 20%" : ru ? "ОСТАЛОСЬ 20%" : "BATTERY 20%",
                                 jp ? "のこりわずかです" : ru ? "Скоро разрядится" : "Battery at 20%", 2200, COLOR_YELLOW);
    } else if (bp > 25) {
        s_alert_batt_mask = 0;
    }
}

static void get_hud_rect(const HudFrame *f, int *out_x, int *out_y, int *out_w, int *out_h);
static void hud_draw_card(const NexusDrawTarget *t, const HudFrame *f, int bx, int by, int bw, int bh);

void hud_prepare_frame(int slot) {
    HudFrame *f = &s_frames[slot];
    NexusConfig *cfg = nexus_config_get();
    f->visible  = s_visible;
    f->mode     = (int)s_mode;
#ifndef NEXUS_HOST_SIM
    if (ram_budget_low() && f->mode > HUD_MODE_FPS_ONLY) f->mode = HUD_MODE_FPS_ONLY;
#endif
    f->pos      = cfg->hud_pos;
    f->opacity  = cfg->hud_opacity;
    f->osd_mode = cfg->osd_mode;
    f->theme_id = cfg->ui_theme;
    memcpy(f->toasts, s_toasts, sizeof(s_toasts));
    memcpy(f->toast_slides, s_toast_slides, sizeof(s_toast_slides));
    if (!f->visible) return;

    static unsigned int s_tick = 0;
    if (s_tick == 0 || (s_tick % 30U) == 0U) {
#ifndef NEXUS_HOST_SIM
        int b = scePowerGetBatteryLifePercent();
        s_stats.batt_pct  = (b < 0) ? 0 : b;
        int mv = scePowerGetBatteryVolt();
        if (mv > 0) s_stats.batt_mv = mv;
        int tp = scePowerGetBatteryTemp();
        if (tp > 0 && tp < 120) s_stats.batt_temp = tp;
        int lt = scePowerGetBatteryLifeTime();
        s_stats.batt_life_min = (lt > 0 && lt < 1500) ? lt : 0;
        /* Safe physics-based current & wattage from verified scePower calls (zero risky NIDs!) */
        s_stats.batt_full_mah = 1200;
        s_stats.batt_rem_mah  = (s_stats.batt_pct * 1200) / 100;
        s_stats.batt_health_pct = 100;
        int chg = (scePowerIsBatteryCharging() > 0 || scePowerIsPowerOnline() > 0) ? 1 : 0;
        if (!chg && s_stats.batt_life_min > 5 && s_stats.batt_rem_mah > 0) {
            int est_ma = (s_stats.batt_rem_mah * 60) / s_stats.batt_life_min;
            if (est_ma < 120) est_ma = 120;
            if (est_ma > 950) est_ma = 950;
            s_stats.batt_ma = -est_ma;
            s_stats.batt_charging = 0;
        } else {
            s_stats.batt_ma = 0;
            s_stats.batt_charging = chg ? 1 : ((s_stats.batt_mv >= 4180) ? 1 : 0);
        }
        int abs_ma = (s_stats.batt_ma < 0) ? -s_stats.batt_ma : s_stats.batt_ma;
        s_stats.batt_mw = (abs_ma * s_stats.batt_mv) / 1000;
        s_stats.brightness = brightness_get_step10();
#endif
    }
    s_tick++;

    f->fps_int       = (s_stats.fps_x10 + 5) / 10;
    f->ft_ms10       = s_stats.frametime_ms10;
    f->cpu_mhz       = s_stats.cpu_mhz;
    f->bus_mhz       = s_stats.bus_mhz;
    f->batt_pct      = s_stats.batt_pct;
    f->batt_mv       = s_stats.batt_mv;
    f->batt_temp     = s_stats.batt_temp;
    f->batt_ma       = s_stats.batt_ma;
    f->batt_mw       = s_stats.batt_mw;
    f->batt_charging = s_stats.batt_charging;
    f->vol20         = s_stats.volume;
    f->brt10         = s_stats.brightness;
    f->vol_flash     = s_vol_flash;
    f->brt_flash     = s_brt_flash;

    snprintf(f->mode_tag, sizeof(f->mode_tag), "%s", nexus_power_mode_name(cfg->power_mode));

    char *p = f->line1;
    p = nexus_fast_itoa(p, f->fps_int);
    p = nexus_fast_strcpy(p, " FPS ");
    p = nexus_fast_itoa(p, f->cpu_mhz);
    p = nexus_fast_strcpy(p, "M");

    int abs_ma = (f->batt_ma < 0) ? -f->batt_ma : f->batt_ma;
    if (abs_ma > 0) {
        snprintf(f->batt_sub, sizeof(f->batt_sub), "%s%dmA %d.%dW",
                 f->batt_charging ? "+" : "-", abs_ma, f->batt_mw / 1000, (f->batt_mw % 1000) / 100);
    } else {
        snprintf(f->batt_sub, sizeof(f->batt_sub), "%d.%02dV %dC",
                 f->batt_mv / 1000, (f->batt_mv % 1000) / 10, f->batt_temp);
    }

    if (f->mode == HUD_MODE_GRAPH) {
        memcpy(f->ft_hist, s_ft_hist, sizeof(f->ft_hist));
        f->ft_head = s_ft_head;
    }

    /* --- XMB playtime badge (VOL09): RAM-only read, ZERO Disk I/O in display hook --- */
    f->pt_show = 0;
    f->pt_str[0] = '\0';
    if (nexus_module_enabled(NEXUS_MOD_PLAYTIME) && cfg->pt_badge && s_stats.is_vsh) {
        uint32_t sec = playtime_get_vsh_sec();
        playtime_format_str(sec, f->pt_str, (int)sizeof(f->pt_str));
        f->pt_show = 1;
    }
}

static inline u32 with_alpha(u32 col, u8 a) {
    return (col & 0x00FFFFFFu) | ((u32)a << 24);
}

/* Filling-orb Brightness icon (fills bottom-to-top 1..11!) */
static void draw_brt_orb(const NexusDrawTarget *t, int cx, int cy, int r, int step11, u32 fill_col, u32 border_col) {
    if (step11 < 0) step11 = 0;
    if (step11 > 11) step11 = 11;
    int fill_h = (step11 * (r * 2)) / 11;
    int y_top_fill = (cy + r) - fill_h;
    for (int dy = -r; dy <= r; dy++) {
        int py = cy + dy;
        int span2 = r * r - dy * dy;
        int sx = 0;
        while ((sx + 1) * (sx + 1) <= span2) sx++;
        if (py >= y_top_fill) {
            renderer_t_fill_rect(t, cx - sx, py, sx * 2 + 1, 1, fill_col);
        }
        renderer_t_draw_pixel(t, cx - sx, py, border_col);
        renderer_t_draw_pixel(t, cx + sx, py, border_col);
    }
    renderer_t_fill_rect(t, cx - 1, cy - r, 3, 1, border_col);
    renderer_t_fill_rect(t, cx - 1, cy + r, 3, 1, border_col);
}

/* Filling-speaker Volume icon (fills bottom-to-top 0..30!) */
static void draw_vol_icon(const NexusDrawTarget *t, int x, int y, int step30, u32 fill_col, u32 dim_col) {
    if (step30 < 0) step30 = 0;
    if (step30 > 30) step30 = 30;
    renderer_t_fill_rect(t, x, y + 2, 2, 4, step30 > 0 ? fill_col : dim_col);
    renderer_t_fill_rect(t, x + 2, y + 1, 1, 6, step30 > 0 ? fill_col : dim_col);
    renderer_t_fill_rect(t, x + 3, y, 1, 8, step30 > 0 ? fill_col : dim_col);
    renderer_t_draw_rect(t, x + 5, y, 4, 8, dim_col);
    int fh = (step30 * 6 + 15) / 30;
    if (fh > 6) fh = 6;
    if (fh > 0) {
        renderer_t_fill_rect(t, x + 6, y + 7 - fh, 2, fh, fill_col);
    }
}

/* Forward-declared helper used by hud_prepare_frame() right below */
static void hud_draw_card(const NexusDrawTarget *t, const HudFrame *f, int bx, int by, int bw, int bh) {
    const NexusTheme *th = renderer_get_theme(f->theme_id);
    u8 bg_a = nexus_hud_opacity_alpha(f->opacity);
    u8 bd_a = (bg_a < 96u) ? (u8)(bg_a + 48u) : bg_a;
    /* At <= 333 MHz, force opaque solid fill (ZERO uncached VRAM reads,
     * ZERO Bayer stipple dots, ZERO EDRAM audio crackle). */
    if (f->cpu_mhz <= 333) {
        bg_a = 255u;
        bd_a = 255u;
    } else if (f->mode == HUD_MODE_FPS_ONLY && bw > 90 && f->osd_mode == OSD_MODE_NEXUS_ISLAND) {
        bg_a = 245u;
        bd_a = 255u;
    }
    u8 tx_a = 255u;
    u32 fps_col = with_alpha((f->fps_int >= 55) ? th->ok : (f->fps_int >= 28 ? th->warn : th->err), tx_a);
    u32 brt_col = with_alpha(f->brt_flash ? COLOR_YELLOW : th->accent, 255);
    u32 vol_col = with_alpha(f->vol_flash ? COLOR_CYAN : th->ok, 255);

    renderer_t_fill_round_rect_grad_v(t, bx, by, bw, bh, 7, with_alpha(th->bg_top, bg_a), with_alpha(th->bg_bot, bg_a));
    renderer_t_draw_round_rect(t, bx, by, bw, bh, 7, with_alpha(th->border, bd_a));

    if (f->mode == HUD_MODE_FPS_ONLY) {
        int cy = by + bh / 2;
        renderer_t_fill_circle(t, bx + 9, cy, 3, fps_col);
        char buf[16];
        char *p = nexus_fast_itoa(buf, f->fps_int);
        nexus_fast_strcpy(p, " FPS");
        renderer_t_draw_text_font(t, bx + 16, cy - 6, buf, fps_col, NEXUS_FONT_BODY);

        if (bw > 90 && f->osd_mode == OSD_MODE_NEXUS_ISLAND) {
            int best = -1;
            for (int i = 0; i < HUD_MAX_TOASTS; i++) {
                if (f->toasts[i].active && f->toasts[i].type != HUD_TOAST_PANIC &&
                    (best < 0 || f->toasts[i].start_time_us >= f->toasts[best].start_time_us)) {
                    best = i;
                }
            }
            if (best >= 0 && f->toast_slides[best] > 25) {
                const HudToast *tst = &f->toasts[best];
                u8 ta = (u8)((240 * f->toast_slides[best]) / 100);
                renderer_t_fill_rect(t, bx + 60, by + 4, 1, bh - 8, with_alpha(tst->accent_color, ta));
                if (tst->type == HUD_TOAST_VOLUME || tst->type == HUD_TOAST_BRIGHTNESS) {
                    if (tst->type == HUD_TOAST_BRIGHTNESS) {
                        draw_brt_orb(t, bx + 72, cy, 4, tst->current_val, with_alpha(COLOR_YELLOW, ta), with_alpha(th->border, ta));
                    } else {
                        draw_vol_icon(t, bx + 66, cy - 4, tst->current_val, with_alpha(COLOR_CYAN, ta), with_alpha(th->text_dim, ta));
                    }
                    renderer_t_draw_slider(t, bx + 82, cy - 3, bw - 126, 6, tst->current_val, tst->max_val,
                                           with_alpha(tst->accent_color, ta), COLOR_RGBA(35, 42, 58, ta));
                    renderer_t_draw_text_font(t, bx + bw - 38, cy - 4, tst->subtitle, with_alpha(th->text_main, ta), NEXUS_FONT_MICRO);
                } else {
                    /* Both fixed-size fields may be full (including UTF-8).
                     * Account for the separator and one shared terminator. */
                    char msg[sizeof(tst->title) + sizeof(tst->subtitle) + 1];
                    char *mp = nexus_fast_strcpy(msg, tst->title);
                    mp = nexus_fast_strcpy(mp, ": ");
                    nexus_fast_strcpy(mp, tst->subtitle);
                    renderer_t_draw_text_font(t, bx + 66, cy - 4, msg, with_alpha(tst->accent_color, ta), NEXUS_FONT_MICRO);
                }
            }
        }
    } else if (f->mode == HUD_MODE_MINI) {
        renderer_t_fill_circle(t, bx + 9, by + 9, 3, fps_col);
        renderer_t_draw_text_font(t, bx + 16, by + 3, f->line1, with_alpha(th->text_main, tx_a), NEXUS_FONT_BODY);

        int vx = bx + bw - 82;
        draw_brt_orb(t, vx, by + 9, 4, f->brt10, brt_col, with_alpha(th->text_dim, 200));
        draw_vol_icon(t, vx + 10, by + 5, f->vol20, vol_col, with_alpha(th->text_dim, 200));
        char vtxt[12];
        char *vp = nexus_fast_itoa(vtxt, f->vol20);
        nexus_fast_strcpy(vp, "/30");
        renderer_t_draw_text_font(t, vx + 22, by + 5, vtxt, f->vol_flash ? vol_col : th->text_dim, NEXUS_FONT_MICRO);
        renderer_t_draw_battery_icon(t, bx + bw - 23, by + 5, f->batt_pct, f->batt_charging ? th->ok : th->text_dim);
        if (f->batt_charging) renderer_t_draw_battery_charging_bolt(t, bx + bw - 23, by + 5);
    } else {
        renderer_t_draw_pill(t, bx + 6, by + 4, 38, 13, with_alpha(th->accent_soft, bg_a), th->accent, f->mode_tag, th->accent, NEXUS_FONT_MICRO);
        renderer_t_draw_text_font(t, bx + 48, by + 3, f->line1, fps_col, NEXUS_FONT_BODY);

        char bp_str[8];
        char *bpp = nexus_fast_itoa(bp_str, f->batt_pct);
        *bpp++ = '%';
        *bpp = '\0';
        int bpw = renderer_get_text_width_font(bp_str, NEXUS_FONT_MICRO);
        renderer_t_draw_battery_icon(t, bx + bw - bpw - 26, by + 6, f->batt_pct, f->batt_charging ? th->ok : th->text_dim);
        if (f->batt_charging) renderer_t_draw_battery_charging_bolt(t, bx + bw - bpw - 26, by + 6);
        renderer_t_draw_text_font(t, bx + bw - bpw - 6, by + 6, bp_str, f->batt_charging ? th->ok : th->text_main, NEXUS_FONT_MICRO);

        draw_brt_orb(t, bx + 11, by + 25, 4, f->brt10, brt_col, with_alpha(th->text_dim, 200));
        char btxt[12], vtxt[12];
        char *btp = nexus_fast_itoa(btxt, f->brt10);
        nexus_fast_strcpy(btp, "/11");
        renderer_t_draw_text_font(t, bx + 19, by + 21, btxt, f->brt_flash ? brt_col : th->text_dim, NEXUS_FONT_MICRO);

        draw_vol_icon(t, bx + 50, by + 21, f->vol20, vol_col, with_alpha(th->text_dim, 200));
        char *vtp = nexus_fast_itoa(vtxt, f->vol20);
        nexus_fast_strcpy(vtp, "/30");
        renderer_t_draw_text_font(t, bx + 62, by + 21, vtxt, f->vol_flash ? vol_col : th->text_dim, NEXUS_FONT_MICRO);

        int sw = renderer_get_text_width_font(f->batt_sub, NEXUS_FONT_MICRO);
        renderer_t_draw_text_font(t, bx + bw - sw - 6, by + 21, f->batt_sub, th->accent, NEXUS_FONT_MICRO);

        if (f->mode == HUD_MODE_GRAPH) {
            renderer_t_draw_line(t, bx + 6, by + 34, bx + bw - 6, by + 34, with_alpha(th->border, bd_a));
            renderer_t_draw_sparkline(t, bx + 6, by + 36, bw - 12, 18, f->ft_hist, HUD_FT_HIST_LEN, f->ft_head, th->accent);
        }
    }
}

/* Compute HUD rectangle (also used by NEXUS ISLAND toast anchoring!) */
static void get_hud_rect(const HudFrame *f, int *out_x, int *out_y, int *out_w, int *out_h) {
    int bw = (f->mode == HUD_MODE_FPS_ONLY) ? 62 : ((f->mode == HUD_MODE_MINI) ? 214 : 216);
    int bh = (f->mode == HUD_MODE_FPS_ONLY) ? 17 : ((f->mode == HUD_MODE_MINI) ? 19 : ((f->mode == HUD_MODE_GRAPH) ? 58 : 36));

    /* Dynamic Island expansion when FPS ONLY is centered and NEXUS ISLAND has an active toast! */
    if (f->mode == HUD_MODE_FPS_ONLY &&
        (f->pos == HUD_POS_TOP_CENTER || f->pos == HUD_POS_BOT_CENTER) &&
        f->osd_mode == OSD_MODE_NEXUS_ISLAND) {
        int max_slide = 0;
        for (int i = 0; i < HUD_MAX_TOASTS; i++) {
            if (f->toasts[i].active && f->toasts[i].type != HUD_TOAST_PANIC &&
                f->toast_slides[i] > max_slide) {
                max_slide = f->toast_slides[i];
            }
        }
        if (max_slide > 0) {
            bw += (156 * max_slide) / 100;
            bh += (6 * max_slide) / 100;
        }
    }

    int bx;
    if (f->pos == HUD_POS_TOP_LEFT || f->pos == HUD_POS_BOT_LEFT) {
        bx = 6;
    } else if (f->pos == HUD_POS_TOP_CENTER || f->pos == HUD_POS_BOT_CENTER) {
        bx = (HUD_SCREEN_WIDTH - bw) / 2;
    } else {
        bx = HUD_SCREEN_WIDTH - bw - 6;
    }
    int by = (f->pos == HUD_POS_BOT_LEFT || f->pos == HUD_POS_BOT_CENTER || f->pos == HUD_POS_BOT_RIGHT)
             ? (HUD_SCREEN_HEIGHT - bh - 6) : 6;

    *out_x = bx; *out_y = by; *out_w = bw; *out_h = bh;
}

void hud_render_frame(int slot) {
    if (!nexus_module_enabled(NEXUS_MOD_HUD)) return;
    const HudFrame *f = &s_frames[slot];
    if (!f->visible || f->mode == HUD_MODE_OFF) {
        /* XMB playtime badge survives HUD OFF: still draw the compact pill */
        if (!f->visible || !f->pt_show) return;
        const HudFrame *fb = f;
        const NexusTheme *thb = renderer_get_theme(fb->theme_id);
        int tw = renderer_get_text_width_font(fb->pt_str, NEXUS_FONT_MICRO);
        int pw = tw + 26, ph = 15;
        int px = HUD_SCREEN_WIDTH - pw - 6;
        int py = HUD_SCREEN_HEIGHT - ph - 6;
        renderer_fill_round_rect_grad_v(px, py, pw, ph, 5,
                                        with_alpha(thb->bg_top, 255u), with_alpha(thb->bg_bot, 255u));
        renderer_draw_round_rect(px, py, pw, ph, 5, with_alpha(thb->border, 255u));
        renderer_fill_circle(px + 8, py + ph / 2, 3, with_alpha(thb->accent, 255u));
        renderer_draw_text_font(px + 15, py + 4, fb->pt_str, with_alpha(thb->text_main, 255u), NEXUS_FONT_MICRO);
        return;
    }

    /* 100% write-only CPU HUD draw (ZERO GE sync deadlocks, ZERO P2 allocation, ZERO VRAM reads) */
    int bx, by, bw, bh;
    get_hud_rect(f, &bx, &by, &bw, &bh);
    hud_draw_card(renderer_vram_target(), f, bx, by, bw, bh);

    /* --- XMB playtime badge (VOL09): compact bottom-right pill, RAM-only --- */
    if (f->pt_show) {
        const NexusTheme *th = renderer_get_theme(f->theme_id);
        int tw = renderer_get_text_width_font(f->pt_str, NEXUS_FONT_MICRO);
        int pw = tw + 26, ph = 15;
        int px = HUD_SCREEN_WIDTH - pw - 6;
        int py = HUD_SCREEN_HEIGHT - ph - 6;
        int hx2, hy2, hw2, hh2;
        get_hud_rect(f, &hx2, &hy2, &hw2, &hh2);
        if (f->pos == HUD_POS_BOT_RIGHT || f->pos == HUD_POS_BOT_CENTER) {
            py = hy2 - ph - 4;
            if (py < 6) py = 6;
        }
        renderer_fill_round_rect_grad_v(px, py, pw, ph, 5,
                                        with_alpha(th->bg_top, 255u), with_alpha(th->bg_bot, 255u));
        renderer_draw_round_rect(px, py, pw, ph, 5, with_alpha(th->border, 255u));
        renderer_fill_circle(px + 8, py + ph / 2, 3, with_alpha(th->accent, 255u));
        renderer_draw_text_font(px + 15, py + 4, f->pt_str, with_alpha(th->text_main, 255u), NEXUS_FONT_MICRO);
    }
}

/* Also ensure hud_prepare_frame rasterizes s_hud_spr[slot] after setting fields: */

void hud_render_toast(int slot, int overlay_open) {
    const HudFrame *f = &s_frames[slot];
    /* Visible even in HUD OFF / Sony OSD / centered Island / open menu. */
    for (int i = 0; i < HUD_MAX_TOASTS; ++i) {
        const HudToast *t = &f->toasts[i];
        if (!t->active || t->type != HUD_TOAST_PANIC) continue;
        int w1 = renderer_get_text_width_font(t->title, NEXUS_FONT_BODY);
        int w2 = renderer_get_text_width_font(t->subtitle, NEXUS_FONT_BODY);
        int w = (w1 > w2 ? w1 : w2) + 32;
        if (w > HUD_SCREEN_WIDTH - 8) w = HUD_SCREEN_WIDTH - 8;
        int x = (HUD_SCREEN_WIDTH - w) / 2;
        renderer_fill_round_rect(x, 4, w, 32, 5, COLOR_RGBA(161, 24, 12, 255));
        renderer_draw_round_rect(x, 4, w, 32, 5, COLOR_YELLOW);
        renderer_draw_text_font((HUD_SCREEN_WIDTH - w1) / 2, 8, t->title, COLOR_YELLOW, NEXUS_FONT_BODY);
        renderer_draw_text_font((HUD_SCREEN_WIDTH - w2) / 2, 21, t->subtitle, COLOR_WHITE, NEXUS_FONT_BODY);
        return;
    }
    const NexusTheme *th = renderer_get_theme(f->theme_id);

    /* Only skip separate toast boxes when Dynamic Island actually rendered them
     * inside the visible centered FPS ONLY pill. */
    int hud_drawn = nexus_module_enabled(NEXUS_MOD_HUD) && f->visible && f->mode != HUD_MODE_OFF;
    int is_island_center = (!overlay_open && hud_drawn &&
                            f->osd_mode == OSD_MODE_NEXUS_ISLAND &&
                            f->mode == HUD_MODE_FPS_ONLY &&
                            (f->pos == HUD_POS_TOP_CENTER || f->pos == HUD_POS_BOT_CENTER));
    if (is_island_center) return;

    int hx = 6, hy = 6, hw = 180, hh = 30;
    if (f->mode != HUD_MODE_OFF) {
        get_hud_rect(f, &hx, &hy, &hw, &hh);
    }

    int stack_idx = 0;
    for (int i = 0; i < HUD_MAX_TOASTS; i++) {
        const HudToast *t = &f->toasts[i];
        int slide = f->toast_slides[i];
        if (!t->active || slide <= 2) continue;

        int has_bar = (t->type == HUD_TOAST_VOLUME || t->type == HUD_TOAST_BRIGHTNESS);
        /* Compact toast when the menu overlay is open: 148px wide instead of
         * 204px so it never creeps onto the RESET [X] row / HARDWARE INFO
         * card (right card starts at wx+298, w=142 -> ends at x=452). */
        int tw = overlay_open ? 148 : ((f->osd_mode != OSD_MODE_NEXUS_ISLAND) ? 204 : 172);
        int th_h = has_bar ? 30 : 28;
        int tx, ty;

        if (overlay_open || f->osd_mode == OSD_MODE_NEXUS_BOTTOM || f->osd_mode == OSD_MODE_SONY || f->mode == HUD_MODE_OFF) {
            if (overlay_open) {
                /* Menu overlay open: park compact toasts bottom-RIGHT, tucked
                 * into the 22px gap between the right card bottom (y=218) and
                 * the footer separator (y=246), so the footer stays 100%
                 * clean and RESET [X] / HARDWARE INFO stay untouched. */
                tx = HUD_SCREEN_WIDTH - tw - 6;
                int slide_off = ((100 - slide) * (th_h + 10)) / 100;
                ty = (HUD_SCREEN_HEIGHT - th_h - 30) - stack_idx * (th_h + 4) + slide_off;
            } else {
                /* Bottom-center sleek Sony-replacement stack! */
                tx = (HUD_SCREEN_WIDTH - tw) / 2;
                int slide_off = ((100 - slide) * (th_h + 10)) / 100;
                ty = (HUD_SCREEN_HEIGHT - th_h - 8) - stack_idx * (th_h + 4) + slide_off;
            }
        } else {
            /* NEXUS ISLAND corner-anchored stack right above/below HUD! */
            int is_bottom = (f->pos == HUD_POS_BOT_LEFT || f->pos == HUD_POS_BOT_CENTER || f->pos == HUD_POS_BOT_RIGHT);
            if (f->pos == HUD_POS_TOP_LEFT || f->pos == HUD_POS_BOT_LEFT) {
                tx = 6;
            } else if (f->pos == HUD_POS_TOP_CENTER || f->pos == HUD_POS_BOT_CENTER) {
                tx = (HUD_SCREEN_WIDTH - tw) / 2;
            } else {
                tx = HUD_SCREEN_WIDTH - tw - 6;
            }
            int slide_off = ((100 - slide) * 14) / 100;
            if (is_bottom) {
                ty = hy - (stack_idx + 1) * (th_h + 4) + slide_off;
            } else {
                ty = hy + hh + 4 + stack_idx * (th_h + 4) - slide_off;
            }
        }

        u8 a = 255u;
        renderer_fill_round_rect_grad_v(tx, ty, tw, th_h, 7, with_alpha(th->bg_top, a), with_alpha(th->bg_bot, a));
        renderer_draw_round_rect(tx, ty, tw, th_h, 7, with_alpha(t->accent_color, a));
        renderer_fill_round_rect(tx + 3, ty + 4, 3, th_h - 8, 1, with_alpha(t->accent_color, a));

        if (has_bar) {
            if (t->type == HUD_TOAST_BRIGHTNESS) {
                draw_brt_orb(renderer_vram_target(), tx + 16, ty + 14, 5, t->current_val, with_alpha(COLOR_YELLOW, a), with_alpha(th->border, a));
            } else {
                draw_vol_icon(renderer_vram_target(), tx + 11, ty + 10, t->current_val, with_alpha(COLOR_CYAN, a), with_alpha(th->text_dim, a));
            }
            renderer_draw_text_font(tx + 26, ty + 3, t->title, with_alpha(t->accent_color, a), NEXUS_FONT_MICRO);
            int vw = renderer_get_text_width_font(t->subtitle, NEXUS_FONT_MICRO);
            renderer_draw_text_font(tx + tw - vw - 8, ty + 3, t->subtitle, with_alpha(th->text_main, a), NEXUS_FONT_MICRO);
            renderer_draw_slider(tx + 26, ty + 17, tw - 34, 6, t->current_val, t->max_val,
                                 with_alpha(t->accent_color, a), COLOR_RGBA(38, 46, 62, a));
        } else {
            renderer_draw_text_font(tx + 11, ty + 3, t->title, with_alpha(t->accent_color, a), NEXUS_FONT_MICRO);
            renderer_draw_text_font(tx + 11, ty + 14, t->subtitle, with_alpha(th->text_main, a), NEXUS_FONT_BODY);
        }
        stack_idx++;
    }
}

void  hud_get_stats(HudStats *out_stats) { if (out_stats) memcpy(out_stats, &s_stats, sizeof(s_stats)); }
void  hud_get_frametime_hist(u16 *out_hist, int *out_head) {
    if (out_hist) memcpy(out_hist, s_ft_hist, sizeof(s_ft_hist));
    if (out_head) *out_head = s_ft_head;
}
void  hud_set_volume(int vol) {
    if (vol < 0) vol = 0;
    if (vol > 30) vol = 30;
    s_stats.volume = vol;
}
int   hud_get_volume(void) { return s_stats.volume; }
void  hud_set_brightness(int brt) {
    if (brt < 1) brt = 1;
    if (brt > 11) brt = 11;
    s_stats.brightness = brt;
}
int   hud_get_brightness(void) { return s_stats.brightness; }
int hud_get_fps(void) { return (s_stats.fps_x10 + 5) / 10; }
