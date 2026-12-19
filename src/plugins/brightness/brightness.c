#include "brightness.h"
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspdisplay.h>
#include <pspdisplay_kernel.h>
#include <systemctrl.h>
#include "core/config.h"
#include "ui/hud.h"
#include "ui/renderer.h"

/* 11 hardware brightness levels on PSP-3000: ultra-dim night (8) -> full max (100) */
static const int s_brt_table[BRIGHTNESS_STEP_MAX] = {
    8, 16, 25, 34, 44, 54, 64, 74, 84, 92, 100
};

typedef int (*FnGetBrt)(int *level, int unk);
static FnGetBrt s_fn_get_brt = NULL;
static int s_brt_tried       = 0;
static int s_cur_step    = 7;   /* 1..11 */
static int current_level = 64;  /* 8..100 */
static int s_screen_off  = 0;
static int s_saved_level = 64;

static int level_to_step11(int lv) {
    int best = 1;
    int best_diff = 1000;
    for (int i = 0; i < BRIGHTNESS_STEP_MAX; i++) {
        int d = lv - s_brt_table[i];
        if (d < 0) d = -d;
        if (d < best_diff) {
            best_diff = d;
            best = i + 1;
        }
    }
    return best;
}

static int poll_hw_brightness(void) {
    if (s_screen_off) return s_saved_level;
    u32 k1 = pspSdkSetK1(0);
    if (!s_brt_tried) {
        s_fn_get_brt = (FnGetBrt)sctrlHENFindFunction("sceDisplay_Service", "sceDisplay", 0x31C4BAA8);
        s_brt_tried = 1;
    }
    if (s_fn_get_brt) {
        int lv = 0;
        if (s_fn_get_brt(&lv, 0) >= 0 && lv >= 1 && lv <= 100) {
            current_level = lv;
            s_cur_step = level_to_step11(lv);
        }
    }
    pspSdkSetK1(k1);
    return current_level;
}

int brightness_init(void) {
    NexusConfig *cfg = nexus_config_get();
    if (nexus_module_enabled(NEXUS_MOD_BRIGHTNESS) &&
        cfg->osd_mode != OSD_MODE_SONY &&
        cfg->brightness_step >= BRIGHTNESS_STEP_MIN &&
        cfg->brightness_step <= BRIGHTNESS_STEP_MAX) {
        /* Re-apply saved 11-step brightness so XMB <-> Game never resets to Sony's 4 dim levels */
        brightness_set_step11(cfg->brightness_step);
    } else {
        poll_hw_brightness();
        hud_set_brightness(s_cur_step);
    }
    return 0;
}

int brightness_set_level(int level) {
    if (level < BRIGHTNESS_MIN) level = BRIGHTNESS_MIN;
    if (level > BRIGHTNESS_MAX) level = BRIGHTNESS_MAX;
    current_level = level;
    s_cur_step = level_to_step11(level);
    u32 k1 = pspSdkSetK1(0);
    sceDisplaySetBrightness(level, 0);
    pspSdkSetK1(k1);
    nexus_config_get()->brightness_step = s_cur_step;
    hud_set_brightness(s_cur_step);
    return 0;
}

int brightness_set_step11(int step11) {
    if (step11 < BRIGHTNESS_STEP_MIN) step11 = BRIGHTNESS_STEP_MIN;
    if (step11 > BRIGHTNESS_STEP_MAX) step11 = BRIGHTNESS_STEP_MAX;
    s_cur_step = step11;
    int lv = s_brt_table[step11 - 1];
    current_level = lv;
    u32 k1 = pspSdkSetK1(0);
    sceDisplaySetBrightness(lv, 0);
    pspSdkSetK1(k1);
    nexus_config_get()->brightness_step = s_cur_step;
    hud_set_brightness(s_cur_step);
    return 0;
}

int brightness_get_level(void) {
    if (nexus_module_enabled(NEXUS_MOD_BRIGHTNESS) && nexus_config_get()->osd_mode != OSD_MODE_SONY) {
        return s_screen_off ? s_saved_level : current_level;
    }
    return poll_hw_brightness();
}

int brightness_get_step11(void) {
    if (nexus_module_enabled(NEXUS_MOD_BRIGHTNESS) && nexus_config_get()->osd_mode != OSD_MODE_SONY) {
        return s_cur_step;
    }
    poll_hw_brightness();
    return s_cur_step;
}

int brightness_get_step10(void) {
    return brightness_get_step11();
}

int brightness_step_up(void) {
    int step = brightness_get_step11();
    if (step < BRIGHTNESS_STEP_MAX) step++;
    return brightness_set_step11(step);
}

int brightness_step_down(void) {
    int step = brightness_get_step11();
    if (step > BRIGHTNESS_STEP_MIN) step--;
    return brightness_set_step11(step);
}

int brightness_step_cycle(void) {
    int step = brightness_get_step11() + 1;
    if (step > BRIGHTNESS_STEP_MAX) step = BRIGHTNESS_STEP_MIN;
    return brightness_set_step11(step);
}

void brightness_set_screen_off(int off) {
    int show_on_toast = 0;
    u32 k1 = pspSdkSetK1(0);
    if (off && !s_screen_off) {
        int lv = brightness_get_level();
        s_saved_level = (lv >= BRIGHTNESS_MIN && lv <= BRIGHTNESS_MAX) ? lv : 64;
        s_screen_off = 1;
        sceDisplaySetBrightness(0, 0);
    } else if (!off && s_screen_off) {
        s_screen_off = 0;
        int lv = (s_saved_level >= BRIGHTNESS_MIN && s_saved_level <= BRIGHTNESS_MAX) ? s_saved_level : 64;
        current_level = lv;
        s_cur_step = level_to_step11(lv);
        sceDisplaySetBrightness(lv, 0);
        show_on_toast = 1;
    }
    pspSdkSetK1(k1);
    if (show_on_toast) {
        hud_trigger_custom_toast("SCREEN ON", "Backlight restored", 1400, COLOR_GREEN);
    }
}

void brightness_toggle_screen_off(void) {
    brightness_set_screen_off(!s_screen_off);
}

int brightness_is_screen_off(void) {
    return s_screen_off;
}
