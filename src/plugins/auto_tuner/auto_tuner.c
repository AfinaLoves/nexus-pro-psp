#include "../../core/bridge_internal.h"
#include "auto_tuner.h"
#include "../../core/config.h"
#include "../../ui/hud.h"
#include "../../ui/renderer.h"
#include "../oc_bus/oc_driver.h"
#include <pspkernel.h>
#ifdef NEXUS_HOST_SIM
/* HOST SIM: scePower stubs (no -lpsppower in showcase harness) */
int scePowerGetBatteryVolt(void)  { return 4080; }
int scePowerGetBatteryTemp(void)  { return 26; }
#else
#include <psppower.h>
#endif
#include <pspsdk.h>
#include <pspiofilemgr.h>
#include <stdio.h>
#include <string.h>

extern volatile u32 g_dbg_fb_ok;

typedef struct {
    int power_mode;
    int fps_mode;
    int flags;
    int found;
} GameProfile;

static int s_is_game = 0;
static int s_tuning = 0;
static int s_flags = 0;
static int s_cur_phys_power = NEXUS_POWER_STOCK;
static int s_pending_power = -1;
static int s_cur_fps = FPS_MODE_AUTO;
static int s_saw_input = 0;
static int s_dip_secs = 0;
static int s_stable_secs = 0;
static int s_guard_state = 0; /* 0=OK, 1=BATT_LOW, 2=THERMAL */
static int s_profile_dirty = 0;
static u64 s_last_tick_us = 0;

static int parse_int_simple(const char *s, int def) {
    if (!s || !*s) return def;
    int v = 0, any = 0;
    while (*s == ' ' || *s == '\t') ++s;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (*s - '0'); ++s; any = 1; }
    return any ? v : def;
}

static int load_profile(const char *gid, GameProfile *out) {
    memset(out, 0, sizeof(*out));
    if (!gid || strlen(gid) < 4) return 0;
    u32 k1 = pspSdkSetK1(0);
    SceUID fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_profiles.cfg" : NEXUS_GAME_PROFILES_PATH, PSP_O_RDONLY, 0);
    if (fd < 0) { pspSdkSetK1(k1); return 0; }
    static char buf[2048];
    int n = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    pspSdkSetK1(k1);
    if (n <= 0) return 0;
    buf[n] = '\0';

    char *p = buf;
    size_t g_len = strlen(gid);
    while (*p) {
        char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') ++eol;
        char saved = *eol;
        *eol = '\0';
        char *eq = strchr(p, '=');
        if (eq && (size_t)(eq - p) == g_len && strncmp(p, gid, g_len) == 0) {
            char *v = eq + 1;
            char *c1 = strchr(v, ',');
            if (c1) {
                *c1 = '\0';
                char *c2 = strchr(c1 + 1, ',');
                if (c2) *c2 = '\0';
                out->power_mode = parse_int_simple(v, NEXUS_POWER_STOCK);
                out->fps_mode   = parse_int_simple(c1 + 1, FPS_MODE_AUTO);
                /* Extended game profiles store cap, not tuner flags, in field 3. */
                out->flags = c2 && !strchr(c2+1, ',') ? parse_int_simple(c2+1, AT_FLAG_LOCKED) : AT_FLAG_LOCKED;
            } else {
                out->power_mode = nexus_config_get()->power_mode;
                out->fps_mode   = parse_int_simple(v, FPS_MODE_AUTO);
                out->flags      = AT_FLAG_LOCKED;
            }
            if (out->power_mode < 0 || out->power_mode >= NEXUS_POWER_COUNT) out->power_mode = NEXUS_POWER_STOCK;
            if (out->fps_mode < 0 || out->fps_mode >= FPS_MODE_COUNT) out->fps_mode = FPS_MODE_AUTO;
            out->found = 1;
            return 1;
        }
        p = saved ? eol + 1 : eol;
        while (*p == '\r' || *p == '\n') ++p;
    }
    return 0;
}

static int save_profile_disk(const char *gid, int power_mode, int fps_mode, int flags) {
    if (!gid || strlen(gid) < 4) return -1;
    u32 k1 = pspSdkSetK1(0);
    static char inbuf[2048];
    static char outbuf[2304];
    int in_len = 0, out_len = 0, updated = 0;

    SceUID fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_profiles.cfg" : NEXUS_GAME_PROFILES_PATH, PSP_O_RDONLY, 0);
    if (fd >= 0) {
        in_len = sceIoRead(fd, inbuf, sizeof(inbuf) - 1);
        sceIoClose(fd);
        if (in_len < 0) in_len = 0;
    }
    inbuf[in_len] = '\0';

    size_t g_len = strlen(gid);
    char *p = inbuf;
    while (*p) {
        char *eol = p;
        while (*eol && *eol != '\n' && *eol != '\r') ++eol;
        char saved = *eol;
        *eol = '\0';
        char *eq = strchr(p, '=');
        if (eq && (size_t)(eq - p) == g_len && strncmp(p, gid, g_len) == 0) {
            int rem = (int)sizeof(outbuf) - out_len;
            if (rem <= 1) { pspSdkSetK1(k1); return -1; }
            char *second = strchr(eq+1, ',');
            if (second) second = strchr(second+1, ',');
            int w = second && strchr(second+1, ',')
                ? snprintf(outbuf+out_len,(size_t)rem,"%s=%d,%d%s\r\n",gid,power_mode,fps_mode,second)
                : snprintf(outbuf+out_len,(size_t)rem,"%s=%d,%d,%d\r\n",gid,power_mode,fps_mode,flags);
            if (w < 0 || w >= rem) { pspSdkSetK1(k1); return -1; }
            out_len += w;
            updated = 1;
        } else if (*p) {
            int rem = (int)sizeof(outbuf) - out_len;
            if (rem <= 1) { pspSdkSetK1(k1); return -1; }
            int w = snprintf(outbuf + out_len, (size_t)rem, "%s\r\n", p);
            if (w < 0 || w >= rem) { pspSdkSetK1(k1); return -1; }
            out_len += w;
        }
        p = saved ? eol + 1 : eol;
        while (*p == '\r' || *p == '\n') ++p;
    }
    if (!updated) {
        int rem = (int)sizeof(outbuf) - out_len;
        if (rem <= 1) { pspSdkSetK1(k1); return -1; }
        int w = snprintf(outbuf + out_len, (size_t)rem,
                         "%s=%d,%d,%d\r\n", gid, power_mode, fps_mode, flags);
        if (w < 0 || w >= rem) { pspSdkSetK1(k1); return -1; }
        out_len += w;
    }

    if (out_len < 0 || (size_t)out_len >= sizeof(outbuf)) { pspSdkSetK1(k1); return -1; }
    fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_profiles.cfg" : NEXUS_GAME_PROFILES_PATH, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    int ok = 0;
    if (fd >= 0) {
        ok = (sceIoWrite(fd, outbuf, out_len) == out_len);
        sceIoClose(fd);
    }
    pspSdkSetK1(k1);
    return ok ? 0 : -1;
}

void auto_tuner_init(int is_game) {
    s_is_game = is_game;
    s_tuning = 0;
    s_flags = 0;
    s_saw_input = 0;
    s_dip_secs = 0;
    s_stable_secs = 0;
    s_guard_state = 0;
    s_profile_dirty = 0;
    s_last_tick_us = 0;
    s_cur_phys_power = NEXUS_POWER_STOCK;
    s_pending_power = -1;
    s_cur_fps = nexus_config_get()->fps_mode;
    if (!is_game) return;

    const char *gid = fps_unlock_get_game_id();
    GameProfile prof;
    if (load_profile(gid, &prof)) {
        if (prof.flags & AT_FLAG_TESTING_552) {
            prof.flags = (prof.flags & ~AT_FLAG_TESTING_552) | AT_FLAG_BAN_552 | AT_FLAG_LOCKED;
            if (prof.power_mode == NEXUS_POWER_FULL_MAX) {
                prof.power_mode = NEXUS_POWER_MAX;
            }
            s_profile_dirty = 1;
            hud_trigger_custom_toast("CRASH GUARD", "MAX banned -> 510 MHz", 2400, COLOR_YELLOW);
        }
        s_flags = prof.flags;
        s_cur_fps = prof.fps_mode;
        fps_unlock_set_mode((FpsUnlockMode)prof.fps_mode);
        nexus_config_get()->fps_mode = prof.fps_mode;
        /* Zero-Crash boot ramp: defer heavy OC (MAX/FULL_MAX) until game finishes
         * ISO/archive unpacking and starts rendering (g_dbg_fb_ok >= 120). */
        if (prof.power_mode == NEXUS_POWER_MAX || prof.power_mode == NEXUS_POWER_FULL_MAX) {
            s_pending_power = prof.power_mode;
            s_cur_phys_power = NEXUS_POWER_STOCK;
            nexus_apply_physical_power_mode(NEXUS_POWER_STOCK);
        } else {
            nexus_apply_power_mode(prof.power_mode);
            s_cur_phys_power = (prof.power_mode == NEXUS_POWER_SMART) ? NEXUS_POWER_MEDIUM : prof.power_mode;
        }
        s_tuning = (prof.power_mode == NEXUS_POWER_SMART) ? 1 : 0;
        char msg[48];
        snprintf(msg, sizeof(msg), "%s | %s",
                 nexus_power_mode_name(prof.power_mode),
                 fps_unlock_mode_name((FpsUnlockMode)prof.fps_mode));
        hud_trigger_custom_toast("GAME PROFILE", msg, 2000, COLOR_GREEN);
        return;
    }

    int cfg_pm = nexus_config_get()->power_mode;
    if (cfg_pm == NEXUS_POWER_SMART) {
        s_tuning = 1;
        s_cur_phys_power = NEXUS_POWER_MEDIUM;
        nexus_apply_physical_power_mode(NEXUS_POWER_MEDIUM);
    } else if (cfg_pm == NEXUS_POWER_MAX || cfg_pm == NEXUS_POWER_FULL_MAX) {
        s_pending_power = cfg_pm;
        s_cur_phys_power = NEXUS_POWER_STOCK;
        nexus_apply_physical_power_mode(NEXUS_POWER_STOCK);
    } else {
        s_cur_phys_power = cfg_pm;
    }
}

void auto_tuner_save_manual(int power_mode, FpsUnlockMode fps_mode) {
    if (!s_is_game) return;
    s_pending_power = -1;
    s_cur_fps = (int)fps_mode;
    s_tuning = (power_mode == NEXUS_POWER_SMART) ? 1 : 0;
    if (power_mode != NEXUS_POWER_SMART) s_cur_phys_power = power_mode;
    s_flags = (s_flags & ~AT_FLAG_TESTING_552) | AT_FLAG_LOCKED;
    save_profile_disk(fps_unlock_get_game_id(), power_mode, (int)fps_mode, s_flags);
    s_profile_dirty = 0;
}

void auto_tuner_flush_safe(void) {
    if (!s_is_game || !s_profile_dirty) return;
    save_profile_disk(fps_unlock_get_game_id(), nexus_config_get()->power_mode, s_cur_fps, s_flags);
    s_profile_dirty = 0;
}

void auto_tuner_retune(void) {
    if (!s_is_game) return;
    s_tuning = 1;
    s_saw_input = 1;
    s_dip_secs = 0;
    s_stable_secs = 0;
    s_flags &= ~AT_FLAG_LOCKED;
    nexus_config_get()->power_mode = NEXUS_POWER_SMART;
    s_cur_phys_power = NEXUS_POWER_STOCK;
    nexus_apply_physical_power_mode(NEXUS_POWER_STOCK);
    hud_trigger_custom_toast("SMART GOVERNOR", "Dynamic scaling active", 2000, COLOR_CYAN);
}

int auto_tuner_is_active(void) { return s_tuning; }
int auto_tuner_get_guard_state(void) { return s_guard_state; }

const char* auto_tuner_status_text(void) {
    if (s_guard_state == 1) return "BATT GUARD (SAFE)";
    if (s_guard_state == 2) return "TEMP GUARD (COOL)";
    if (nexus_config_get()->power_mode == NEXUS_POWER_SMART) return "DYNAMIC ACTIVE";
    return "MANUAL LOCKED";
}

void auto_tuner_tick(int overlay_open, int user_active) {
    if (!s_is_game || overlay_open) return;
    if (user_active) s_saw_input = 1;
    if (g_dbg_fb_ok < 120u) return;

    u64 now = sceKernelGetSystemTimeWide();
    if (s_last_tick_us != 0 && (now - s_last_tick_us) < 1000000ULL) return;
    s_last_tick_us = now;

    NexusConfig *cfg = nexus_config_get();

    /* 1. Thermal & Battery Voltage Safety Guard (ZERO disk I/O!) */
    if (cfg->thermal_guard && oc_driver_is_hw_supported()) {
        int mv = scePowerGetBatteryVolt();
        int tc = scePowerGetBatteryTemp();
        int prev_guard = s_guard_state;
        if (tc >= 46 && tc < 95) {
            s_guard_state = 2;
            s_pending_power = -1;
            if (s_cur_phys_power > NEXUS_POWER_MEDIUM) {
                s_cur_phys_power = NEXUS_POWER_MEDIUM;
                nexus_apply_physical_power_mode(NEXUS_POWER_MEDIUM);
                if (prev_guard != 2) hud_trigger_custom_toast("THERMAL GUARD", "46C+ -> Safe 450 MHz", 2200, COLOR_YELLOW);
            }
            return;
        } else if (mv > 1000 && mv < 3550) {
            s_guard_state = 1;
            s_pending_power = -1;
            if (s_cur_phys_power > NEXUS_POWER_STOCK) {
                s_cur_phys_power = NEXUS_POWER_STOCK;
                nexus_apply_physical_power_mode(NEXUS_POWER_STOCK);
                if (prev_guard != 1) hud_trigger_custom_toast("BATTERY GUARD", "Low V -> Safe 333 MHz", 2200, COLOR_YELLOW);
            }
            return;
        } else {
            s_guard_state = 0;
        }
    } else {
        s_guard_state = 0;
    }

    /* 1b. Deferred safe OC ramp after game boot completes (prevents power-off on ISO unpack) */
    if (s_pending_power >= 0 && oc_driver_is_hw_supported()) {
        int target = s_pending_power;
        if (s_cur_phys_power == target) {
            s_pending_power = -1;
            return;
        }
        int next = target;
        if ((target == NEXUS_POWER_MAX || target == NEXUS_POWER_FULL_MAX) &&
            (s_cur_phys_power == NEXUS_POWER_STOCK || s_cur_phys_power == NEXUS_POWER_ECO)) {
            next = NEXUS_POWER_MEDIUM;
        }
        s_cur_phys_power = next;
        nexus_apply_physical_power_mode(next);
        if (next == target) s_pending_power = -1;
        return;
    }

    /* 2. Dynamic Smart Governor (only when mode == SMART) */
    if (cfg->power_mode != NEXUS_POWER_SMART || !s_saw_input) return;

    HudStats st;
    hud_get_stats(&st);
    int fps = st.fps_x10 / 10;
    if (fps <= 2) return;

    /* Detect real dips (14..26 or 35..54) -> step up */
    int is_dip = ((fps >= 14 && fps <= 26) || (fps >= 35 && fps <= 54));
    if (is_dip) {
        s_stable_secs = 0;
        if (++s_dip_secs >= 2) {
            s_dip_secs = 0;
            int next_p = s_cur_phys_power;
            int cal_cpu = 546, cal_bus = 273, cal_ok = 0;
            nexus_get_calibrated_max(&cal_cpu, &cal_bus, &cal_ok);
            (void)cal_bus; (void)cal_ok;
            if (s_cur_phys_power <= NEXUS_POWER_ECO)       next_p = NEXUS_POWER_DAILY;
            else if (s_cur_phys_power == NEXUS_POWER_DAILY) next_p = NEXUS_POWER_MEDIUM;
            else if (s_cur_phys_power == NEXUS_POWER_MEDIUM && cal_cpu >= 450) next_p = NEXUS_POWER_MAX;
            else if (s_cur_phys_power == NEXUS_POWER_MAX && cal_cpu > 510 && !(s_flags & AT_FLAG_BAN_552)) next_p = NEXUS_POWER_FULL_MAX;

            if (next_p != s_cur_phys_power && oc_driver_is_hw_supported()) {
                s_cur_phys_power = next_p;
                nexus_apply_physical_power_mode(next_p);
                char msg[40];
                snprintf(msg, sizeof(msg), "Smart -> %s", nexus_power_mode_name(next_p));
                hud_trigger_custom_toast("SMART BOOST", msg, 1500, COLOR_CYAN);
            }
        }
        return;
    }

    /* Sustained rock-solid FPS for 15s -> gently step down to save battery */
    s_dip_secs = 0;
    if (fps >= 58 || (fps >= 29 && fps <= 31)) {
        if (++s_stable_secs >= 15) {
            s_stable_secs = 0;
            if (s_cur_phys_power > NEXUS_POWER_ECO && oc_driver_is_hw_supported()) {
                int down_p = (s_cur_phys_power == NEXUS_POWER_FULL_MAX) ? NEXUS_POWER_MAX :
                             (s_cur_phys_power == NEXUS_POWER_MAX)      ? NEXUS_POWER_MEDIUM :
                                                                          NEXUS_POWER_ECO;
                s_cur_phys_power = down_p;
                nexus_apply_physical_power_mode(down_p);
            }
        }
    }
}
