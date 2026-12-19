#ifndef FPS_UNLOCK_H
#define FPS_UNLOCK_H

#include <stdint.h>

#define NEXUS_FPS_DB_PATH      "ms0:/seplugins/nexus_fps.db"
#define NEXUS_PROFILES_PATH    "ms0:/seplugins/nexus_profiles.cfg"

typedef enum {
    FPS_MODE_OFF    = 0, /* Disabled */
    FPS_MODE_AUTO   = 1, /* VBlank unlock only for explicit DELTA profiles */
    FPS_MODE_VBLANK = 2, /* Force VBlank 60Hz unlocker */
    FPS_MODE_VCOUNT = 3, /* Guarded VBlank / relative VCount x2 */
    FPS_MODE_LOCK30 = 4, /* Smooth 30 FPS cap */
    FPS_MODE_COUNT  = 5
} FpsUnlockMode;

/* Smart FPS Unlock v2 (VOL13): precise frame schedule, no busy-spin.
 * Cap modes never double-call real VBlank waits (old LOCK30 bug) and
 * sleep the remainder via sceKernelDelayThread(CB) - CPU 0%, audio intact. */
typedef enum {
    FPS_CAP2_OFF  = 0, /* No cap: game runs at native/uncapped rate */
    FPS_CAP2_30   = 1, /* Schedule: 33333 us per frame */
    FPS_CAP2_40   = 2, /* Schedule: 25000 us per frame */
    FPS_CAP2_45   = 3, /* Schedule: 22222 us per frame */
    FPS_CAP2_60   = 4, /* Schedule: 16667 us per frame (clean 59.94-60) */
    FPS_CAP2_COUNT = 5
} FpsCap2Mode;

/* Game timing profile from nexus_fps.db v2 (_M line).
 * FIXED/RHYTHM games must NEVER be uncapped: physics/music are frame-bound
 * (VOL13 sec.2.2-2.3), so AUTO/VBLANK/VCOUNT preserve native waits. */
typedef enum {
    FPS_PROFILE_DELTA  = 0, /* Delta-time game: uncap safe (default) */
    FPS_PROFILE_FIXED  = 1, /* Fixed-step physics: cap only */
    FPS_PROFILE_TIMER  = 2, /* Timer-paced loop: cap only */
    FPS_PROFILE_RHYTHM = 3  /* Rhythm/audio-bound: cap only */
} FpsGameProfile;

uint32_t fps_present_period(uint32_t fallback);
int           fps_unlock_init(int is_game);
void          fps_unlock_shutdown(void);
void          fps_unlock_tick(void);
void          fps_unlock_flush_hooks(void);
int           fps_unlock_set_mode(FpsUnlockMode mode);
FpsUnlockMode fps_unlock_get_mode(void);
const char   *fps_unlock_mode_name(FpsUnlockMode mode);
const char   *fps_unlock_get_game_id(void);
int           fps_unlock_guarded(void);
void          fps_unlock_note_render_thread(int thid);
void          fps_unlock_present(uint32_t now);
int           fps_unlock_load_game_profile(void);
int           fps_unlock_save_game_profile(FpsUnlockMode mode);

/* Smart FPS Unlock v2 API */
int           fps_unlock_set_cap2(FpsCap2Mode cap);
FpsCap2Mode   fps_unlock_get_cap2(void);
const char   *fps_unlock_cap2_name(FpsCap2Mode cap);
FpsGameProfile fps_unlock_get_profile(void);
const char   *fps_unlock_profile_name(FpsGameProfile p);

#endif
