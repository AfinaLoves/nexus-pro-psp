#include "audio_dsp.h"
static int clamp(int x,int low,int high) { return x<low?low:x>high?high:x; }
void audio_dsp_reset_stream(AudioDspState *state,unsigned stream) {
    unsigned i;
    unsigned char *p;
    if(stream>=AUDIO_STREAMS) return;
    p=(unsigned char *)&state->stream[stream];
    for(i=0;i<sizeof(AudioDspStream);++i) p[i]=0;
}
void audio_dsp_reset(AudioDspState *state) {
    unsigned i;
    for(i=0;i<AUDIO_STREAMS;++i) audio_dsp_reset_stream(state,i);
}
void audio_dsp_sanitize(AudioDspParams *p) {
    p->preset=clamp(p->preset,0,4); p->gain=clamp(p->gain,100,200);
    p->depth=clamp(p->depth,0,100); p->bass=clamp(p->bass,0,100); p->drc=!!p->drc;
}
void audio_dsp_preset(AudioDspParams *p,int preset) {
    p->preset=clamp(preset,0,4); p->gain=100; p->depth=50; p->bass=0; p->drc=0;
    if(p->preset==2) p->bass=20;
    if(p->preset==3) { p->gain=130; p->bass=70; p->depth=40; }
    if(p->preset==4) { p->gain=130; p->drc=1; p->depth=0; }
}
const char *audio_dsp_preset_name(int p) {
    switch(p) {
    case 1:return "3D Headphones"; case 2:return "Wide Speakers";
    case 3:return "Bass Cinema"; case 4:return "Night Mode"; default:return "OFF";
    }
}
int audio_dsp_bypass(const AudioDspParams *p) {
    return p->preset==0 && p->gain==100 && !p->drc;
}
int16_t audio_dsp_limit(int32_t x) {
    /* Continuous knee with derivative 1. Strictly below full scale for finite x.
       Bound before the unsigned product; even INT_MIN is well-defined. */
    uint32_t a=x<0 ? 0U-(uint32_t)x : (uint32_t)x;
    if(a>24576U) {
        uint32_t d=a-24576U;
        if(d>262144U) d=262144U;
        a=24576U+(d*8191U)/(8191U+d);
    }
    return (int16_t)(x<0?-(int32_t)a:(int32_t)a);
}
static int32_t magnitude(int32_t x) { return x<0?-x:x; }
void audio_dsp_process(AudioDspState *state,int16_t *pcm,unsigned frames,
                       unsigned channels,unsigned stream,const AudioDspParams *params) {
    unsigned n,c;
    AudioDspParams p=*params;
    AudioDspStream *s;
    int width, gain, bass;
    if(!pcm || !frames || stream>=AUDIO_STREAMS || (channels!=1 && channels!=2)) return;
    audio_dsp_sanitize(&p);
    if(audio_dsp_bypass(&p)) return;
    s=&state->stream[stream];
    if(s->preset!=p.preset) { audio_dsp_reset_stream(state,stream); s->preset=p.preset; }
    /* Q15 coefficients, effective widths 1.35 / 1.65 at default depth=50. */
    width=32768+(p.preset==2?426:p.preset==1?229:p.preset==3?164:0)*p.depth;
    gain=p.gain*32768/100;
    bass=p.bass*16384/100;
    for(n=0;n<frames;++n) {
        int32_t v[2]={pcm[n*channels],channels==2?pcm[n*channels+1]:0};
        if(channels==2 && p.preset>=1 && p.preset<=3) {
            int32_t mid=(v[0]+v[1])/2, side=(v[0]-v[1])/2;
            /* Divide before multiply into Q15 to keep every operation in int32. */
            side=(side* (width/2))/16384;
            v[0]=mid+side; v[1]=mid-side;
            for(c=0;c<2;++c) {
                int32_t delayed=s->haas[s->haas_pos][1-c];
                s->shadow[c]+=(delayed-s->shadow[c])/8;
                s->low[c]+=(pcm[n*2+c]-s->low[c])/64;
                if(p.preset==1) v[c]+=(s->shadow[c]*(p.depth*80))/32768;
                v[c]+=(s->low[c]*bass)/32768;
            }
            s->haas[s->haas_pos][0]=pcm[n*2];
            s->haas[s->haas_pos][1]=pcm[n*2+1];
            if(++s->haas_pos==18) s->haas_pos=0;
            if(p.preset==1 || p.preset==3) {
                for(c=0;c<2;++c) {
                    int32_t a=s->comb_a[s->comb_a_pos][c], b=s->comb_b[s->comb_b_pos][c];
                    int32_t wet=(a+b)/2;
                    int32_t ap=s->allpass[s->allpass_pos][c], out=ap-wet/2;
                    s->comb_a[s->comb_a_pos][c]=audio_dsp_limit(v[c]/4+a/2);
                    s->comb_b[s->comb_b_pos][c]=audio_dsp_limit(v[c]/4+b/2);
                    s->allpass[s->allpass_pos][c]=audio_dsp_limit(wet+out/2);
                    v[c]+=(out*p.depth)/400;
                }
                if(++s->comb_a_pos==43) s->comb_a_pos=0;
                if(++s->comb_b_pos==61) s->comb_b_pos=0;
                if(++s->allpass_pos==17) s->allpass_pos=0;
            }
        }
        if(p.drc) {
            int32_t peak=magnitude(v[0]);
            int32_t other=channels==2?magnitude(v[1]):0;
            int32_t target, scale;
            if(other>peak) peak=other;
            if(peak>s->envelope) s->envelope=peak; /* instantaneous linked attack */
            else s->envelope-=(s->envelope-peak+4095)/4096; /* ~93ms release */
            target=s->envelope>6000 ? 6000+(s->envelope-6000)/6 : s->envelope;
            scale=s->envelope ? target*32768/s->envelope : 32768;
            /* 1.5 makeup: quiet dialogue raised, loud peaks compressed. */
            for(c=0;c<channels;++c) v[c]=((v[c]/2)*scale/16384)*3/2;
        }
        for(c=0;c<channels;++c) {
            /* v is bounded < 160k by the chain. Q15 gain in two parts avoids overflow. */
            int32_t x=v[c]*(gain/32768)+(v[c]/32768)*(gain%32768)
                +((v[c]%32768)*(gain%32768))/32768;
            pcm[n*channels+c]=audio_dsp_limit(x);
        }
    }
}
void audio_dsp_process_stereo(AudioDspState *s,int16_t *pcm,unsigned n,unsigned stream,const AudioDspParams *p) {
    audio_dsp_process(s,pcm,n,2,stream,p);
}
