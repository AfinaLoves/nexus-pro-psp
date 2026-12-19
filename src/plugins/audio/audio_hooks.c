#ifdef NEXUS_WITH_USB_CAPTURE
#include "../usb_capture/usb_capture.h"
#endif
#include "audio_hooks.h"
#include "../me_core/me_core.h"
#include <pspkernel.h>
#include <pspsdk.h>
#include <systemctrl.h>
#include <string.h>
enum { CH_RESERVE,CH_LENGTH,CH_FORMAT,CH_RELEASE,O2_RESERVE,O2_LENGTH,O2_RELEASE,
       SRC_RESERVE,SRC_RELEASE,OUT,OUT_BLOCK,PAN,PAN_BLOCK,O2_OUT,SRC_OUT,HOOK_COUNT };
typedef struct { unsigned frames, channels, generation; } Channel;
typedef struct { int16_t pcm[AUDIO_MAX_FRAMES*2]; } __attribute__((aligned(64))) Scratch;
static Channel channel[AUDIO_STREAMS];
static Scratch scratch[2];
static int scratch_owner[2]={-1,-1};
/* Retail 09g extScKernel (partition 8), never partition 1 or zero-sized 10.
   CPU fallback must remain accessible when Sony owns ME's private eDRAM. */
#define DSP_STATE_STRIDE ((sizeof(AudioDspState)+63U)&~63U)
static SceUID state_block=-1;
static AudioDspState *committed_state, *transaction_state;
#define committed (*committed_state)
#define transaction (*transaction_state)
static AudioMeJob job;
static AudioDspParams config={0,100,50,0,0};
static AudioHookStatus status;
static void *original[HOOK_COUNT];
static unsigned char patched[HOOK_COUNT];
static int (*rest_channel)(int), (*rest_src)(void);
static volatile int processing, stopping, inflight;
static uint32_t generation[AUDIO_STREAMS];
static int call_output(int id,int ch,int left,int right,void *buf) {
    if(id==O2_OUT || id==SRC_OUT) return ((int(*)(int,void *))original[id])(left,buf);
    if(id==PAN || id==PAN_BLOCK) return ((int(*)(int,int,int,void *))original[id])(ch,left,right,buf);
    return ((int(*)(int,int,void *))original[id])(ch,left,buf);
}
static void enter(void) { int irq=sceKernelCpuSuspendIntr(); ++inflight; sceKernelCpuResumeIntr(irq); }
static int leave(int ret) { int irq=sceKernelCpuSuspendIntr(); --inflight; sceKernelCpuResumeIntr(irq); return ret; }
static int mutate_lock(void) {
    int irq=sceKernelCpuSuspendIntr(), ok=!processing;
    if(ok) processing=1;
    sceKernelCpuResumeIntr(irq);
    return ok;
}
static int mutate_done(int ret) {
    int irq=sceKernelCpuSuspendIntr(); processing=0; sceKernelCpuResumeIntr(irq);
    return leave(ret);
}
static void collect(void) {
    unsigned i;
    for(i=0;i<2;++i) if(scratch_owner[i]>=0) {
        int ch=scratch_owner[i];
        int rest=ch==8?rest_src():rest_channel(ch);
        /* Negative means unreserved: successful release has dropped the DMA reference. */
        if(rest<=0) scratch_owner[i]=-1;
    }
}
static int readable(void *buf,unsigned bytes,u32 k1) {
    uintptr_t a=(uintptr_t)buf, phys=a&0x1FFFFFFFU;
    if((a&1) || bytes>0x0C000000U-0x08800000U) return 0;
    if(k1 && ((a&0x80000000U) || phys<0x08800000U)) return 0;
    return phys>=0x08000000U && phys<=0x0C000000U-bytes;
}
static int output(int id,int ch,int left,int right,void *buf) {
    AudioDspParams p;
    Channel meta;
    int slot=-1,ret,irq,used_me=0;
    unsigned i,bytes;
    u32 k1;
    enter();
    irq=sceKernelCpuSuspendIntr(); p=config;
    if(stopping || !buf || ch<0 || ch>=9 || audio_dsp_bypass(&p)) {
#ifdef NEXUS_WITH_USB_CAPTURE
        Channel bm = (ch >= 0 && ch < 9) ? channel[ch] : (Channel){0};
#endif
        sceKernelCpuResumeIntr(irq);
#ifdef NEXUS_WITH_USB_CAPTURE
        if (buf && bm.frames > 0 && bm.channels > 0)
            usb_capture_on_audio(buf, (int)bm.frames, (int)bm.channels, 44100);
#endif
        return leave(call_output(id,ch,left,right,buf));
    }
    meta=channel[ch];
    if(!meta.frames || meta.frames>AUDIO_MAX_FRAMES || !meta.channels || processing) {
        ++status.bypassed; sceKernelCpuResumeIntr(irq);
        return leave(call_output(id,ch,left,right,buf));
    }
    processing=1; sceKernelCpuResumeIntr(irq);
    bytes=meta.frames*meta.channels*2;
    k1=pspSdkGetK1();
    if(!readable(buf,bytes,k1)) goto bypass;
    pspSdkSetK1(0);
    collect();
    for(i=0;i<2;++i) if(scratch_owner[i]==-1) { slot=(int)i; scratch_owner[i]=-2; break; }
    if(slot<0) { pspSdkSetK1(k1); goto bypass; }
    if(generation[ch]!=meta.generation) {
        audio_dsp_reset_stream(&committed,ch); generation[ch]=meta.generation;
    }
    memcpy(scratch[slot].pcm,buf,bytes);
    /* Shared pointers are exclusively KSEG1 on ME. No ME cache line aliases. */
    job.pcm=(uint32_t)ME_UNCACHED(scratch[slot].pcm);
    job.state_in=(uint32_t)ME_UNCACHED(&committed);
    job.state_out=(uint32_t)ME_UNCACHED(&transaction);
    job.frames=meta.frames; job.channels=meta.channels; job.stream=ch; job.params=p;
    sceKernelDcacheWritebackInvalidateRange(&committed,sizeof(committed));
    sceKernelDcacheWritebackInvalidateRange(&transaction,sizeof(transaction));
    sceKernelDcacheWritebackInvalidateRange(&scratch[slot],sizeof(scratch[slot]));
    sceKernelDcacheWritebackInvalidateRange(&job,sizeof(job));
    if(me_core_submit_job(ME_JOB_AUDIO_DSP,&job,ME_AUDIO_TIMEOUT_US)==ME_OK) {
        /* Main CPU has not touched these lines while ME was writing uncached. */
        sceKernelDcacheInvalidateRange(&transaction,sizeof(transaction));
        sceKernelDcacheInvalidateRange(&scratch[slot],sizeof(scratch[slot]));
        used_me=1;
    } else {
        /* A timed out ME is reset by submit before it returns. Discard partial writes. */
        sceKernelDcacheInvalidateRange(&scratch[slot],sizeof(scratch[slot]));
        memcpy(scratch[slot].pcm,buf,bytes);
        memcpy(&transaction,&committed,sizeof(transaction));
        audio_dsp_process(&transaction,scratch[slot].pcm,meta.frames,meta.channels,ch,&p);
    }
    sceKernelDcacheWritebackRange(scratch[slot].pcm,bytes);
#ifdef NEXUS_WITH_USB_CAPTURE
    usb_capture_on_audio(scratch[slot].pcm, (int)meta.frames, (int)meta.channels, 44100);
#endif
    ret=call_output(id,ch,left,right,scratch[slot].pcm);
    if(ret>=0) {
        memcpy(&committed,&transaction,sizeof(committed));
        scratch_owner[slot]=ch;
        if(used_me) ++status.me_jobs; else ++status.cpu_jobs;
        status.last_me=used_me;
    } else scratch_owner[slot]=-1;
    pspSdkSetK1(k1);
    irq=sceKernelCpuSuspendIntr(); processing=0; sceKernelCpuResumeIntr(irq);
    return leave(ret);
bypass:
    irq=sceKernelCpuSuspendIntr(); ++status.bypassed; processing=0; sceKernelCpuResumeIntr(irq);
    return leave(call_output(id,ch,left,right,buf));
}
static void track(int ch,int frames,int channels) {
    int irq;
    if(ch<0 || ch>=9) return;
    irq=sceKernelCpuSuspendIntr();
    if(frames>=0) channel[ch].frames=(unsigned)frames;
    if(channels>=0) channel[ch].channels=(unsigned)channels;
    ++channel[ch].generation;
    sceKernelCpuResumeIntr(irq);
}
static int reserve(int ch,int frames,int format) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(int,int,int))original[CH_RESERVE])(ch,frames,format);
    if(r>=0) track(r,frames,format==0?2:1);
    return mutate_done(r);
}
static int length(int ch,int n) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(int,int))original[CH_LENGTH])(ch,n);
    if(r>=0) track(ch,n,-1);
    return mutate_done(r);
}
static int format(int ch,int f) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(int,int))original[CH_FORMAT])(ch,f);
    if(r>=0) track(ch,-1,f==0?2:1);
    return mutate_done(r);
}
static int release(int ch) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(int))original[CH_RELEASE])(ch);
    if(r>=0) track(ch,0,0);
    return mutate_done(r);
}
static int o2reserve(int n) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(int))original[O2_RESERVE])(n);
    if(r>=0) track(8,n,2);
    return mutate_done(r);
}
static int o2length(int n) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(int))original[O2_LENGTH])(n);
    if(r>=0) track(8,n,-1);
    return mutate_done(r);
}
static int special_release(int id) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(void))original[id])();
    if(r>=0) track(8,0,0);
    return mutate_done(r);
}
static int o2release(void) { return special_release(O2_RELEASE); }
static int srcrelease(void) { return special_release(SRC_RELEASE); }
static int srcreserve(int n,int hz,int chans) {
    int r; enter(); if(!mutate_lock()) return leave((int)0x80260002U);
    r=((int(*)(int,int,int))original[SRC_RESERVE])(n,hz,chans);
    /* DSP coefficients are 44100Hz. Other rates/4-channel SRC pass through intact. */
    if(r>=0) track(8,hz==44100 && chans==2?n:0,chans==2?2:0);
    return mutate_done(r);
}
static int out(int ch,int v,void *b) {return output(OUT,ch,v,v,b);}
static int block(int ch,int v,void *b) {return output(OUT_BLOCK,ch,v,v,b);}
static int pan(int ch,int l,int r,void *b) {return output(PAN,ch,l,r,b);}
static int panblock(int ch,int l,int r,void *b) {return output(PAN_BLOCK,ch,l,r,b);}
static int o2out(int v,void *b) {return output(O2_OUT,8,v,v,b);}
static int srcout(int v,void *b) {return output(SRC_OUT,8,v,v,b);}
static void *const gates[HOOK_COUNT]={reserve,length,format,release,o2reserve,o2length,o2release,
    srcreserve,srcrelease,out,block,pan,panblock,o2out,srcout};
static void *find(uint32_t nid) {
    uintptr_t p=sctrlHENFindFunction("sceAudio_Driver","sceAudio",nid);
    if(!p) p=sctrlHENFindFunction("sceAudio","sceAudio",nid);
    return (void *)p;
}
int audio_hooks_init(void) {
    static const uint32_t nids[HOOK_COUNT]={0x5EC81C55,0xCB2E439E,0x95FD0C2D,0x6FC46853,
        0x01562BA3,0x63F2889C,0x43196845,0x38553111,0x5C37C0AE,
        0x8C1009B2,0x136CAF51,0xE2D56B2D,0x13F592BC,0x2D53F36E,0xE0727056};
    unsigned i,j;
    u32 k1;
    if(status.installed) return 0;
    if(!me_core_cfw_available()) return -1;
    k1=pspSdkSetK1(0);
    rest_channel=(void *)find(0xE9D97901); rest_src=(void *)find(0x647CEF33);
    if(!rest_channel || !rest_src) { pspSdkSetK1(k1); return -1; }
    for(i=0;i<HOOK_COUNT;++i) {
        original[i]=find(nids[i]);
        if(!original[i]) { pspSdkSetK1(k1); return -1; }
    }
    for(i=0;i<HOOK_COUNT;++i) {
        for(j=0;j<i;++j) if(original[i]==original[j]) break;
        if(j!=i) {
            /* Only same-ABI SRC/Output2 aliases can share a gate. */
            if(!((i==SRC_RELEASE && j==O2_RELEASE) || (i==SRC_OUT && j==O2_OUT))) {
                pspSdkSetK1(k1); return -1;
            }
        }
    }
    state_block=sceKernelAllocPartitionMemory(8,"NexusAudioState",PSP_SMEM_Low,
                                              DSP_STATE_STRIDE*2+63,NULL);
    if(state_block<0) { pspSdkSetK1(k1); return -1; }
    uintptr_t state_base=(uintptr_t)sceKernelGetBlockHeadAddr(state_block);
    if(!state_base) {
        sceKernelFreePartitionMemory(state_block); state_block=-1;
        pspSdkSetK1(k1); return -1;
    }
    state_base=(state_base+63U)&~(uintptr_t)63U;
    committed_state=(AudioDspState *)state_base;
    transaction_state=(AudioDspState *)(state_base+DSP_STATE_STRIDE);
    audio_dsp_reset(&committed); stopping=0;
    for(i=0;i<HOOK_COUNT;++i) {
        for(j=0;j<i;++j) if(original[i]==original[j]) break;
        if(j==i) { sctrlHENPatchSyscall(original[i],gates[i]); patched[i]=1; }
    }
    sceKernelDcacheWritebackInvalidateAll(); sceKernelIcacheInvalidateAll();
    status.installed=1; pspSdkSetK1(k1); return 0;
}
int audio_hooks_shutdown(void) {
    unsigned i;
    uint32_t start;
    u32 k1;
    if(!status.installed) return 0;
    k1=pspSdkSetK1(0); stopping=1;
    for(i=0;i<HOOK_COUNT;++i) if(patched[i]) {
        sctrlHENPatchSyscall(gates[i],original[i]); patched[i]=0;
    }
    sceKernelDcacheWritebackInvalidateAll(); sceKernelIcacheInvalidateAll();
    start=sceKernelGetSystemTimeLow();
    while(inflight) {
        if(me_deadline_expired(start,sceKernelGetSystemTimeLow(),500000)) { pspSdkSetK1(k1); return -1; }
        sceKernelDelayThread(1000);
    }
    do {
        collect();
        if(scratch_owner[0]==-1 && scratch_owner[1]==-1) break;
        if(me_deadline_expired(start,sceKernelGetSystemTimeLow(),500000)) { pspSdkSetK1(k1); return -1; }
        sceKernelDelayThread(1000);
    } while(1);
    sceKernelFreePartitionMemory(state_block); state_block=-1;
    committed_state=NULL; transaction_state=NULL;
    status.installed=0; pspSdkSetK1(k1); return 0;
}
void audio_hooks_configure(const AudioDspParams *p) {
    AudioDspParams next=*p;
    int irq;
    audio_dsp_sanitize(&next);
    irq=sceKernelCpuSuspendIntr(); config=next; sceKernelCpuResumeIntr(irq);
}
void audio_hooks_get_status(AudioHookStatus *out_status) {
    int irq=sceKernelCpuSuspendIntr(); *out_status=status; sceKernelCpuResumeIntr(irq);
}
