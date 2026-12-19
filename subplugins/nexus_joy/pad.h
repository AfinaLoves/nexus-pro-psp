#pragma once
#include <stdint.h>
#include <string.h>

/* NXJ1 | serial (ms) | PSP mask | LX LY RX RY | HMAC-SHA1[0:12].
 * Words are little-endian. No native structs or unaligned words on wire. */
enum { PAD_DATA=16, PAD_PACKET=28, PAD_TIMEOUT=120 };
typedef int (*PadSha)(unsigned char *,unsigned,unsigned char *);
typedef struct { uint32_t seq,buttons; uint8_t x,y; int valid; } Pad;
static uint32_t pad_u32(const uint8_t *p) {
    return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static int pad_verify(const uint8_t *msg,const char *token,PadSha sha) {
    unsigned char b[84],sum[20];
    memset(b,0x36,64);
    for (unsigned i=0;i<16;++i) b[i]^=(unsigned char)token[i];
    memcpy(b+64,msg,PAD_DATA);
    if (sha(b,64+PAD_DATA,sum)<0) return 0;
    for (unsigned i=0;i<64;++i) b[i]^=0x36^0x5C;
    memcpy(b+64,sum,20);
    if (sha(b,sizeof(b),sum)<0) return 0;
    unsigned diff=0;
    for (unsigned i=0;i<12;++i) diff|=sum[i]^msg[PAD_DATA+i];
    return !diff;
}

static int pad_decode(Pad *pad,const uint8_t *msg,int n,int map,const char *token,PadSha sha) {
    if (n!=PAD_PACKET || memcmp(msg,"NXJ1",4)) return 0;
    uint32_t seq=pad_u32(msg+4),step=seq-pad->seq;
    if (pad->valid && (!step || step>=0x80000000u)) return 0;
    if (!pad_verify(msg,token,sha)) return 0;
    uint32_t buttons=pad_u32(msg+8)&0xf3f9u;
    if (map==1 || map==2) {
        unsigned shift=map==2?8u:0u;
        uint32_t camera=(msg[14]<64?0x80u:msg[14]>192?0x20u:0u) |
                        (msg[15]<64?0x10u:msg[15]>192?0x40u:0u);
        buttons|=camera<<shift;
    }
    *pad=(Pad){seq,buttons,msg[12],msg[13],1};
    return 1;
}

/* HostFS async is a stream. Reassemble partial packets and regain framing
 * after a disconnect or a dropped byte, retaining a possible magic prefix. */
typedef struct { uint8_t bytes[PAD_PACKET]; unsigned used; } PadStream;
static int pad_feed(PadStream *s,Pad *pad,uint8_t byte,int map,const char *token,PadSha sha) {
    s->bytes[s->used++]=byte;
    while (s->used) {
        if (!memcmp(s->bytes,"NXJ1",s->used<4?s->used:4)) {
            if (s->used<PAD_PACKET) break;
            if (pad_decode(pad,s->bytes,PAD_PACKET,map,token,sha)) {
                s->used=0;
                return 1;
            }
        }
        --s->used;
        memmove(s->bytes,s->bytes+1,s->used);
    }
    return 0;
}
