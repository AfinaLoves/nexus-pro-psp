#include "osd_pro.h"
#include "../../core/config.h"
#include "../../ui/hud.h"
#include "../../ui/renderer.h"
#include "../brightness/brightness.h"
#include <pspkernel.h>
#include <pspctrl.h>
#include <pspiofilemgr.h>
#include <pspinit.h>
#include <pspsdk.h>
#include <systemctrl.h>
#include <stdio.h>
#include <string.h>

/* ============================================================================
 * Project Nexus Pro v3.5 - Clean Audio Volume & Sony OSD Replacement Engine
 *
 * Verified 6.60 PRO-C NIDs (from ARK-5 nid_660_data.c & uOFW exports.exp):
 *   sceImpose_Driver / sceImpose_driver:
 *     sceImposeGetParam       = 0xDC3BECFF (1.50: 0x531C9778)
 *     sceImposeSetParam       = 0x3C318569 (1.50: 0x810FB7FB)
 *   sceAudio_Driver / sceAudio_driver:
 *     sceAudioSetVolumeOffset = 0xF86DFDD6 (1.50: 0x927AC32B)
 *
 * Impose Parameter IDs (PSPSDK pspimpose_driver.h + ARK-5 controller.c):
 *   0x001 = PSP_IMPOSE_MAIN_VOLUME          (0..30, 0=mute..30=max)
 *   0x002 = PSP_IMPOSE_BACKLIGHT_BRIGHTNESS
 *   0x004 = PSP_IMPOSE_EQUALIZER_MODE       (0=OFF, 1..4=EQ presets)
 *   0x008 = PSP_IMPOSE_MUTE                 (0=unmuted, 1=muted)
 *   0x010 = PSP_IMPOSE_AVLS
 *   0x400 = PSP_IMPOSE_SOUND_REDUCTION
 * ============================================================================ */

#define PSP_IMPOSE_MAIN_VOLUME      0x1
#define PSP_IMPOSE_BACKLIGHT        0x2
#define PSP_IMPOSE_EQUALIZER_MODE   0x4
#define PSP_IMPOSE_MUTE             0x8
#define PSP_IMPOSE_AVLS             0x10
#define PSP_IMPOSE_SOUND_REDUCTION  0x400


typedef int (*FnImposeGetParam)(int param);
typedef int (*FnImposeSetParam)(int param, int value);

static FnImposeGetParam    s_fn_imp_get      = NULL;
static FnImposeSetParam    s_fn_imp_set      = NULL;

static int s_osd_mode     = OSD_MODE_SONY;
static int s_vol30        = 15;
static int s_last_hw_vol  = -1; /* Deduplication guard: never spam impose/codec */
static int s_muted        = 0;
static int s_mask_stick   = 0;
static int s_imp_inited   = 0;
static int s_brt_reassert = 0;

/* ============================================================================
 * Clean Impose NID resolution only.
 * Never scan or patch sceController_Service .data/.bss callback tables.
 * ============================================================================ */

static void resolve_impose_funcs(void) {
    if (s_imp_inited) return;
    u32 k1 = pspSdkSetK1(0);

    /* Resolve official 6.60 kernel impose functions */
    s_fn_imp_get = (FnImposeGetParam)sctrlHENFindFunction("sceImpose_Driver", "sceImpose_driver", 0xDC3BECFF);
    if (!s_fn_imp_get) s_fn_imp_get = (FnImposeGetParam)sctrlHENFindFunction("sceImpose_Driver", "sceImpose_driver", 0x531C9778);
    s_fn_imp_set = (FnImposeSetParam)sctrlHENFindFunction("sceImpose_Driver", "sceImpose_driver", 0x3C318569);
    if (!s_fn_imp_set) s_fn_imp_set = (FnImposeSetParam)sctrlHENFindFunction("sceImpose_Driver", "sceImpose_driver", 0x810FB7FB);

    s_imp_inited = 1;
    pspSdkSetK1(k1);
}

static void sync_hw_volume_read(void) {
    if (!s_fn_imp_get) return;
    u32 k1 = pspSdkSetK1(0);
    int v = s_fn_imp_get(PSP_IMPOSE_MAIN_VOLUME);
    int m = s_fn_imp_get(PSP_IMPOSE_MUTE);
    pspSdkSetK1(k1);
    if (v >= 0 && v <= OSD_VOL_MAX) {
        s_vol30 = v;
        s_last_hw_vol = v;
        nexus_config_get()->volume_step = s_vol30;
    }
    if (m == 0 || m == 1) {
        s_muted = m;
    }
}

static int sync_hw_volume_write(int vol, int force) {
    if (vol < 0) vol = 0;
    if (vol > OSD_VOL_MAX) vol = OSD_VOL_MAX;
    if (!s_fn_imp_set) return -1;
    if (!force && vol == s_last_hw_vol && !s_muted) return 0;

    u32 k1 = pspSdkSetK1(0);
    if (s_muted && vol > 0) {
        s_fn_imp_set(PSP_IMPOSE_MUTE, 0);
        s_muted = 0;
    }
    int rc = s_fn_imp_set(PSP_IMPOSE_MAIN_VOLUME, vol);
    pspSdkSetK1(k1);

    s_last_hw_vol = vol;
    return rc;
}

void osd_pro_init(void) {
    s_osd_mode = nexus_config_get()->osd_mode;
    if (s_osd_mode < 0 || s_osd_mode >= OSD_MODE_COUNT) s_osd_mode = OSD_MODE_SONY;
    s_last_hw_vol = -1;
    s_muted = 0;

    resolve_impose_funcs();
    sync_hw_volume_read();
    hud_set_volume(s_vol30);
    s_mask_stick = 0;
}

void osd_pro_shutdown(void) {
    s_imp_inited = 0;
    s_mask_stick = 0;
    s_last_hw_vol = -1;
    s_brt_reassert = 0;
}

void osd_pro_set_mode(int osd_mode) {
    if (osd_mode < 0 || osd_mode >= OSD_MODE_COUNT) osd_mode = OSD_MODE_SONY;
    s_osd_mode = osd_mode;
    nexus_config_get()->osd_mode = osd_mode;
    s_last_hw_vol = -1;
    sync_hw_volume_read();
    hud_set_volume(s_vol30);
}

int osd_pro_get_mode(void) {
    return s_osd_mode;
}

int osd_pro_is_suppressing_sony(void) {
    return 0;
}

int osd_pro_get_volume30(void) { return s_vol30; }

void osd_pro_set_volume30(int step30, int show_osd) {
    if (step30 < 0) step30 = 0;
    if (step30 > OSD_VOL_MAX) step30 = OSD_VOL_MAX;
    s_vol30 = step30;
    nexus_config_get()->volume_step = s_vol30;
    sync_hw_volume_write(s_vol30, 0);
    hud_set_volume(s_vol30);
    hud_notify_vol_activity();
    if (show_osd && s_osd_mode != OSD_MODE_SONY) {
        hud_trigger_toast(HUD_TOAST_VOLUME, s_vol30, OSD_VOL_MAX);
    }
}

void osd_pro_step_volume30(int delta) {
    osd_pro_set_volume30(s_vol30 + delta, 1);
}

int  osd_pro_get_volume20(void) { return osd_pro_get_volume30(); }
void osd_pro_set_volume20(int step, int show_osd) { osd_pro_set_volume30(step, show_osd); }
void osd_pro_step_volume20(int delta) { osd_pro_step_volume30(delta); }

int osd_pro_should_mask_stick(void) {
    return s_mask_stick;
}

int osd_pro_poll_input(uint32_t cur, uint32_t pressed, uint32_t released, uint8_t lx, uint8_t ly) {
    (void)released; (void)lx; (void)ly;
    s_mask_stick = 0;

    /* Cleanly re-assert our 11-step hardware brightness every frame while Sony
     * impose.prx processes the physical SCREEN button, preventing a 100% flash. */
    if (s_brt_reassert > 0) {
        s_brt_reassert--;
        if (!brightness_is_screen_off() &&
            nexus_module_enabled(NEXUS_MOD_BRIGHTNESS) &&
            s_osd_mode != OSD_MODE_SONY) {
            brightness_set_step11(brightness_get_step11());
        }
    }

    /* Physical SCREEN button: 11-step hardware brightness + Nexus Island toast */
    if ((pressed & PSP_CTRL_SCREEN) &&
        !(cur & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) &&
        !brightness_is_screen_off() &&
        nexus_module_enabled(NEXUS_MOD_BRIGHTNESS) &&
        s_osd_mode != OSD_MODE_SONY) {
        brightness_step_cycle();
        s_brt_reassert = 16;
        hud_trigger_toast(HUD_TOAST_BRIGHTNESS, brightness_get_step11(), BRIGHTNESS_STEP_MAX);
        nexus_config_request_save();
    }

    /* Sony sceImpose handles physical VOL+/- and NOTE natively.
     * Mirror hardware volume into HUD state without kernel memory patching. */
    if (pressed & (PSP_CTRL_VOLUP | PSP_CTRL_VOLDOWN | PSP_CTRL_NOTE)) {
        sync_hw_volume_read();
        hud_set_volume(s_vol30);
        hud_notify_vol_activity();
        if (s_osd_mode != OSD_MODE_SONY && (pressed & (PSP_CTRL_VOLUP | PSP_CTRL_VOLDOWN))) {
            hud_trigger_toast(HUD_TOAST_VOLUME, s_vol30, OSD_VOL_MAX);
        }
    }
    return 0;
}
