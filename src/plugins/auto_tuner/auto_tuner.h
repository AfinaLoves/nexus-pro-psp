#ifndef NEXUS_AUTO_TUNER_H
#define NEXUS_AUTO_TUNER_H

#include "../fps_unlock/fps_unlock.h"

#define NEXUS_GAME_PROFILES_PATH "ms0:/seplugins/nexus_profiles.cfg"

#define AT_FLAG_LOCKED      0x01
#define AT_FLAG_TESTING_552 0x02
#define AT_FLAG_BAN_552     0x04

void auto_tuner_init(int is_game);
void auto_tuner_tick(int overlay_open, int user_active);
void auto_tuner_save_manual(int power_mode, FpsUnlockMode fps_mode);
void auto_tuner_flush_safe(void);
void auto_tuner_retune(void);
int  auto_tuner_is_active(void);
int  auto_tuner_get_guard_state(void); /* 0=OK, 1=BATT_LOW, 2=THERMAL_HIGH */
const char* auto_tuner_status_text(void);

#endif
