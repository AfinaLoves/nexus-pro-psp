#include <pspkernel.h>
#include <pspctrl.h>
#include <pspmoduleinfo.h>
#include <pspdisplay.h>

#include "audio_dsp.h"
#include "audio_boost.h"
#include "ui/hud.h"

static AudioDspParams g_audio_params = {
    .preset = 0,
    .gain = 100,
    .depth = 50,
    .bass = 0,
    .drc = 0
};

void audio_boost(SceCtrlData* ctrl) {
    if (ctrl->Buttons & PSP_CTRL_NOTE) {
        if (ctrl->Buttons & PSP_CTRL_UP) {
            g_audio_params.gain = 200;
            g_audio_params.drc = 1;
            audio_dsp_sanitize(&g_audio_params);
            hud_trigger_custom_toast("AUDIO BOOST", "GAIN: 200% (DRC ON)", 2000, 0x00FF00FF);
        } else if (ctrl->Buttons & PSP_CTRL_DOWN) {
            g_audio_params.gain = 100;
            g_audio_params.drc = 0;
            audio_dsp_sanitize(&g_audio_params);
            hud_trigger_custom_toast("AUDIO BOOST", "GAIN: 100% (BYPASS)", 2000, 0x00FFFFFF);
        }
    }
}
