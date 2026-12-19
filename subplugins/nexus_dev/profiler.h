#pragma once
#include <stddef.h>
#include "../../src/core/nexus_services.h"
#define SITES 16
typedef struct { unsigned pc,kind,stamp,score; } Site;
typedef struct {
    Site site[SITES];
    unsigned start,frame,ge_us,frame_us;
    int pending,seen,hold;
} Profile;

static inline unsigned smooth(unsigned old,unsigned x) {
    return old ? (7*old+x+4)/8 : x;
}
static inline void capture(Profile *s,unsigned event,unsigned now,unsigned ra,unsigned arg) {
    if (s->hold) return;
    if (event==NX_GE_START) {
        if (!s->pending || now-s->start>250000) s->start=now;
        s->pending=1;
    } else if (event==NX_GE_DONE) {
        unsigned d=now-s->start;
        if (s->pending && d<=250000) s->ge_us=smooth(s->ge_us,d);
        s->pending=0;
    } else if (event==NX_PRESENT) {
        unsigned d=now-s->frame;
        if (s->seen && d>=1000 && d<=250000) s->frame_us=smooth(s->frame_us,d);
        s->frame=now; s->seen=1;
    } else {
        /* Return link from a user call through a syscall stub, after delay slot.
           Only retain aligned addresses, never read instructions at them. */
        if (ra<0x08800008u || ra>=0x0C000000u || (ra&3) ||
            (event==NX_DELAY && arg>20000)) return;
        Site *slot=NULL;
        unsigned oldest=0;
        for (int i=0;i<SITES;i++) {
            Site *v=&s->site[i];
            unsigned dt=now-v->stamp;
            if (v->pc==ra-8 && v->kind==event) {
                if (dt>=14000 && dt<=19500) {
                    if (v->score<99) v->score++;
                } else if (dt>250000) v->score=0;
                else if (v->score) v->score--;
                v->stamp=now;
                return;
            }
            if (!v->pc || (dt>oldest && (!slot || slot->pc))) {
                slot=v; oldest=dt;
            }
        }
        if (slot && (!slot->pc || oldest>50000)) *slot=(Site){ra-8,event,now,0};
    }
}
static inline unsigned candidates(const Profile *s, unsigned index,Site *out) {
    unsigned n=0;
    for (int i=0;i<SITES;i++) if (s->site[i].score>=5) {
        if (n++==index) *out=s->site[i];
    }
    return n;
}
