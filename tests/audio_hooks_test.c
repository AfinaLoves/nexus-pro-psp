#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <pspkernel.h>
#include "audio_hooks.h"
#include "me_core.h"
static void *hooks[15], *last_buffer;
static const uint32_t nids[15]={0x5EC81C55,0xCB2E439E,0x95FD0C2D,0x6FC46853,
    0x01562BA3,0x63F2889C,0x43196845,0x38553111,0x5C37C0AE,
    0x8C1009B2,0x136CAF51,0xE2D56B2D,0x13F592BC,0x2D53F36E,0xE0727056};
static int rest[9],cfw,fail_output,try_mutation,mutation_result,me_simulation;
static uint32_t clock_us,k1value=1;
static unsigned char state_memory[12000] __attribute__((aligned(64)));
static int allocated;
SceUID sceKernelAllocPartitionMemory(int part,const char *name,int type,unsigned bytes,void *addr) {
    (void)name;(void)type;(void)addr;assert(part==8 && bytes<=sizeof(state_memory));
    assert(!allocated);allocated=1;return 42;
}
void *sceKernelGetBlockHeadAddr(SceUID id) {assert(id==42);return state_memory;}
int sceKernelFreePartitionMemory(SceUID id) {assert(id==42 && allocated);allocated=0;return 0;}
int sceKernelCpuSuspendIntr(void) { return 0; }
void sceKernelCpuResumeIntr(int x) { (void)x; }
uint32_t pspSdkGetK1(void) {return k1value;}
uint32_t pspSdkSetK1(uint32_t k) {uint32_t old=k1value; k1value=k; return old;}
uint32_t sceKernelGetSystemTimeLow(void) {return clock_us;}
void sceKernelDelayThread(unsigned n) {clock_us+=n;}
/* KSEG1 descriptors carry only 29 address bits. Resolve them against
 * the actual host DMA ranges, including high addresses in PIE/ASan builds. */
static void *dma_ranges[4];
static unsigned dma_next;
void sceKernelDcacheWritebackInvalidateRange(void *a,unsigned n) {
    assert(a && n);
    dma_ranges[dma_next++ % 4] = a;
}
static void *dma_ptr(uint32_t addr) {
    for (unsigned i=0;i<4;i++)
        if (((uintptr_t)dma_ranges[i]&0x1FFFFFFFu)==(addr&0x1FFFFFFFu)) return dma_ranges[i];
    assert(0 && "unpublished DMA buffer");
    return NULL;
}
void sceKernelDcacheInvalidateRange(void *a,unsigned n) {(void)a;(void)n;}
void sceKernelDcacheWritebackRange(void *a,unsigned n) {(void)a;(void)n;}
void sceKernelDcacheWritebackInvalidateAll(void) {}
void sceKernelIcacheInvalidateAll(void) {}
int me_core_cfw_available(void) {return cfw;}
int me_core_submit_job(unsigned c,void *p,unsigned t) {
    (void)c; assert(t<=1500);
    if(try_mutation) mutation_result=((int(*)(int,int))hooks[1])(0,4096);
    if(me_simulation) {
        AudioMeJob *j=p;
        int16_t *pcm=dma_ptr(j->pcm);
        AudioDspState *in=dma_ptr(j->state_in);
        AudioDspState *out_state=dma_ptr(j->state_out);
        if(me_simulation==2) {
            pcm[0]=-20000; memset(out_state,0xff,sizeof(*out_state));
            return ME_ERR_TIMEOUT;
        }
        memcpy(out_state,in,sizeof(*in));
        audio_dsp_process(out_state,pcm,j->frames,j->channels,j->stream,&j->params);
        return ME_OK;
    }
    return ME_ERR_UNAVAILABLE;
}
static int reserve(int c,int n,int f) {(void)n;(void)f;return c<0?0:c;}
static int length(int c,int n) {(void)c;(void)n;return 0;}
static int format(int c,int f) {(void)c;(void)f;return 0;}
static int release(int c) {rest[c]=0;return 0;}
static int o2reserve(int n) {(void)n;return 0;}
static int o2length(int n) {(void)n;return 0;}
static int o2release(void) {rest[8]=0;return 0;}
static int srcreserve(int n,int hz,int chans) {(void)n;(void)hz;(void)chans;return 0;}
static int srcrelease(void) {rest[8]=0;return 0;}
static int out(int ch,int v,void *b) {
    (void)v;last_buffer=b;
    if(fail_output) return -99;
    rest[ch]=256; return 256;
}
static int block(int ch,int v,void *b) {return out(ch,v,b);}
static int pan(int ch,int l,int r,void *b) {(void)r;return out(ch,l,b);}
static int panblock(int ch,int l,int r,void *b) {(void)r;return out(ch,l,b);}
static int o2out(int v,void *b) {return out(8,v,b);}
static int srcout(int v,void *b) {return out(8,v,b);}
static int getrest(int ch) {return rest[ch];}
static int getsrc(void) {return rest[8];}
static void *const originals[]={reserve,length,format,release,o2reserve,o2length,o2release,
    srcreserve,srcrelease,out,block,pan,panblock,o2out,srcout};
uintptr_t sctrlHENFindFunction(const char *mod,const char *lib,uint32_t nid) {
    (void)mod;assert(!strcmp(lib,"sceAudio"));assert(cfw);
    if(nid==0xE9D97901) return (uintptr_t)getrest;
    if(nid==0x647CEF33) return (uintptr_t)getsrc;
    for(unsigned i=0;i<15;++i) if(nids[i]==nid) return (uintptr_t)originals[i];
    return 0;
}
void sctrlHENPatchSyscall(void *old,void *next) {
    for(unsigned i=0;i<15;++i) if(old==originals[i] || old==hooks[i]) {hooks[i]=next;return;}
    assert(0);
}
int main(void) {
#ifdef _WIN32
    int16_t *pcm=VirtualAlloc((void *)0x09000000,32768,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    assert(pcm);
#else
    int16_t *pcm=mmap((void *)0x09000000,32768,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0);
    assert(pcm!=(void *)-1);
#endif
    for(unsigned i=0;i<16384;++i) pcm[i]=1000;
    assert(audio_hooks_init()<0);cfw=1;assert(!audio_hooks_init());
    for(int c=0;c<3;++c) assert(((int(*)(int,int,int))hooks[0])(c,256,0)==c);
    ((int(*)(int,int,void *))hooks[9])(0,0x8000,pcm);assert(last_buffer==pcm);
    memset(rest,0,sizeof(rest));
    AudioDspParams p={0,200,50,0,0}; audio_hooks_configure(&p);
    assert(((int(*)(int,int,void *))hooks[9])(0,0x8000,pcm)==256);
    void *a=last_buffer; assert(a!=pcm && ((int16_t *)a)[0]==2000 && pcm[0]==1000 && k1value==1);
    ((int(*)(int,int,void *))hooks[10])(1,0x8000,pcm);
    void *b=last_buffer;assert(b!=a && b!=pcm);
    ((int(*)(int,int,void *))hooks[9])(2,0x8000,pcm); assert(last_buffer==pcm);
    assert(((int16_t *)a)[0]==2000 && ((int16_t *)b)[0]==2000);
    memset(rest,0,sizeof(rest)); try_mutation=1;
    ((int(*)(int,int,void *))hooks[9])(0,0x8000,pcm);
    assert(mutation_result==(int)0x80260002U);try_mutation=0;
    memset(rest,0,sizeof(rest));me_simulation=1;
    ((int(*)(int,int,void *))hooks[9])(0,0x8000,pcm);
    assert(((int16_t *)last_buffer)[0]==2000);
    AudioHookStatus stats;audio_hooks_get_status(&stats);assert(stats.me_jobs==1 && stats.last_me==1);
    memset(rest,0,sizeof(rest));me_simulation=2;
    ((int(*)(int,int,void *))hooks[9])(0,0x8000,pcm);
    assert(((int16_t *)last_buffer)[0]==2000 && pcm[0]==1000);
    audio_hooks_get_status(&stats);assert(stats.last_me==0);
    me_simulation=0;
    memset(rest,0,sizeof(rest));
    ((int(*)(int,int))hooks[1])(0,2048);
    ((int(*)(int,int,void *))hooks[9])(0,0x8000,pcm); assert(last_buffer==pcm);
    ((int(*)(int,int))hooks[1])(0,256);
    ((int(*)(int,int))hooks[2])(0,0x10);
    audio_dsp_preset(&p,1);p.gain=100;p.bass=100;audio_hooks_configure(&p);
    memset(rest,0,sizeof(rest));
    ((int(*)(int,int,void *))hooks[9])(0,0x8000,pcm); assert(((int16_t *)last_buffer)[0]==1000);
    memset(rest,0,sizeof(rest));
    ((int(*)(int))hooks[4])(256);
    ((int(*)(int,void *))hooks[13])(0x8000,pcm);assert(last_buffer!=pcm);
    ((int(*)(void))hooks[6])();
    ((int(*)(int,int,int))hooks[7])(256,48000,2);
    ((int(*)(int,void *))hooks[14])(0x8000,pcm);assert(last_buffer==pcm);
    ((int(*)(int,int,void *))hooks[9])(0,0x8000,NULL); assert(last_buffer==NULL);
    memset(rest,0,sizeof(rest));assert(!audio_hooks_shutdown());
    assert(!allocated);
    for(unsigned i=0;i<15;++i) assert(hooks[i]==originals[i]);
#ifdef _WIN32
    assert(VirtualFree(pcm,0,MEM_RELEASE));
#else
    munmap(pcm,32768);
#endif
    puts("Audio hooks PASS: CFW guard, bypass, readonly input, DMA leases, contention, length, mono, Output2/SRC, teardown");
    return 0;
}
