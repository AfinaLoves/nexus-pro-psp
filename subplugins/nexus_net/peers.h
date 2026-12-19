#pragma once
#include <stdint.h>
#include <string.h>

typedef struct {
    uint8_t mac[6];
    char nick[17];
    uint32_t seq, expected, lost, seen_at, epoch;
    int seen, active;
} Peer;

static void peer_sample(Peer *p,uint32_t epoch,uint32_t seq,uint32_t now) {
    if (!p->seen || p->epoch!=epoch || now-p->seen_at>30000000u) {
        p->seen=1;
        p->expected=p->lost=0;
        p->epoch=epoch;
    } else {
        unsigned delta=seq-p->seq;
        if (!delta || delta>=0x80000000u) return;
        /* Bound the estimator, discard implausible jumps and reorderings. */
        if (delta>60u) return;
        if (p->expected>=1000) { p->expected/=2; p->lost/=2; }
        p->expected+=delta; p->lost+=delta-1;
    }
    p->seq=seq;
    p->seen_at=now;
}
static int loss_pct(const Peer *p,uint32_t now) {
    if (!p->seen || !p->expected || now-p->seen_at>5000000u) return -1;
    return (int)((100u*p->lost+p->expected/2u)/p->expected);
}

static void peer_name(char out[17],const char *name) {
    unsigned n=0;
    while (n<16 && name[n]) {
        unsigned c=(unsigned char)name[n];
        out[n++]=(c>=32 && c<127)?(char)c:'?';
    }
    out[n]=0;
}
static int peer_index(Peer *p,int count,const unsigned char mac[6]) {
    for (int i=0;i<count;++i) if (!memcmp(p[i].mac,mac,6)) return i;
    return -1;
}
