#include <assert.h>
#include <stdio.h>
#include "pad.h"

/* Standalone two-block SHA-1 oracle for the 80/84-byte HMAC inputs. */
static uint32_t rol(uint32_t x,unsigned n) { return x<<n | x>>(32-n); }
static int sha(unsigned char *p,unsigned n,unsigned char *out) {
    unsigned char blocks[128]={0};
    uint32_t h[]={0x67452301u,0xefcdab89u,0x98badcfeu,0x10325476u,0xc3d2e1f0u};
    assert(n==80 || n==84);
    memcpy(blocks,p,n); blocks[n]=128;
    blocks[126]=(unsigned char)(n>>5); blocks[127]=(unsigned char)(n<<3);
    for (unsigned j=0;j<128;j+=64) {
        uint32_t w[80]={0},a=h[0],b=h[1],c=h[2],d=h[3],e=h[4];
        for (int i=0;i<64;i++) w[i/4]=(w[i/4]<<8)|blocks[j+i];
        for (int i=0;i<80;i++) {
            if (i>=16) w[i]=rol(w[i-3]^w[i-8]^w[i-14]^w[i-16],1);
            uint32_t f=i<20?((b&c)|(~b&d))+0x5a827999u:
                       i<40?(b^c^d)+0x6ed9eba1u:
                       i<60?((b&c)|(b&d)|(c&d))+0x8f1bbcdcu:(b^c^d)+0xca62c1d6u;
            uint32_t t=rol(a,5)+f+e+w[i]; e=d; d=c; c=rol(b,30); b=a; a=t;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e;
    }
    for (unsigned i=0;i<20;i++) out[i]=(unsigned char)(h[i/4]>>(24-8*(i%4)));
    return 0;
}
int main(void) {
    /* Independent .NET HMACSHA1 reference, first twelve bytes. */
    unsigned char msg[]={78,88,74,49,1,0,0,0,255,255,255,255,130,128,255,0,
       0xbc,0x7d,0xdb,0x28,0x72,0x8e,0x35,0xe9,0x2d,0xd1,0x80,0x7f};
    const char *key="0123456789ABCDEF";
    Pad pad={0};
    assert(!pad_decode(&pad,msg,27,0,key,sha));
    assert(!pad_decode(&pad,msg,28,0,"0123456789ABCDE0",sha));
    for (int i=0;i<28;i++) {
        msg[i]^=1; assert(!pad_decode(&pad,msg,28,0,key,sha)); msg[i]^=1;
    }
    assert(pad_decode(&pad,msg,28,0,key,sha));
    assert(pad.buttons==0xf3f9 && pad.x==130 && pad.y==128);
    assert(!pad_decode(&pad,msg,28,0,key,sha));
    pad.seq=2;
    assert(!pad_decode(&pad,msg,28,1,key,sha));
    pad.seq=UINT32_MAX;
    assert(pad_decode(&pad,msg,28,2,key,sha));
    PadStream stream={0};
    pad=(Pad){0};
    int accepted=0;
    for (unsigned i=0;i<17;i++) accepted+=pad_feed(&stream,&pad,msg[i],0,key,sha);
    for (unsigned i=0;i<sizeof(msg);i++) accepted+=pad_feed(&stream,&pad,msg[i],0,key,sha);
    assert(accepted==1 && !stream.used && pad.x==130);
    for (unsigned i=0;i<sizeof(msg);i++) assert(!pad_feed(&stream,&pad,msg[i],0,key,sha));
    puts("Joy HMAC, serial wrap, buttons and replay PASS");
}
