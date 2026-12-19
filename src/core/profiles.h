#pragma once
/* Per-Game Profiles v2: ms0:/seplugins/nexus_profiles.cfg keyed by GAME_ID */
int  game_profiles_apply(const char *game_id); /* returns 1 if profile found+applied */
int  game_profiles_save(const char *game_id);  /* saves current cfg for GAME_ID */
void profiles_load(void);
void profiles_move(int step);
int profiles_selection(void);
int profiles_table_ready(void);
int profiles_apply(void);
int profiles_applied(void);
void profiles_start(int cpu);
