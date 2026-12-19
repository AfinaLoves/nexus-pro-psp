#include "config.h"
#include "bridge_internal.h"
#include "i18n/i18n.h"
#include <limits.h>
#include "cal_passport.h"
#include "oc_driver.h"
#include "../ui/hud.h"
#include "../ui/renderer.h"
#include <pspkernel.h>
#ifndef NEXUS_HOST_SIM
#include <psppower.h>
#endif
#ifndef NEXUS_HOST_SIM
#include <pspsdk.h>
#endif
#include <pspiofilemgr.h>
#include <stdio.h>
#include <string.h>

static NexusConfig s_cfg;
static volatile int s_save_pending = 0;
static int s_cal_cpu_mhz = NEXUS_DEFAULT_SAFE_CPU_MHZ;
static int s_cal_bus_mhz = NEXUS_DEFAULT_SAFE_BUS_MHZ;
static int s_cal_ok = 0;
static int s_cal_autofinalized = 0;

_Static_assert(sizeof(NexusAllInOneDisk) == 148, "NexusAllInOneDisk ABI mismatch");

void nexus_cal_load_passport(void) {
    const char *path = (nexus_storage()[0] == 'e') ? "ef0:/seplugins/nexus_allinone.bin" : NEXUS_AIO_STATE_PATH;
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return;
    NexusAllInOneDisk disk;
    int got = sceIoRead(fd, &disk, sizeof(disk));
    sceIoClose(fd);
    if (got != (int)sizeof(disk)) return;

    if (nexus_cal_try_autofinalize(&disk)) {
        SceUID wfd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
        if (wfd >= 0) {
            (void)sceIoWrite(wfd, &disk, sizeof(disk));
            sceIoClose(wfd);
        }
        s_cal_autofinalized = 1;
    }

    int cpu = NEXUS_DEFAULT_SAFE_CPU_MHZ;
    int bus = NEXUS_DEFAULT_SAFE_BUS_MHZ;
    if (nexus_cal_compute_safe_limits(&disk, &cpu, &bus)) {
        s_cal_cpu_mhz = cpu;
        s_cal_bus_mhz = bus;
        s_cal_ok = 1;
    }
}

int nexus_cal_consume_autofinalized(void) {
    int v = s_cal_autofinalized;
    s_cal_autofinalized = 0;
    return v;
}

void nexus_get_calibrated_max(int *out_cpu_mhz, int *out_bus_mhz, int *out_calibrated) {
    if (out_cpu_mhz) *out_cpu_mhz = s_cal_cpu_mhz;
    if (out_bus_mhz) *out_bus_mhz = s_cal_bus_mhz;
    if (out_calibrated) *out_calibrated = s_cal_ok;
}

static int parse_int(const char *s, int def) {
    if (!s || !*s) return def;
    int sign = 1, val = 0, any = 0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { sign = -1; s++; }
    while (*s >= '0' && *s <= '9') { if (val > (INT_MAX - (*s - '0')) / 10) return def; val = val * 10 + (*s - '0'); s++; any = 1; }
    return any ? sign * val : def;
}

void nexus_config_init_defaults(NexusConfig *cfg) {
    if (!cfg) return;
    cfg->power_mode      = NEXUS_POWER_STOCK; /* Always safe 333MHz boot default */
    cfg->hud_mode        = 3;                 /* PRO BAR default */
    cfg->hud_pos         = HUD_POS_TOP_RIGHT;
    cfg->hud_opacity     = 4;                 /* 70% translucent default */
    cfg->osd_mode        = OSD_MODE_NEXUS_ISLAND;
    cfg->enabled_modules = NEXUS_MOD_DEFAULT_MASK;
    cfg->graphs_enabled  = (cfg->enabled_modules & NEXUS_MOD_GRAPHS) ? 1 : 0;
    cfg->ui_theme        = 0;                 /* CYBER CYAN */
    cfg->thermal_guard   = 1;                 /* Safety Guard ON by default */
    cfg->volume_step     = 18;                /* 18/30 (60%) default */
    cfg->brightness_step = 7;                 /* 7/11 default */
    cfg->shader_mode     = 0;
    cfg->aa_mode         = 0;
    cfg->fps_mode        = 1;
    cfg->fps_cap         = FPS_CAP_OFF;
    cfg->fps_cap2        = FPS_CAP2_MENU_OFF;
    cfg->audio_preset    = 0;
    cfg->stick_mode      = 0;
    cfg->swap_xo         = 0;
    cfg->swap_dpad       = 0;
    cfg->xmb_stick       = 1;                 /* XMB analog stick ON by default */
    cfg->remap_preset    = 0;                 /* Button remap OFF by default */
    cfg->lang            = 0;
    cfg->pt_badge        = 1;                 /* XMB playtime badge ON by default */
    cfg->night_rider     = 0;                 /* NIGHT RIDER OFF by default */
    cfg->auto_backup     = 0;                 /* Smart Save Manager OFF by default */
}

int nexus_module_enabled(uint32_t mod_bit) {
    return (s_cfg.enabled_modules & mod_bit) != 0u;
}

void nexus_module_set_enabled(uint32_t mod_bit, int on) {
    if (on) s_cfg.enabled_modules |= (mod_bit & NEXUS_MOD_ALL_MASK);
    else    s_cfg.enabled_modules &= ~(mod_bit & NEXUS_MOD_ALL_MASK);
    s_cfg.graphs_enabled = (s_cfg.enabled_modules & NEXUS_MOD_GRAPHS) ? 1 : 0;
}

const char* nexus_module_name(int idx, int lang) {
    static const char *const en[NEXUS_MOD_COUNT] = {
        "Brightness Pro (11)", "OSD & Volume (30)", "HUD Overlay", "Screenshot BMP",
        "Input Pro", "FPS Unlock & Cap", "Analytics Graphs",
        "Smart HOLD+ Eco", "Playtime Tracker"
    };
    static const char *const r[NEXUS_MOD_COUNT] = {
        "Яркость Pro (11)", "OSD и Звук (30)", "Игровой HUD", "Скриншот BMP",
        "Input Pro (Стик)", "FPS Разлок/Лимит", "Графики (День)",
        "Умный HOLD+ Эко", "Трекер часов игр"
    };
    if (idx < 0 || idx >= NEXUS_MOD_COUNT) return "?";
    static const char *const jp[NEXUS_MOD_COUNT] = {
        "あかるさ (11)", "OSD と おんりょう", "ゲーム HUD", "スクリーンショット",
        "スティック", "FPS せいぎょ", "グラフ",
        "HOLD+ エコ", "プレイじかん"
    };
    return NX_TEXT(lang, en[idx], r[idx], jp[idx]);
}

const char* nexus_module_desc(int idx, int lang) {
    static const char *const en[NEXUS_MOD_COUNT] = {
        "11-step LCD brightness & Screen Off",
        "30-step vol, Sony OSD replace & hold",
        "FPS, frametime, battery & clocks HUD",
        "Zero-malloc 24-bit BMP capture",
        "Anti-drift deadzone, X/O & D-Pad swap",
        "Frame pacing and FPS cap",
        "1m/1h/Day graphs saved to ms0:",
        "Screen OFF + ECO clocks on HOLD",
        "Auto-saves hours per GameID (5m)"
    };
    static const char *const r[NEXUS_MOD_COUNT] = {
        "11 уровней яркости + откл. экрана",
        "30 шагов звука, вырезка Sony OSD",
        "Оверлей FPS, батареи и частот",
        "Безопасный BMP скриншот на паузе",
        "Анти-дрифт стика, X/O и D-Pad swap",
        "Ритм кадров и лимит FPS",
        "Графики 1м/1ч/День с памятью дня",
        "Гасит экран + ECO при рычаге HOLD",
        "Автосейв часов по играм каждые 5м"
    };
    if (idx < 0 || idx >= NEXUS_MOD_COUNT) return "";
    static const char *const jp[NEXUS_MOD_COUNT] = {
        "あかるさと がめんオフ", "おんりょう 30 ステップ", "FPS と バッテリー",
        "BMP で ほぞん", "スティックと ボタン", "FPS と フレームかんかく",
        "バッテリーの きろく",
        "HOLD で せつでん", "ゲームごとに きろく"
    };
    return NX_TEXT(lang, en[idx], r[idx], jp[idx]);
}

int nexus_module_needs_restart(int idx) {
    return (idx == 5) ? 1 : 0; /* FPS Unlock hook at boot */
}

NexusConfig* nexus_config_get(void) { return &s_cfg; }

int nexus_config_load(NexusConfig *cfg) {
    nexus_config_init_defaults(cfg);
    SceUID fd = sceIoOpen(nexus_storage()[0] == 'e' ? "ef0:/seplugins/nexus_core.ini" : NEXUS_INI_PATH, PSP_O_RDONLY, 0);
    if (fd < 0) return -1;
    char buf[768];
    int n = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (n <= 0) return -1;
    buf[n] = '\0';

    char *p = buf;
    while (*p) {
        char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') eol++;
        char saved = *eol;
        *eol = '\0';
        char *eq = strchr(p, '=');
        if (eq) {
            *eq = '\0';
            char *k = p, *v = eq + 1;
            while (*k == ' ' || *k == '\t') k++;
            char *ke = eq > k ? eq - 1 : k;
            while (ke > k && (*ke == ' ' || *ke == '\t')) *ke-- = '\0';
            int val;
            if (strcmp(k, "power_mode") == 0) {
                val = parse_int(v, NEXUS_POWER_STOCK);
                if (val >= 0 && val < NEXUS_POWER_COUNT) cfg->power_mode = val;
            } else if (strcmp(k, "hud_mode") == 0) {
                val = parse_int(v, 3);
                if (val >= 0 && val <= 4) cfg->hud_mode = val;
            } else if (strcmp(k, "hud_pos") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < HUD_POS_COUNT) cfg->hud_pos = val;
            } else if (strcmp(k, "hud_opacity") == 0) {
                val = parse_int(v, 4);
                if (val >= 0 && val <= 6) cfg->hud_opacity = val;
            } else if (strcmp(k, "osd_mode") == 0) {
                val = parse_int(v, OSD_MODE_NEXUS_ISLAND);
                if (val >= 0 && val < OSD_MODE_COUNT) cfg->osd_mode = val;
            } else if (strcmp(k, "graphs_enabled") == 0) {
                int ge = parse_int(v, 0) ? 1 : 0;
                cfg->graphs_enabled = ge;
                if (ge) cfg->enabled_modules |= NEXUS_MOD_GRAPHS;
                else    cfg->enabled_modules &= ~NEXUS_MOD_GRAPHS;
            } else if (strcmp(k, "enabled_modules") == 0) {
                val = parse_int(v, (int)NEXUS_MOD_DEFAULT_MASK);
                cfg->enabled_modules = ((uint32_t)val) & NEXUS_MOD_ALL_MASK;
                cfg->graphs_enabled = (cfg->enabled_modules & NEXUS_MOD_GRAPHS) ? 1 : 0;
            } else if (strcmp(k, "fps_cap") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < FPS_CAP_COUNT) cfg->fps_cap = val;
            } else if (strcmp(k, "fps_cap2") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < FPS_CAP2_MENU_COUNT) cfg->fps_cap2 = val;
            } else if (strcmp(k, "ui_theme") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < NEXUS_THEME_COUNT) cfg->ui_theme = val;
            } else if (strcmp(k, "thermal_guard") == 0) {
                cfg->thermal_guard = parse_int(v, 1) ? 1 : 0;
            } else if (strcmp(k, "volume_step") == 0) {
                val = parse_int(v, 18);
                if (val >= 0 && val <= 30) cfg->volume_step = val;
            } else if (strcmp(k, "brightness_step") == 0) {
                val = parse_int(v, 7);
                if (val >= 1 && val <= 11) cfg->brightness_step = val;
            } else if (strcmp(k, "shader_mode") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < 8) cfg->shader_mode = val;
            } else if (strcmp(k, "aa_mode") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < 4) cfg->aa_mode = val;
            } else if (strcmp(k, "fps_mode") == 0) {
                val = parse_int(v, 1);
                if (val >= 0 && val < 5) cfg->fps_mode = val;
            } else if (strcmp(k, "audio_preset") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < 5) cfg->audio_preset = val;
            } else if (strcmp(k, "stick_mode") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < 5) cfg->stick_mode = val;
            } else if (strcmp(k, "swap_xo") == 0) {
                cfg->swap_xo = parse_int(v, 0) ? 1 : 0;
            } else if (strcmp(k, "swap_dpad") == 0) {
                cfg->swap_dpad = parse_int(v, 0) ? 1 : 0;
            } else if (strcmp(k, "xmb_stick") == 0) {
                cfg->xmb_stick = parse_int(v, 1) ? 1 : 0;
            } else if (strcmp(k, "remap_preset") == 0) {
                val = parse_int(v, 0);
                if (val >= 0 && val < 5) cfg->remap_preset = val;
            } else if (strcmp(k, "lang") == 0) {
                val = parse_int(v, 0);
                cfg->lang = (val >= 0 && val < NEXUS_LANG_COUNT) ? val : NEXUS_LANG_EN;
            } else if (strcmp(k, "pt_badge") == 0) {
                cfg->pt_badge = parse_int(v, 1) ? 1 : 0;
            } else if (strcmp(k, "night_rider") == 0) {
                cfg->night_rider = parse_int(v, 0) ? 1 : 0;
            } else if (strcmp(k, "auto_backup") == 0) {
                cfg->auto_backup = parse_int(v, 0) ? 1 : 0;
            }
        }
        p = saved ? eol + 1 : eol;
        while (*p == '\r' || *p == '\n') p++;
    }
    return 0;
}

int nexus_config_save(const NexusConfig *cfg) {
    if (!cfg) return -1;
#ifndef NEXUS_HOST_SIM
    u32 k1 = pspSdkSetK1(0);
#endif
    SceUID fd = sceIoOpen(nexus_storage()[0] == 'e' ? "ef0:/seplugins/nexus_core.ini" : NEXUS_INI_PATH, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
#ifndef NEXUS_HOST_SIM
        pspSdkSetK1(k1);
#endif
        return -1;
    }
    char buf[704];
    int len = snprintf(buf, sizeof(buf),
        "# Project Nexus Pro v4.0\r\n"
        "enabled_modules = %u\r\n"
        "power_mode = %d\r\n"
        "hud_mode = %d\r\n"
        "hud_pos = %d\r\n"
        "hud_opacity = %d\r\n"
        "osd_mode = %d\r\n"
        "graphs_enabled = %d\r\n"
        "ui_theme = %d\r\n"
        "thermal_guard = %d\r\n"
        "volume_step = %d\r\n"
        "brightness_step = %d\r\n"
        "shader_mode = %d\r\n"
        "aa_mode = %d\r\n"
        "fps_mode = %d\r\n"
        "fps_cap = %d\r\n"
        "fps_cap2 = %d\r\n"
        "audio_preset = %d\r\n"
        "stick_mode = %d\r\n"
        "swap_xo = %d\r\n"
        "swap_dpad = %d\r\n"
        "xmb_stick = %d\r\n"
        "remap_preset = %d\r\n"
        "lang = %d\r\n"
        "pt_badge = %d\r\n"
        "night_rider = %d\r\n"
        "auto_backup = %d\r\n",
        (unsigned)cfg->enabled_modules,
        cfg->power_mode, cfg->hud_mode, cfg->hud_pos, cfg->hud_opacity,
        cfg->osd_mode, cfg->graphs_enabled, cfg->ui_theme,
        cfg->thermal_guard, cfg->volume_step, cfg->brightness_step, cfg->shader_mode,
        cfg->aa_mode, cfg->fps_mode, cfg->fps_cap, cfg->fps_cap2, cfg->audio_preset, cfg->stick_mode,
        cfg->swap_xo, cfg->swap_dpad, cfg->xmb_stick, cfg->remap_preset, cfg->lang,
        cfg->pt_badge, cfg->night_rider, cfg->auto_backup);
    int ok = (len > 0 && len < (int)sizeof(buf) && sceIoWrite(fd, buf, len) == len);
    sceIoClose(fd);
#ifndef NEXUS_HOST_SIM
    pspSdkSetK1(k1);
#endif
    return ok ? 0 : -1;
}

void nexus_config_request_save(void) {
    int irq = sceKernelCpuSuspendIntr();
    s_save_pending = 1;
    sceKernelCpuResumeIntr(irq);
}

int nexus_config_flush(void) {
    int irq = sceKernelCpuSuspendIntr();
    int pending = s_save_pending;
    s_save_pending = 0;
    sceKernelCpuResumeIntr(irq);
    if (!pending) return 0;
    return nexus_config_save(&s_cfg);
}

const char* nexus_power_mode_name(int mode) {
    switch (mode) {
        case NEXUS_POWER_ECO:      return "ECO";
        case NEXUS_POWER_MEDIUM:   return "MED";
        case NEXUS_POWER_MAX:      return "HIGH";
        case NEXUS_POWER_FULL_MAX: return "SAFE+";
        case NEXUS_POWER_SMART:    return "SMART";
        case NEXUS_POWER_DAILY:    return "DAILY";
        default:                   return "333";
    }
}

const char* nexus_power_mode_desc(int mode) {
    static char s_buf[2][40];
    static int s_slot = 0;
    char *b = s_buf[s_slot++ & 1];
    switch (mode) {
        case NEXUS_POWER_ECO:      return "ECO 333/166 (Undervolt)";
        case NEXUS_POWER_MEDIUM:   return "MED 450/225 (Stock V)";
        case NEXUS_POWER_MAX:      return "HIGH 510/255 (Stock V)";
        case NEXUS_POWER_FULL_MAX:
            snprintf(b, 40, s_cal_ok ? "CAL %d/%d (Safe Max)" : "SAFE %d/%d (No Cal)",
                     s_cal_cpu_mhz, s_cal_bus_mhz);
            return b;
        case NEXUS_POWER_SMART:
            snprintf(b, 40, "SMART AUTO (333-%d Dyn)", s_cal_cpu_mhz);
            return b;
        case NEXUS_POWER_DAILY:    return "DAILY 366/183 (09g Sweet)";
        default:                   return "STOCK 333/166 (Default)";
    }
}

/* RU-подписи режимов питания для PERF-вкладки (RU-локаль UI) */
const char* nexus_power_mode_desc_ru(int mode) {
    static char s_buf[2][40];
    static int s_slot = 0;
    char *b = s_buf[s_slot++ & 1];
    switch (mode) {
        case NEXUS_POWER_ECO:      return "ЭКО 333/166 (недовольтаж)";
        case NEXUS_POWER_MEDIUM:   return "СРЕДН 450/225 (сток V)";
        case NEXUS_POWER_MAX:      return "ВЫС 510/255 (сток V)";
        case NEXUS_POWER_FULL_MAX:
            snprintf(b, 40, s_cal_ok ? "ПАСПОРТ %d/%d (Авто)" : "БЕЗ ПАСП. %d/%d",
                     s_cal_cpu_mhz, s_cal_bus_mhz);
            return b;
        case NEXUS_POWER_SMART:
            snprintf(b, 40, "АВТО (333-%d динам.)", s_cal_cpu_mhz);
            return b;
        case NEXUS_POWER_DAILY:    return "ДЕНИ 366/183 (зол 09g)";
        default:                   return "СТОК 333/166 (база)";
    }
}

const char* nexus_fps_cap_name(int cap) {
    switch (cap) {
        case FPS_CAP_20: return "20 FPS";
        case FPS_CAP_30: return "30 FPS";
        case FPS_CAP_40: return "40 FPS";
        case FPS_CAP_45: return "45 FPS";
        case FPS_CAP_50: return "50 FPS";
        case FPS_CAP_60: return "60 FPS";
        default:         return "OFF (UNLIMITED)";
    }
}

uint32_t nexus_fps_cap_us(int cap) {
    switch (cap) {
        case FPS_CAP_20: return 50000u;
        case FPS_CAP_30: return 33333u;
        case FPS_CAP_40: return 25000u;
        case FPS_CAP_45: return 22222u;
        case FPS_CAP_50: return 20000u;
        case FPS_CAP_60: return 16667u;
        default:         return 0u;
    }
}

const char* nexus_hud_opacity_name(int op) {
    switch (op) {
        case 0:  return "5%";
        case 1:  return "15%";
        case 2:  return "30%";
        case 3:  return "50%";
        case 4:  return "70%";
        case 5:  return "85%";
        default: return "100%";
    }
}

uint8_t nexus_hud_opacity_alpha(int op) {
    switch (op) {
        case 0:  return 13u;
        case 1:  return 38u;
        case 2:  return 76u;
        case 3:  return 128u;
        case 4:  return 178u;
        case 5:  return 216u;
        default: return 255u;
    }
}

const char* nexus_osd_mode_name(int mode) {
    switch (mode) {
        case OSD_MODE_SONY:         return "SONY STOCK";
        case OSD_MODE_NEXUS_BOTTOM: return "NEXUS BOTTOM";
        default:                    return "NEXUS ISLAND";
    }
}

static OcStatus apply_clamped_clocks(int target_cpu_mhz, int target_bus_mhz) {
    int cap_cpu = (s_cal_cpu_mhz >= 333) ? s_cal_cpu_mhz : NEXUS_DEFAULT_SAFE_CPU_MHZ;
    int cap_bus = (s_cal_bus_mhz >= 166) ? s_cal_bus_mhz : NEXUS_DEFAULT_SAFE_BUS_MHZ;
    if (target_cpu_mhz > cap_cpu) target_cpu_mhz = cap_cpu;
    if (target_bus_mhz > cap_bus) target_bus_mhz = cap_bus;
    if (target_cpu_mhz <= 333) {
        return oc_driver_restore_stock();
    }
    if (target_bus_mhz > target_cpu_mhz / 2) target_bus_mhz = target_cpu_mhz / 2;
    uint32_t cpu_khz = (uint32_t)target_cpu_mhz * 1000U;
    uint32_t bus_khz = (uint32_t)target_bus_mhz * 1000U;
    uint32_t need_pll = (bus_khz * 2U > cpu_khz) ? (bus_khz * 2U) : cpu_khz;
    uint32_t max_pll = ((need_pll + 5999U) / 6000U) * 6000U;
    if (max_pll < 336000U) max_pll = 336000U;
#ifndef NEXUS_HOST_SIM
    /* Safe stepped ramp when jumping from low XMB clocks (222/333) to >450 MHz:
     * step through stock 333/166 (lifts Vcore) and 450/225 before 510+ MHz. */
    if (target_cpu_mhz > 450) {
        int cur_cpu = scePowerGetCpuClockFrequency();
        if (cur_cpu > 0 && cur_cpu < 330) {
            (void)oc_driver_restore_stock();
            sceKernelDelayThread(15000);
        }
        if (cur_cpu <= 0 || cur_cpu < 444) {
            (void)oc_driver_set_clocks(450000U, 225000U, 450000U);
            sceKernelDelayThread(15000);
        }
    }
#endif
    return oc_driver_set_clocks(cpu_khz, bus_khz, max_pll);
}

int nexus_apply_physical_power_mode(int mode) {
    /* Accept every physical mode (incl. DAILY=6); SMART is handled by caller */
    if (mode < 0 || mode >= NEXUS_POWER_COUNT || mode == NEXUS_POWER_SMART) return -1;
    if (!oc_driver_is_hw_supported()) return 0;
    if (!s_cal_ok && mode != NEXUS_POWER_STOCK && mode != NEXUS_POWER_ECO) return -1;

    OcStatus st = OC_OK;
    if (mode == NEXUS_POWER_STOCK) {
        oc_driver_set_eco_undervolt(0);
        st = oc_driver_restore_stock();
    } else if (mode == NEXUS_POWER_ECO) {
        oc_driver_set_eco_undervolt(1);
        st = oc_driver_restore_stock();
        if (st == OC_OK) {
            OcDriverStatus ds;
            if (oc_driver_get_status(&ds) == OC_OK && ds.vcore_supported) {
                int eco_v = ds.vcore_stock_max + 0x100;
                if (eco_v > 0x700) eco_v = 0x700;
                oc_driver_set_vcore(eco_v);
            }
        }
    } else if (mode == NEXUS_POWER_MEDIUM) {
        oc_driver_set_eco_undervolt(0);
        st = apply_clamped_clocks(450, 225);
    } else if (mode == NEXUS_POWER_MAX) {
        oc_driver_set_eco_undervolt(0);
        st = apply_clamped_clocks(510, 255);
    } else if (mode == NEXUS_POWER_DAILY) {
        oc_driver_set_eco_undervolt(0);
        st = apply_clamped_clocks(366, 183);
    } else if (mode == NEXUS_POWER_FULL_MAX) {
        /* Uses NexusCalV2 passport (nexus_allinone.bin) or safe 444/222 uncalibrated cap */
        oc_driver_set_eco_undervolt(0);
        st = apply_clamped_clocks(s_cal_cpu_mhz, s_cal_bus_mhz);
    }
    return (st == OC_OK) ? 0 : -1;
}

int nexus_apply_power_mode(int mode) {
    if (mode < 0 || mode >= NEXUS_POWER_COUNT) return -1;
    if (!s_cal_ok && mode != NEXUS_POWER_STOCK && mode != NEXUS_POWER_ECO) return -1;
    if (mode == NEXUS_POWER_SMART) {
        s_cfg.power_mode = NEXUS_POWER_SMART;
        /* Start Smart Governor at safe balanced 450 MHz; auto_tuner dynamically scales */
        return nexus_apply_physical_power_mode(NEXUS_POWER_MEDIUM);
    }
    int rc = nexus_apply_physical_power_mode(mode);
    if (rc == 0) {
        s_cfg.power_mode = mode;
    }
    return rc;
}

static volatile int s_pending_power_mode = -1;
static volatile int s_pending_hot_reload = -1;
static volatile int s_pending_save_all   = 0;

void nexus_request_power_mode(int mode) {
    int irq = sceKernelCpuSuspendIntr();
    s_pending_power_mode = mode;
    sceKernelCpuResumeIntr(irq);
}
int nexus_consume_power_mode(int *out_mode) {
    int irq = sceKernelCpuSuspendIntr();
    int m = s_pending_power_mode;
    if (m >= 0) s_pending_power_mode = -1;
    sceKernelCpuResumeIntr(irq);
    if (m < 0) return 0;
    if (out_mode) *out_mode = m;
    return 1;
}
void nexus_request_hot_reload(int action) {
    int irq = sceKernelCpuSuspendIntr();
    s_pending_hot_reload = action;
    sceKernelCpuResumeIntr(irq);
}
int nexus_consume_hot_reload(int *out_action) {
    int irq = sceKernelCpuSuspendIntr();
    int a = s_pending_hot_reload;
    if (a >= 0) s_pending_hot_reload = -1;
    sceKernelCpuResumeIntr(irq);
    if (a < 0) return 0;
    if (out_action) *out_action = a;
    return 1;
}
void nexus_request_save_all(void) {
    int irq = sceKernelCpuSuspendIntr();
    s_pending_save_all = 1;
    sceKernelCpuResumeIntr(irq);
}
int nexus_consume_save_all(void) {
    int irq = sceKernelCpuSuspendIntr();
    int v = s_pending_save_all;
    s_pending_save_all = 0;
    sceKernelCpuResumeIntr(irq);
    return v;
}
