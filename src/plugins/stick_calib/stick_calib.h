#ifndef STICK_CALIB_H
#define STICK_CALIB_H
#include <pspctrl.h>

typedef enum {
    STICK_MODE_OFF = 0,
    STICK_MODE_DEADZONE_10,
    STICK_MODE_DEADZONE_20,
    STICK_MODE_DEADZONE_30,
    STICK_MODE_WIDE_REACH,
    STICK_MODE_COUNT
} StickCalibMode;

int  stick_calib_init(void);
void stick_calib_set_mode(StickCalibMode mode);
StickCalibMode stick_calib_get_mode(void);
const char*    stick_calib_get_name(StickCalibMode mode);
void stick_calib_process(SceCtrlData *pad_data);
#endif