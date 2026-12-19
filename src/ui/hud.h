#ifndef NEXUS_HUD_H
#define NEXUS_HUD_H

#ifdef NEXUS_HOST_SIM
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#else
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspdisplay.h>
#include <psptypes.h>
#include <stdint.h>
#include <stdbool.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define HUD_SCREEN_WIDTH    480
#define HUD_SCREEN_HEIGHT   272
#define HUD_FT_HIST_LEN     64

typedef enum {
    HUD_MODE_OFF      = 0,  /* Hidden (toasts still show) */
    HUD_MODE_FPS_ONLY = 1,  /* Ultra-minimal translucent FPS-only pill (great for top/bot center) */
    HUD_MODE_MINI     = 2,  /* Compact single-line pill */
    HUD_MODE_PRO      = 3,  /* Commercial 2-line telemetry bar */
    HUD_MODE_GRAPH    = 4,  /* Pro bar + Live Frametime Sparkline */
    HUD_MODE_COUNT    = 5,
    /* Legacy aliases */
    HUD_MODE_AUTO      = 2,
    HUD_MODE_STEALTH   = 0,
    HUD_MODE_ALWAYS_ON = 3,
    HUD_MODE_DISABLED  = 0
} HudMode;

typedef enum {
    HUD_TOAST_NONE = 0,
    HUD_TOAST_VOLUME,
    HUD_TOAST_BRIGHTNESS,
    HUD_TOAST_BATTERY,
    HUD_TOAST_GENERIC,
    HUD_TOAST_PANIC
} HudToastType;

typedef struct {
    int   volume;
    int   brightness;
    int   cpu_mhz;
    int   bus_mhz;
    int   fps_x10;          /* Integer FPS * 10 (e.g. 599 = 59.9 FPS) */
    int   fps_low_int;      /* 1% Low / Worst-window FPS */
    int   frametime_ms10;   /* Integer frametime ms * 10 (e.g. 166 = 16.6 ms) */
    int   batt_pct;
    int   batt_mv;
    int   batt_temp;
    int   batt_ma;          /* Instantaneous current in mA (negative = drain, positive = charge) */
    int   batt_mw;          /* Power draw in mW (e.g. 1620 = 1.62 W) */
    int   batt_rem_mah;     /* Remaining capacity mAh */
    int   batt_full_mah;    /* Full charge capacity mAh */
    int   batt_health_pct;  /* Health % vs 1200 mAh nominal */
    int   batt_charging;    /* 1 if charging */
    int   batt_life_min;    /* Remaining battery minutes */
    u32   session_sec;
    int   is_vsh;
    int   is_overlay_open;
} HudStats;

typedef struct {
    int          active;
    HudToastType type;
    char         title[32];
    char         subtitle[48];
    int          current_val;
    int          max_val;
    u64          start_time_us;
    u32          duration_ms;
    uint8_t      alpha;
    uint32_t     accent_color;
} HudToast;

int  hud_init(void);
void hud_shutdown(void);
int  hud_release_ge(void); /* called under the display semaphore */
void hud_cleanup(void);
int  hud_is_active(void);

void hud_prepare_frame(int slot);
void hud_render_frame(int slot);
void hud_render_toast(int slot, int overlay_open);
void hud_update(void);
void hud_sample_clocks(void);
void hud_force_clocks(int cpu_mhz, int bus_mhz);
void hud_notify_vblank(void);

void    hud_set_mode(HudMode mode);
HudMode hud_get_mode(void);
const char* hud_mode_name(int mode);
const char* hud_pos_name(int pos);

void hud_set_visible(int visible);
int  hud_is_visible(void);


void hud_trigger_toast(HudToastType type, int current_val, int max_val);
void hud_trigger_custom_toast(const char *title, const char *text, u32 duration_ms, uint32_t accent_color);
void hud_trigger_panic(const char *title, const char *sub);
void hud_notify_vol_activity(void);
void hud_notify_brt_activity(void);
void hud_dismiss_toast(void);
int  hud_is_toast_active(void);

void  hud_get_stats(HudStats *out_stats);
void  hud_get_frametime_hist(u16 *out_hist, int *out_head);
void  hud_set_volume(int vol);
int   hud_get_volume(void);
void  hud_set_brightness(int brt);
int   hud_get_brightness(void);
int   hud_get_fps(void);

#ifdef __cplusplus
}
#endif

#endif /* NEXUS_HUD_H */
