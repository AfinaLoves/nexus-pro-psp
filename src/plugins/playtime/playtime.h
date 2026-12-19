#ifndef NEXUS_PLAYTIME_H
#define NEXUS_PLAYTIME_H

#include <stdint.h>

#define NEXUS_PLAYTIME_BIN   "ms0:/seplugins/nexus_playtime.bin"
#define PLAYTIME_MAX_GAMES   48
#define PLAYTIME_AUTOSAVE_S  300 /* Auto-save every 5 minutes (no manual Save needed!) */

void        playtime_init(int is_vsh, const char *game_id);
void        playtime_tick_1s(int is_paused);
int         playtime_save(void);
uint32_t    playtime_get_current_sec(void);
uint32_t    playtime_get_vsh_sec(void);
uint32_t    playtime_get_total_xp(void);
int         playtime_get_level(void);
const char *playtime_get_rank(void);
void        playtime_format_str(uint32_t total_sec, char *buf, int buf_len);

#endif