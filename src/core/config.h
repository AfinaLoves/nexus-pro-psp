#ifndef NEXUS_CONFIG_H
#define NEXUS_CONFIG_H

#include <stdint.h>

#define NEXUS_INI_PATH "ms0:/seplugins/nexus_core.ini"

typedef enum {
    NEXUS_POWER_STOCK    = 0,  /* 333 / 166 MHz @ Stock Vcore */
    NEXUS_POWER_ECO      = 1,  /* 333 / 166 MHz @ Eco Undervolt (0x600) */
    NEXUS_POWER_MEDIUM   = 2,  /* 450 / 225 MHz @ Stock Vcore */
    NEXUS_POWER_MAX      = 3,  /* 510 / 255 MHz @ Stock Vcore */
    NEXUS_POWER_FULL_MAX = 4,  /* 546 / 273 MHz @ Safe Verified Burn-In Cap */
    NEXUS_POWER_SMART    = 5,  /* Dynamic Governor (ECO..546 MHz + Batt/Thermal Guard) */
    NEXUS_POWER_DAILY    = 6,  /* 366 / 183 MHz @ Eco Vcore - 09g golden daily sweet spot */
    NEXUS_POWER_COUNT    = 7
} NexusPowerMode;

typedef enum {
    HUD_POS_TOP_RIGHT  = 0,
    HUD_POS_TOP_CENTER = 1,
    HUD_POS_TOP_LEFT   = 2,
    HUD_POS_BOT_RIGHT  = 3,
    HUD_POS_BOT_CENTER = 4,
    HUD_POS_BOT_LEFT   = 5,
    HUD_POS_COUNT      = 6
} NexusHudPos;

typedef enum {
    FPS_CAP_OFF = 0,
    FPS_CAP_20  = 1,
    FPS_CAP_30  = 2,
    FPS_CAP_40  = 3,
    FPS_CAP_45  = 4,
    FPS_CAP_50  = 5,
    FPS_CAP_60  = 6,
    FPS_CAP_COUNT = 7
} NexusFpsCap;

/* Smart FPS Unlock v2 (VOL13): menu cycle OFF / 30 / 40 / 45 / 60.
 * Values map 1:1 to FpsCap2Mode in plugins/fps_unlock/fps_unlock.h. */
typedef enum {
    FPS_CAP2_MENU_OFF = 0,
    FPS_CAP2_MENU_30  = 1,
    FPS_CAP2_MENU_40  = 2,
    FPS_CAP2_MENU_45  = 3,
    FPS_CAP2_MENU_60  = 4,
    FPS_CAP2_MENU_COUNT = 5
} NexusFpsCap2;

typedef enum {
    OSD_MODE_SONY         = 0,  /* Native Sony impose.prx OSD (100% passthrough) */
    OSD_MODE_NEXUS_BOTTOM = 1,  /* Suppress Sony OSD + Nexus bottom-center bar */
    OSD_MODE_NEXUS_ISLAND = 2,  /* Suppress Sony OSD + Dynamic Island / HUD-anchored toasts */
    OSD_MODE_COUNT        = 3
} NexusOsdMode;

/* Toggleable sub-plugins bitmask (OC & Power is core & always active) */
#define NEXUS_MOD_BRIGHTNESS  (1u << 0)  /* 11-step Brightness Pro + Screen Off */
#define NEXUS_MOD_OSD_VOL     (1u << 1)  /* 30-step Volume + OSD Pro */
#define NEXUS_MOD_HUD         (1u << 2)  /* In-Game HUD Overlay */
#define NEXUS_MOD_SCREENSHOT  (1u << 3)  /* Safe BMP Screenshot */
#define NEXUS_MOD_INPUT       (1u << 4)  /* Input Pro (Anti-Drift, Swap X/O, Swap D-Pad) */
#define NEXUS_MOD_FPS         (1u << 5)  /* FPS Unlock & FPS Cap */
#define NEXUS_MOD_GRAPHS      (1u << 6)  /* Analytics Graphs + Daily History */
#define NEXUS_MOD_HOLD_PLUS   (1u << 7)  /* Smart HOLD+ (Screen Off + ECO power on HOLD switch) */
#define NEXUS_MOD_PLAYTIME    (1u << 8)  /* Playtime Tracker (per-game hours, 5m autosave) */
#define NEXUS_MOD_COUNT       9
#define NEXUS_MOD_ALL_MASK    ((1u << NEXUS_MOD_COUNT) - 1u)
#define NEXUS_MOD_DEFAULT_MASK (NEXUS_MOD_BRIGHTNESS | NEXUS_MOD_OSD_VOL | NEXUS_MOD_HUD | NEXUS_MOD_SCREENSHOT | NEXUS_MOD_FPS | NEXUS_MOD_HOLD_PLUS | NEXUS_MOD_PLAYTIME | NEXUS_MOD_INPUT)

typedef struct {
    int power_mode;      /* NexusPowerMode */
    int hud_mode;        /* 0=OFF, 1=FPS ONLY, 2=MINI PILL, 3=PRO BAR, 4=GRAPH HUD */
    int hud_pos;         /* NexusHudPos (0..5) */
    int hud_opacity;     /* 0=30%, 1=50%, 2=70%, 3=85%, 4=100% */
    int osd_mode;        /* NexusOsdMode (0=SONY, 1=NEXUS BOTTOM, 2=NEXUS ISLAND) */
    int graphs_enabled;  /* Mirrors (enabled_modules & NEXUS_MOD_GRAPHS) */
    int ui_theme;        /* 0..7 (8 curated themes) */
    int thermal_guard;   /* 1=Active Battery/Temp Safety Guard */
    int volume_step;     /* 0..30 (30-step native PSP volume sync) */
    int brightness_step; /* 1..11 (11-step hardware brightness) */
    int shader_mode;     /* 0..7 GE Post-Process Shader (SHADER_COUNT) */
    int aa_mode;         /* 0..4 GE Anti-Aliasing / Smooth (AA_COUNT) */
    int fps_mode;        /* 0=OFF, 1=AUTO 60, 2=VBLANK 60, 3=VCOUNT, 4=LOCK 30 */
    int fps_cap;         /* NexusFpsCap (0=OFF, 20/30/40/45/50/60) */
    int fps_cap2;        /* NexusFpsCap2 / FpsCap2Mode v2 (0=OFF, 30/40/45/60) */
    int audio_preset;    /* 0=OFF, 1=Headphones, 2=Speakers, 3=Concert, 4=Night */
    int stick_mode;      /* 0=OFF, 1=DZ10, 2=DZ20, 3=DZ30, 4=WIDE */
    int swap_xo;         /* 0=OFF, 1=ON */
    int swap_dpad;       /* 0=OFF, 1=ON */
    int xmb_stick;       /* 0=OFF, 1=ON: analog stick -> D-Pad in VSH/XMB */
    int remap_preset;    /* 0=OFF, 1=SWAP L/R, 2=SEL->L/START->R, 3=SHOOTER, 4=L->R */
    int lang;            /* 0=EN, 1=RU, 2=JP */
    int pt_badge;        /* XMB playtime badge ON/OFF (bottom-right VSH pill) */
    int night_rider;     /* 0=OFF, 1=NIGHT RIDER (warm filter + dim + LEDs off) */
    int auto_backup;     /* Smart Save Manager: 0=OFF, 1=AUTO-BACKUP ON */
    uint32_t enabled_modules; /* Bitmask of NEXUS_MOD_* */
} NexusConfig;

void         nexus_config_init_defaults(NexusConfig *cfg);
int          nexus_config_load(NexusConfig *cfg);
int          nexus_config_save(const NexusConfig *cfg);
NexusConfig* nexus_config_get(void);
void         nexus_config_request_save(void);
int          nexus_config_flush(void);

int          nexus_module_enabled(uint32_t mod_bit);
void         nexus_module_set_enabled(uint32_t mod_bit, int on);
const char*  nexus_module_name(int idx, int lang);
const char*  nexus_module_desc(int idx, int lang);
int          nexus_module_needs_restart(int idx);

const char*  nexus_power_mode_name(int mode);
const char*  nexus_power_mode_desc(int mode);
const char*  nexus_power_mode_desc_ru(int mode);
const char*  nexus_fps_cap_name(int cap);
uint32_t     nexus_fps_cap_us(int cap);
const char*  nexus_hud_opacity_name(int op);
uint8_t      nexus_hud_opacity_alpha(int op);
const char*  nexus_osd_mode_name(int mode);
void         nexus_cal_load_passport(void);
int          nexus_cal_consume_autofinalized(void);
void         nexus_get_calibrated_max(int *out_cpu_mhz, int *out_bus_mhz, int *out_calibrated);
int          nexus_apply_power_mode(int mode);
int          nexus_apply_physical_power_mode(int mode);

void         nexus_request_power_mode(int mode);
int          nexus_consume_power_mode(int *out_mode);
void         nexus_request_hot_reload(int action);
int          nexus_consume_hot_reload(int *out_action);
void         nexus_request_save_all(void);
int          nexus_consume_save_all(void);

#endif
