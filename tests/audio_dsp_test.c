#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "audio_dsp.h"
static AudioDspState state;
static int16_t pcm[2048], dry[2048];
static void run(AudioDspParams p,unsigned n,unsigned channels) {
    audio_dsp_reset(&state); audio_dsp_process(&state,pcm,n,channels,0,&p);
}
int main(void) {
    AudioDspParams p;
    unsigned i,j;
    assert(sizeof(AudioDspState)<=6*1024);
    assert(sizeof(AudioMeJob)==64);
    for(int preset=0;preset<5;++preset) {
        audio_dsp_preset(&p,preset); memset(pcm,0,sizeof(pcm)); run(p,1024,2);
        for(i=0;i<2048;++i) assert(pcm[i]==0);
    }
    audio_dsp_preset(&p,0); p.gain=200;
    for(i=0;i<2048;++i) pcm[i]=i&1?32767:-32768;
    run(p,1024,2);
    for(i=0;i<2048;++i) assert(pcm[i]<32767 && pcm[i]>-32768);
    for(int x=0;x<200000;++x) {
        assert(audio_dsp_limit(x)>=audio_dsp_limit(x-1));
        assert(audio_dsp_limit(-x)==-audio_dsp_limit(x));
    }
    assert(audio_dsp_limit(INT_MIN)>INT16_MIN);
    assert(audio_dsp_limit(INT_MAX)<INT16_MAX);
    audio_dsp_preset(&p,2); p.bass=0;
    pcm[0]=1000; pcm[1]=-1000; run(p,1,2);
    assert(pcm[0]>=1640 && pcm[0]<=1660 && pcm[1]==-pcm[0]);
    pcm[0]=pcm[1]=1000; run(p,1,2); assert(pcm[0]==1000 && pcm[1]==1000);
    audio_dsp_preset(&p,1); memset(pcm,0,sizeof(pcm)); pcm[0]=16000;
    run(p,40,2); /* Immediate side widening; delayed opposite-ear crossfeed at frame 18. */
    assert(pcm[18*2+1]>0 && pcm[17*2+1]==0);
    audio_dsp_preset(&p,2); p.bass=100;
    for(i=0;i<2048;++i) pcm[i]=1000;
    run(p,1024,2); assert(pcm[2046]>1400);
    audio_dsp_preset(&p,4);
    for(i=0;i<2048;++i) pcm[i]=30000;
    run(p,1024,2); assert(pcm[0]<21000 && pcm[2046]<21000);
    for(i=0;i<2048;++i) pcm[i]=1000;
    run(p,1024,2); assert(pcm[0]>1000);
    audio_dsp_preset(&p,1); p.bass=100;
    for(i=0;i<1024;++i) pcm[i]=1000;
    run(p,1024,1); for(i=0;i<1024;++i) assert(pcm[i]==1000);
    /* OFF bit-identical, regardless of dormant spatial parameters. */
    audio_dsp_preset(&p,0); p.bass=100; p.depth=100;
    for(i=0;i<2048;++i) dry[i]=pcm[i]=(int16_t)(i*97U);
    run(p,1024,2); assert(!memcmp(pcm,dry,sizeof(pcm)));
    /* Random + full-scale stress all presets, boost steps and mono/stereo. */
    uint32_t seed=1;
    for(j=0;j<500;++j) {
        audio_dsp_preset(&p,j%5); p.gain=100+(j%11)*10; p.depth=100; p.bass=100; p.drc=j&1;
        for(i=0;i<2048;++i) { seed=seed*1664525U+1013904223U; pcm[i]=(int16_t)(seed>>16); }
        audio_dsp_process(&state,pcm,1024,1+(j&1),j%9,&p);
    }
    /* Channel state isolation and block-boundary invariance. */
    audio_dsp_reset(&state); audio_dsp_preset(&p,1);
    memset(pcm,0,sizeof(pcm)); pcm[0]=10000;
    audio_dsp_process_stereo(&state,pcm,1024,0,&p);
    memcpy(dry,pcm,sizeof(pcm)); audio_dsp_reset(&state);
    memset(pcm,0,sizeof(pcm)); pcm[0]=10000;
    for(i=0;i<4;++i) audio_dsp_process_stereo(&state,pcm+i*512,256,0,&p);
    assert(!memcmp(dry,pcm,sizeof(pcm)));
    memset(pcm,0,sizeof(pcm)); audio_dsp_process_stereo(&state,pcm,1024,1,&p);
    for(i=0;i<2048;++i) assert(!pcm[i]);
    printf("DSP PASS: silence, limiter, width, Haas, bass, DRC, mono, bypass, 500 fuzz blocks; state=%zu bytes\n",sizeof(state));
    return 0;
}
