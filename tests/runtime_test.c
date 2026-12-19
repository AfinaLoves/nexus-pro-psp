/* Production dispatch with PSP syscall adapters replaced by host functions. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define NEXUS_RUNTIME_TEST
enum {PSP_O_RDONLY=1, PSP_O_RDWR=3,PSP_O_TRUNC=4,PSP_O_CREAT=8,PSP_O_APPEND=16};
typedef void PspGeListArgs;
typedef struct { unsigned size,startaddr,memsize; } PspSysmemPartitionInfo;
static unsigned k1=27,now=0xfffff000u;
static int irq,writer,refs,owner,patches,invalidated,probes,lowram,draws;
static int sceKernelCpuSuspendIntr(void) { assert(!irq);irq=1;return 0; }
static void sceKernelCpuResumeIntr(int state) { assert(irq && !state);irq=0; }
static unsigned sceKernelGetSystemTimeLow(void) {return now;}
static unsigned sceKernelGetSyscallRA(void) {return 0x08805558;}
static unsigned pspSdkSetK1(unsigned set) {unsigned old=k1;k1=set;return old;}
static void sceKernelDcacheWritebackInvalidateAll(void) {}
static void sceKernelIcacheInvalidateAll(void) {}
static int sceKernelQueryMemoryPartitionInfo(int part,PspSysmemPartitionInfo *p) {
    assert(part==2); p->startaddr=0x08800000u;p->memsize=0x01800000u;return 0;
}
static uintptr_t sctrlHENFindFunction(const char *a,const char *b,unsigned n) {
    assert(a && b && n);return n;
}
static void sctrlHENPatchSyscall(void *a,void *b) {assert(a && b);++patches;}
static char dst[12];
static uint32_t pcm_buf[512];
static const char file[]="disc0:/PSP_GAME/USRDIR/a.png";
static unsigned available(const void *p) {
    return p==dst ? sizeof(dst) : p==file ? sizeof(file) : p==pcm_buf ? sizeof(pcm_buf) : 0;
}
#include "../src/core/runtime.c"
static int audio_calls, ctrl_calls, shader_calls;
static int orig_audio_ch_res(int ch,int sc,int fmt) { (void)ch;(void)sc;(void)fmt; return 1; }
static int orig_audio_out_blk(int ch,int vol,void *buf) {
    (void)ch;(void)vol;(void)buf; assert(!refs); return 0;
}
static void on_audio_process(int ch,void *buf,const NexusAudioMeta *m) {
    assert(refs && !k1 && ch==1 && buf==pcm_buf && m->frames==256 && m->stereo);
    ++audio_calls;
}
static void on_ctrl_filter(unsigned *b,uint8_t *lx,uint8_t *ly,int mode) {
    (void)mode; *b ^= 1u; *lx = 200; *ly = 50; ++ctrl_calls;
}
static int on_shader_busy(void) { return 0; }
static int on_shader_apply(void *t,int s,int f,int d) { (void)t;(void)s;(void)f;(void)d; ++shader_calls; return 0; }
static int on_shader_active(void) { return 1; }
static int on_shader_release(void) { return 0; }
int hot_reload_writer(void) {return writer;}
int hot_reload_enter(void) {if (writer) return 0; refs++;return 1;}
void hot_reload_leave(void) {assert(refs);refs--;}
int ram_budget_low(void) {return lowram;}
int nexus_worker_paused(void) {return 0;}
int nexus_callback_owner(const void *p) {assert(p);return owner;}
const char *fps_unlock_get_game_id(void) {return "ULUS10041";}
static int open_file(const char *path,int flags,int mode) {
    (void)flags;(void)mode;
    if (!strcmp(path,"ef0:/a.png")) {assert(!k1);return 22;}
    assert(k1 && path==file);return 23;
}
static int read_file(int fd,void *p,unsigned n) {
    assert(k1 && fd==22 && p==dst && n==13);return -7;
}
static int redirect(const char *s,int f,char *out,unsigned n) {
    assert(!k1 && refs && !strcmp(s,file) && f==1);
    snprintf(out,n,"ef0:/a.png");return 1;
}
static int cache(int fd,void *p,unsigned n,int *result) {
    assert(!k1 && refs && fd==22 && n==2);
    memcpy(p,"Hi",2);*result=2;return 1;
}
static void closed(int fd) {if (fd==-1) invalidated++;}
static void present(void) {++draws;}
static void record(unsigned event,unsigned us,unsigned ra,unsigned arg) {
    assert(us==now && !arg);
    if (event==NX_VBLANK) assert(ra==0x08805558 && !k1 && refs);
    else assert(event==NX_PRESENT);
    probes++;
}
int main(void) {
    const NexusServices *s=nexus_ext_get_services();
    assert(s && s->version==1 && s->size==sizeof(*s) && !strcmp(s->game_id(),"ULUS10041"));
    const NexusIoCallbacks tex={.redirect=redirect,.present=present},io2={.closed=closed,.read=cache};
    assert(!user_bytes(0x887fffffu) && !user_bytes(0x0a000000) && user_bytes(0x49ffffff)==1);
    owner=1;
    assert(s->set_io(&tex)<0);
    writer=1;
    assert(!s->set_io(&tex) && patches==5);
    owner=2;
    assert(!s->set_io(&io2) && patches==5);
    owner=3;
    assert(s->set_io(&tex)<0 && !s->set_probe(record) && patches==10);
    original[OPEN]=open_file; original[READ]=read_file;
    assert(open_hook(file,1,0)==23);
    writer=0;
    assert(open_hook(file,1,0)==22 && open_hook(file,PSP_O_RDWR,0)==23);
    assert(read_hook(22,dst,2)==2 && invalidated==1 && !memcmp(dst,"Hi",2));
    assert(read_hook(22,dst,13)==-7 && !refs && k1==27);
    sample(NX_VBLANK,0);nx_runtime_present();lowram=1;nx_runtime_present();
    assert(draws==1 && probes==3);
    unsigned b=0; unsigned char x=128,y=128;
    assert(s->push_pad(~0u,256,1,100)<0 && !s->push_pad(~0u,15,222,120));
    now+=119999;
    nx_runtime_ctrl(&b,&x,&y);
    assert(b==0xF3F9 && x==15 && y==222);
    ++now;b=0;nx_runtime_ctrl(&b,&x,&y);assert(!b && !pad.life);
    writer=1;
    nx_runtime_forget(2);assert(patches==10);
    nx_runtime_forget(1);assert(patches==15);
    const NexusServicesV2 *s2=nexus_ext_get_services_v2();
    assert(s2 && s2->version==2 && s2->size==sizeof(*s2) && !strcmp(s2->game_id(),"ULUS10041"));
    const NexusAudioCallbacks acb={sizeof(acb),on_audio_process};
    const NexusShaderCallbacks scb={sizeof(scb),on_shader_busy,on_shader_apply,on_shader_active,on_shader_release};
    owner=4;
    assert(!s2->set_audio(&acb) && !s2->set_ctrl_filter(on_ctrl_filter) && !s2->set_shader(&scb));
    audio_orig[AUD_CH_RES]=orig_audio_ch_res;
    audio_orig[AUD_OUT_BLK]=orig_audio_out_blk;
    writer=0;
    assert(au_ch_res(1,256,0)==1 && !au_out_blk(1,0x8000,pcm_buf) && audio_calls==1);
    nx_runtime_ctrl_filter(&b,&x,&y,0);
    assert(ctrl_calls==1 && b==1u && x==200 && y==50);
    assert(nx_runtime_shader_active() && !nx_runtime_shader_busy() && !nx_runtime_shader_apply(NULL,512,3,1) && shader_calls==1);
    writer=1;
    nx_runtime_shutdown();
    assert(!refs && !irq && !probe && !io_on && !probe_on && !audio_on && !ctrl_filter && !shader_cb.apply);
    puts("Runtime: shared I/O, passthrough, FD invalidation, bounds, timer, TTL, v2 hooks, unload PASS");
}
