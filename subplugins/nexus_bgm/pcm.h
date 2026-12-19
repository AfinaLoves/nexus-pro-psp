#ifndef NX_PCM_H
#define NX_PCM_H
#include <stdint.h>
#include <string.h>
typedef struct { unsigned off,left,rate,channels,bits; } Pcm;
typedef int (*ReadBlock)(int fd,unsigned off,void *dst,unsigned n);
static unsigned le16(const uint8_t *p) { return p[0]+256u*p[1]; }
static unsigned le32(const uint8_t *p) { return le16(p)+(le16(p+2)<<16); }

/* Bound metadata walk and skip odd RIFF padding without reading entire chunks. */
static int wave_header(Pcm *pcm,int fd,unsigned size,ReadBlock readblock) {
    uint8_t b[16];
    if (size<12 || readblock(fd,0,b,12)!=12 || memcmp(b,"RIFF",4) ||
        memcmp(b+8,"WAVE",4) || le32(b+4)>size-8) return -1;
    unsigned end=8+le32(b+4);
    unsigned frame=0, pos=12;
    for (unsigned i=0;i<128 && pos<=end && end-pos>=8;++i) {
        if (readblock(fd,pos,b,8)!=8) return -1;
        pos+=8;
        unsigned n=le32(b+4);
        if (n>end-pos) return -1;
        if (!memcmp(b,"fmt ",4)) {
            if (n<16 || readblock(fd,pos,b,16)!=16 || le16(b)!=1) return -1;
            pcm->rate=le32(b+4);
            pcm->channels=le16(b+2);
            pcm->bits=le16(b+14);
            if ((pcm->channels!=1 && pcm->channels!=2) ||
                (pcm->bits!=8 && pcm->bits!=16) || pcm->rate<8000 || pcm->rate>96000) return -1;
            frame=pcm->channels*(pcm->bits/8);
            if (le16(b+12)!=frame) return -1;
        } else if (!memcmp(b,"data",4)) {
            if (!frame || !n || n%frame) return -1;
            pcm->off=pos;
            pcm->left=n;
            return 0;
        }
        pos+=n+(n&1);
    }
    return -1;
}

static int sample(const uint8_t *p,unsigned bits) {
    if (bits==8) return ((int)*p-128)*256;
    int x=(int)le16(p);
    return x>=32768 ? x-65536 : x;
}
typedef struct { unsigned phase,rate; int prev[2],primed; } Resampler;
typedef int (*Emit)(void *,int,int);
/* Linear interpolation on an exact 44100-based phase. Product fits signed
 * 32 bits by using a Q15 fraction, including opposite full-scale inputs. */
static int convert(Resampler *r,const Pcm *p,const uint8_t *src,unsigned n,Emit emit,void *ctx) {
    unsigned step=p->bits/8;
    unsigned frame=p->channels*step;
    if (!frame || !p->rate || n%frame) return -1;
    r->rate=p->rate;
    for (;n;n-=frame,src+=frame) {
        int l=sample(src,p->bits);
        int h=p->channels==1 ? l : sample(src+step,p->bits);
        if (p->rate==44100u) {
            if (emit(ctx,l,h)<0) return -1;
            r->primed=1;
            continue;
        }
        if (!r->primed) { r->prev[0]=l; r->prev[1]=h; r->primed=1; continue; }
        while (r->phase<44100u) {
            int frac=(int)((r->phase<<15)/44100u);
            int a=r->prev[0]+((l-r->prev[0])*frac>>15);
            int b=r->prev[1]+((h-r->prev[1])*frac>>15);
            if (emit(ctx,a,b)<0) return -1;
            r->phase+=p->rate;
        }
        r->phase-=44100u;
        r->prev[0]=l;
        r->prev[1]=h;
    }
    return 0;
}
static int finish(Resampler *r,Emit emit,void *ctx) {
    if (!r->primed || r->rate==44100u) return 0;
    while (r->phase<44100u) {
        if (emit(ctx,r->prev[0],r->prev[1])<0) return -1;
        r->phase+=r->rate;
    }
    return 0;
}
static int mp3_start(const uint8_t tag[10],unsigned n) {
    if (n<10) return -1;
    if (memcmp(tag,"ID3",3)) return 0;
    unsigned off=0;
    for (int i=6;i<10;i++) {
        if (tag[i]&0x80) return -1;
        off=off*128u+tag[i];
    }
    off+=10+(tag[3]==4 && (tag[5]&16)?10:0);
    return off<n ? (int)off : -1;
}
#endif
