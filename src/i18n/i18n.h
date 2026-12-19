/**
 * ============================================================================
 * Project Nexus: PSP-3000 Custom Kernel Overlay PRX
 * Module: Internationalization & Localization Subsystem (i18n)
 * File:   src/i18n/i18n.h
 * ============================================================================
 * Description:
 *   English, Russian and Japanese localization.
 *   Supports auto-detection of PSP system language via sceUtilityGetSystemParamInt,
 *   runtime language switching, and constant-time string lookup macros.
 * ============================================================================
 */

#ifndef NEXUS_I18N_H
#define NEXUS_I18N_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ----------------------------------------------------------------------------
 * Supported Languages
 * ------------------------------------------------------------------------- */
typedef enum {
    NEXUS_LANG_EN = 0,      /* English (Default / Fallback) */
    NEXUS_LANG_RU = 1,      /* Russian (Auto-detected if system lang == 8) */
    NEXUS_LANG_JP = 2,
    NEXUS_LANG_COUNT
} NexusLanguage;

/* A menu snapshot can outlive a language change. Use its language for the
 * entire frame and evaluate the selector only once. */
static inline const char *i18n_text(int lang, const char *en, const char *ru, const char *jp) {
    return lang == NEXUS_LANG_JP ? jp : lang == NEXUS_LANG_RU ? ru : en;
}
#define NX_TEXT(lang, en, ru, jp) i18n_text((lang), (en), (ru), (jp))

/* ----------------------------------------------------------------------------
 * Comprehensive String IDs for all Nexus Modules & Hall Dashboard
 * ------------------------------------------------------------------------- */
typedef enum {
    /* --- General System & Navigation --- */
    STR_NEXUS_TITLE = 0,
    STR_NEXUS_VERSION,
    STR_NEXUS_SUBTITLE,
    STR_ENABLED,
    STR_DISABLED,
    STR_ON,
    STR_OFF,
    STR_YES,
    STR_NO,
    STR_OK,
    STR_CANCEL,
    STR_BACK,
    STR_SELECT,
    STR_APPLY,
    STR_SAVE,
    STR_RESET,
    STR_CLOSE,
    STR_STATUS,
    STR_UNKNOWN,
    STR_WARNING,
    STR_ERROR,
    STR_SUCCESS,
    STR_LOCKED,
    STR_UNLOCKED,
    STR_HOLD_START,
    STR_PRESS_CROSS,
    STR_PRESS_CIRCLE,
    STR_HINT_NAV,

    /* --- Tabs / Module Identifiers --- */
    STR_TAB_HALL,
    STR_TAB_OVERCLOCK,
    STR_TAB_DISPLAY,
    STR_TAB_AUDIO,
    STR_TAB_BATTERY,
    STR_TAB_FILEMGR,
    STR_TAB_MEDIA,
    STR_TAB_TOOLS,
    STR_TAB_HUD,
    STR_TAB_SYSTEM,

    /* --- Tab Subtitles & Descriptions --- */
    STR_DESC_HALL,
    STR_DESC_OVERCLOCK,
    STR_DESC_DISPLAY,
    STR_DESC_AUDIO,
    STR_DESC_BATTERY,
    STR_DESC_FILEMGR,
    STR_DESC_MEDIA,
    STR_DESC_TOOLS,
    STR_DESC_HUD,
    STR_DESC_SYSTEM,

    /* --- Hall Dashboard Overview Cards & Vital Telemetry --- */
    STR_HALL_VITAL_STATS,
    STR_HALL_QUICK_ACTIONS,
    STR_HALL_CPU_CLOCK,
    STR_HALL_BUS_CLOCK,
    STR_HALL_FPS_COUNTER,
    STR_HALL_CPU_LOAD,
    STR_HALL_BATTERY_LEVEL,
    STR_HALL_BATTERY_REMAIN,
    STR_HALL_BATTERY_TEMP,
    STR_HALL_BATTERY_VOLT,
    STR_HALL_BRIGHTNESS,
    STR_HALL_VOLUME,
    STR_HALL_COLOR_PROFILE,
    STR_HALL_LIMITER_STATUS,
    STR_HALL_SPATIAL_STATUS,
    STR_HALL_STEALTH_STATUS,
    STR_HALL_USB_STATUS,
    STR_HALL_DEV_STATUS,
    STR_HALL_ACTION_SCREENSHOT,
    STR_HALL_ACTION_CALCULATOR,
    STR_HALL_ACTION_TIMER,
    STR_HALL_ACTION_USB_TOGGLE,
    STR_HALL_ACTION_SLEEP,
    STR_HALL_ACTION_REBOOT,

    /* --- Overclocking & Frequency Management --- */
    STR_OC_PROFILE,
    STR_OC_PROF_POWERSAVE,
    STR_OC_PROF_DEFAULT,
    STR_OC_PROF_GAME,
    STR_OC_PROF_TURBO,
    STR_OC_PROF_EXTREME,
    STR_OC_PROF_BEAST,
    STR_OC_PROF_DAILY,
    STR_OC_CUSTOM_FREQ,
    STR_OC_BUS_FREQ,
    STR_OC_STRESS_TEST,
    STR_OC_STRESS_RUNNING,
    STR_OC_STRESS_PASS,
    STR_OC_STRESS_FAIL,
    STR_OC_UNCAP_FPS,
    STR_OC_SAFE_FALLBACK,

    /* --- Display & Visual Enhancement --- */
    STR_DISP_BRT_SLIDER,
    STR_DISP_COLOR_PRESET,
    STR_DISP_PRESET_NATIVE,
    STR_DISP_PRESET_OLED,
    STR_DISP_PRESET_NIGHT,
    STR_DISP_PRESET_RETRO,
    STR_DISP_CONTRAST,
    STR_DISP_SATURATION,
    STR_DISP_GAMMA,

    /* --- Audio & DSP Subsystem --- */
    STR_AUDIO_LIMITER_TITLE,
    STR_AUDIO_LIMITER_BOOST,
    STR_AUDIO_SPATIAL_TITLE,
    STR_AUDIO_SPATIAL_WIDTH,
    STR_AUDIO_MP3_PLAYER,
    STR_AUDIO_MP3_TRACK,
    STR_AUDIO_MP3_PLAYING,
    STR_AUDIO_MP3_PAUSED,
    STR_AUDIO_MP3_STOPPED,
    STR_AUDIO_MP3_NEXT,
    STR_AUDIO_MP3_PREV,

    /* --- Battery Analytics & Power Management --- */
    STR_BATT_INFO_TITLE,
    STR_BATT_HEALTH_TITLE,
    STR_BATT_HEALTH_EXCELLENT,
    STR_BATT_HEALTH_GOOD,
    STR_BATT_HEALTH_FAIR,
    STR_BATT_HEALTH_DEGRADED,
    STR_BATT_CHARGING,
    STR_BATT_DISCHARGING,
    STR_BATT_TIME_TO_FULL,
    STR_BATT_TIME_TO_EMPTY,
    STR_BATT_ALERT_50,
    STR_BATT_ALERT_30,
    STR_BATT_ALERT_10,
    STR_BATT_TELEMETRY_GRAPH,

    /* --- File Manager, Safe USB & Dev Mode --- */
    STR_FM_TITLE,
    STR_FM_PANE_LEFT,
    STR_FM_PANE_RIGHT,
    STR_FM_COPY,
    STR_FM_DELETE,
    STR_FM_RENAME,
    STR_FM_FILE_INFO,
    STR_FM_USB_STORAGE,
    STR_FM_DEV_LOCKOUT_TITLE,
    STR_FM_DEV_LOCKOUT_WARN,
    STR_FM_DEV_HOLD_START,
    STR_FM_DEV_UNLOCKED_MSG,

    /* --- Media & Screenshot Capture --- */
    STR_MEDIA_TITLE,
    STR_MEDIA_TAKE_SHOT,
    STR_MEDIA_SHOT_SAVED,
    STR_MEDIA_GALLERY_TITLE,
    STR_MEDIA_NO_FILES,
    STR_MEDIA_VIEW_FULL,
    STR_MEDIA_DELETE_CONFIRM,

    /* --- Stealth HUD & OSD Subsystem --- */
    STR_HUD_TITLE,
    STR_HUD_STEALTH_MODE,
    STR_HUD_ALWAYS_ON,
    STR_HUD_TOAST_TIME,
    STR_HUD_SHOW_FPS,
    STR_HUD_SHOW_CPU,
    STR_HUD_SHOW_BATTERY,
    STR_HUD_SHOW_CLOCK,

    /* --- Tools: In-Game Calculator --- */
    STR_TOOLS_TITLE,
    STR_CALC_TITLE,
    STR_CALC_EXPR,
    STR_CALC_RESULT,
    STR_CALC_MEMORY,
    STR_CALC_ERR_DIV0,
    STR_CALC_ERR_OVERFLOW,
    STR_CALC_ERR_SYNTAX,
    STR_CALC_HELP_BAR,
    STR_CALC_BTN_CLEAR,
    STR_CALC_BTN_ALL_CLEAR,
    STR_CALC_BTN_DEL,
    STR_CALC_BTN_EVAL,

    /* --- Tools: Gaming Timer & Alarm --- */
    STR_TIMER_TITLE,
    STR_TIMER_MODE_COUNTDOWN,
    STR_TIMER_MODE_STOPWATCH,
    STR_TIMER_TARGET,
    STR_TIMER_REMAINING,
    STR_TIMER_STATE_STOPPED,
    STR_TIMER_STATE_RUNNING,
    STR_TIMER_STATE_PAUSED,
    STR_TIMER_STATE_ALARM,
    STR_TIMER_SOUND_ALERT,
    STR_TIMER_VISUAL_ALERT,
    STR_TIMER_ALARM_MSG,
    STR_TIMER_DISMISS_HINT,
    STR_TIMER_PRESET_1M,
    STR_TIMER_PRESET_5M,
    STR_TIMER_PRESET_10M,
    STR_TIMER_PRESET_15M,
    STR_TIMER_PRESET_25M,
    STR_TIMER_PRESET_30M,
    STR_TIMER_PRESET_45M,
    STR_TIMER_PRESET_60M,
    STR_TIMER_CUSTOM,
    STR_TIMER_BTN_START,
    STR_TIMER_BTN_PAUSE,
    STR_TIMER_BTN_RESUME,
    STR_TIMER_BTN_RESET,
    STR_TIMER_LAP,
    STR_TIMER_SPLIT,

    /* --- System Information & Settings --- */
    STR_SYS_INFO_TITLE,
    STR_SYS_MODEL,
    STR_SYS_MODEL_VAL,
    STR_SYS_FW_VER,
    STR_SYS_MAC_ADDR,
    STR_SYS_NICKNAME,
    STR_SYS_LANGUAGE,
    STR_SYS_LANG_NAME,
    STR_SYS_CREDITS_TITLE,
    STR_SYS_CREDITS_TEXT,

    STR_I18N_COUNT
} NexusStringId;

/* ----------------------------------------------------------------------------
 * Public API Functions
 * ------------------------------------------------------------------------- */

/**
 * Initialize localization subsystem.
 * Queries PSP hardware/system parameters via sceUtilityGetSystemParamInt.
 * Maps Japanese and Russian, with English as fallback.
 */
void i18n_init(void);

/**
 * Manually set the active interface language.
 */
void i18n_set_language(NexusLanguage lang);

/**
 * Get current active language.
 */
NexusLanguage i18n_get_language(void);

/**
 * Cycle EN -> RU -> JP -> EN.
 */
void i18n_toggle_language(void);

/**
 * Get localized name of specified language (e.g. "English" or "Русский").
 */
const char* i18n_get_language_name(NexusLanguage lang);

/**
 * Lookup localized string by ID for the current active language.
 */
const char* i18n_get(NexusStringId id);
const char* i18n_get_string(NexusStringId id);

/**
 * Ergonomic shorthand macro for string translation.
 */
#define TR(id) i18n_get(id)

#ifdef __cplusplus
}
#endif

#endif /* NEXUS_I18N_H */
