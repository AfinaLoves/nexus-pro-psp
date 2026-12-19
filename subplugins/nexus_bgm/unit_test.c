#include "pcm.h"
#include <assert.h>
static uint8_t riff[]={
    'R','I','F','F',50,0,0,0,'W','A','V','E','J','U','N','K',1,0,0,0,1,0,
    'f','m','t',' ',16,0,0,0,1,0,1,0,0x22,0x56,0,0,0x22,0x56,0,0,1,0,8,0,
    'd','a','t','a',4,0,0,0,0,128,255,255
};
static int readblock(int fd,unsigned pos,void *out,unsigned n) {
    (void)fd;
    assert(pos+n<=sizeof riff);
    memcpy(out,riff+pos,n);
    return (int)n;
}
static int count;
static int values[16];
static int emit(void *ctx,int l,int r) {
    (void)ctx;
    assert(l==r && count<16);
    values[count++]=l;
    return 0;
}
int main(void) {
    Pcm p={0};
    assert(!wave_header(&p,0,sizeof riff,readblock));
    assert(p.off==54 && p.left==4 && p.rate==22050);
    Resampler m={0};
    assert(!convert(&m,&p,riff+p.off,2,emit,0));
    assert(!convert(&m,&p,riff+p.off+2,2,emit,0));
    assert(!finish(&m,emit,0));
    assert(count==8 && values[0]==-32768 && values[1]==-16384 && values[7]==32512);
    m=(Resampler){0};
    p.rate=44100;
    count=0;
    assert(!convert(&m,&p,riff+p.off,4,emit,0) && !finish(&m,emit,0));
    assert(count==4 && values[0]==-32768 && values[1]==0 && values[3]==32512);
    assert(sample((uint8_t[]){255,127},16)==32767);
    assert(sample((uint8_t[]){0,128},16)==-32768);
    assert(wave_header(&p,0,sizeof riff-1,readblock)<0);
    riff[30]=3;
    assert(wave_header(&p,0,sizeof riff,readblock)<0);
    riff[30]=1;
    riff[53]=255;
    assert(wave_header(&p,0,sizeof riff,readblock)<0);
    uint8_t tag[10]={'I','D','3',3,0,0,0,0,1,5};
    assert(mp3_start(tag,1000)==143 && mp3_start(tag,140)<0);
    tag[9]=128;
    assert(mp3_start(tag,1000)<0);
    return 0;
}
