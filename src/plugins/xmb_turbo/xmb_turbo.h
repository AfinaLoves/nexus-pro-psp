#ifndef NEXUS_XMB_TURBO_H
#define NEXUS_XMB_TURBO_H

#include <stdint.h>

void xmb_turbo_init(int is_vsh);
void xmb_turbo_shutdown(void);
void xmb_turbo_on_input(uint32_t buttons);
void xmb_turbo_tick(int overlay_open);
int  xmb_turbo_is_bursting(void);

#endif
