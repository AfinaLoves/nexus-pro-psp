#include "stick_calib.h"
#include <pspkernel.h>
#include <string.h>

static StickCalibMode s_mode = STICK_MODE_OFF;

int stick_calib_init(void) {
    s_mode = STICK_MODE_OFF;
    return 0;
}

void stick_calib_set_mode(StickCalibMode mode) {
    if (mode >= 0 && mode < STICK_MODE_COUNT) s_mode = mode;
}

StickCalibMode stick_calib_get_mode(void) {
    return s_mode;
}

const char* stick_calib_get_name(StickCalibMode mode) {
    switch (mode) {
        case STICK_MODE_OFF: return "OFF (Raw)";
        case STICK_MODE_DEADZONE_10: return "Deadzone 10%";
        case STICK_MODE_DEADZONE_20: return "Deadzone 20%";
        case STICK_MODE_DEADZONE_30: return "Deadzone 30%";
        case STICK_MODE_WIDE_REACH:  return "Wide Reach";
        default: return "OFF";
    }
}

void stick_calib_process(SceCtrlData *pad_data) {
    if (!pad_data || s_mode == STICK_MODE_OFF) return;

    int dx = (int)pad_data->Lx - 128;
    int dy = (int)pad_data->Ly - 128;
    int deadzone = 0;
    int scale = 100;

    if (s_mode == STICK_MODE_DEADZONE_10)      { deadzone = 13; scale = 112; }
    else if (s_mode == STICK_MODE_DEADZONE_20) { deadzone = 26; scale = 125; }
    else if (s_mode == STICK_MODE_DEADZONE_30) { deadzone = 38; scale = 142; }
    else if (s_mode == STICK_MODE_WIDE_REACH)  { deadzone = 12; scale = 135; }

    if (dx > -deadzone && dx < deadzone) dx = 0;
    else if (dx > 0) dx = (int)((dx - deadzone) * scale / 100);
    else dx = (int)((dx + deadzone) * scale / 100);

    if (dy > -deadzone && dy < deadzone) dy = 0;
    else if (dy > 0) dy = (int)((dy - deadzone) * scale / 100);
    else dy = (int)((dy + deadzone) * scale / 100);

    int nx = 128 + dx;
    int ny = 128 + dy;
    if (nx < 0) nx = 0;
    if (nx > 255) nx = 255;
    if (ny < 0) ny = 0;
    if (ny > 255) ny = 255;

    pad_data->Lx = (unsigned char)nx;
    pad_data->Ly = (unsigned char)ny;
}