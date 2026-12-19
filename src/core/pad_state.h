#pragma once
#include <stdint.h>

typedef struct {
    uint32_t buttons,stamp,life;
    uint8_t x,y;
} NexusPadState;
static inline int nx_pad_write(NexusPadState *s, unsigned buttons, int x, int y, unsigned ttl, uint32_t now) {
    if ((unsigned)x>255 || (unsigned)y>255 || ttl>1000) return -1;
    s->buttons=buttons & 0xF3F9u; /* face, D-pad, L/R, select/start */
    s->x=(uint8_t)x; s->y=(uint8_t)y;
    s->stamp=now; s->life=ttl*1000u;
    return 0;
}
static inline void nx_pad_mix(NexusPadState *s,unsigned *buttons,uint8_t *x,uint8_t *y,uint32_t now) {
    if (now-s->stamp>=s->life) { s->life=0; return; }
    *buttons|=s->buttons;
    if (s->x!=128) *x=s->x;
    if (s->y!=128) *y=s->y;
}
