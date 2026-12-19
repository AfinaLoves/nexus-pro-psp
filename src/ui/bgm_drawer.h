#ifndef NEXUS_BGM_DRAWER_H
#define NEXUS_BGM_DRAWER_H

#include <stdint.h>
#include "../core/nexus_services.h"

int  bgm_drawer_register(int owner, const NexusBgmDrawer *drawer);
void bgm_drawer_forget(int owner);
int  bgm_drawer_is_registered(void);

int  bgm_drawer_is_open(void);
int  bgm_drawer_is_visible(void);
void bgm_drawer_set_open(int open);
void bgm_drawer_toggle(void);
void bgm_drawer_close(void);

void bgm_drawer_handle_input(uint32_t pressed, uint32_t cur);
void bgm_drawer_mark_dirty(void);
int  bgm_drawer_consume_dirty(void);
void bgm_drawer_prepare(int slot);
void bgm_drawer_render(int slot);

#endif /* NEXUS_BGM_DRAWER_H */
