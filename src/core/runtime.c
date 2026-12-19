/* Kernel syscall adapters are resident in nexus_core. No syscall points
 * into unloadable plugin code. Only NexusRuntime subscribers are optional. */
#ifndef NEXUS_RUNTIME_TEST
#include <pspkernel.h>
#include <pspthreadman_kernel.h>
#include <pspsysmem_kernel.h>
#include <pspintrman_kernel.h>
#include <pspge.h>
#include <pspsdk.h>
#include <systemctrl.h>
#endif
#include <string.h>
#include "runtime.h"
#include "hot_reload.h"
#include "fps_unlock.h"
#include "ram_budget.h"
#include "pad_state.h"
#ifndef NEXUS_RUNTIME_TEST
#include "bridge_internal.h"
#include "config.h"
#endif

typedef struct { int owner; NexusIoCallbacks cb; } IoSlot;
static IoSlot io[2];
static NexusProbe probe;
static int probe_owner=-1;
static NexusPadState pad;
static unsigned limit=0x0A000000u;
static int io_on, probe_on;
static volatile unsigned missed;
static unsigned cleared;

/* v2 optional subscriber slots (all zero-cost passthrough when NULL) */
static NexusAudioCallbacks audio_cb;
static int audio_owner=-1;
static int audio_on;
static NexusAudioMeta audio_meta[9];
static unsigned audio_seq;
static NexusCtrlFilterFn ctrl_filter;
static int ctrl_owner=-1;
static NexusShaderCallbacks shader_cb;
static int shader_owner=-1;
static void lost_event(void) {
    int irq=sceKernelCpuSuspendIntr();
    ++missed;
    sceKernelCpuResumeIntr(irq);
}

enum { OPEN, CLOSE, READ, OPEN_ASYNC, CLOSE_ASYNC, GE_QUEUE, GE_SYNC, DELAY, VBLANK, CLOCK_LOW, TOTAL };
typedef int (*OpenFn)(const char *,int,int);
typedef int (*CloseFn)(int);
typedef int (*ReadFn)(int,void *,unsigned);
static void *original[TOTAL];

static int push_pad(unsigned b,int x,int y,unsigned ttl) {
    int irq=sceKernelCpuSuspendIntr();
    int rc=nx_pad_write(&pad,b,x,y,ttl,sceKernelGetSystemTimeLow());
    sceKernelCpuResumeIntr(irq);
    return rc;
}
void nx_runtime_ctrl(unsigned *b,unsigned char *x,unsigned char *y) {
    if (!pad.life) return;
    int irq=sceKernelCpuSuspendIntr();
    nx_pad_mix(&pad,b,x,y,sceKernelGetSystemTimeLow());
    sceKernelCpuResumeIntr(irq);
}

/* Never follow a caller-supplied pointer outside mapped user RAM. Other
 * legal targets, e.g. EDRAM, are handled directly by the original I/O. */
static unsigned user_bytes(unsigned addr) {
    addr &= ~0x40000000u;
    return addr>=0x08800000u && addr<limit ? limit-addr : 0;
}

#ifndef NEXUS_RUNTIME_TEST
static unsigned available(const void *p) { return user_bytes((unsigned)(uintptr_t)p); }
#endif
static void forget_fd(int fd) {
    for (int i=0;i<2;++i) if (io[i].cb.closed) io[i].cb.closed(fd);
}
static int open_hook(const char *path,int flags,int mode) {
    OpenFn fn=(OpenFn)original[OPEN];
    if (!hot_reload_enter()) { int fd=fn(path,flags,mode); lost_event(); return fd; }
    char request[224],redirect[320];
    unsigned room=available(path);
    unsigned n=0;
    while (n<room && n<sizeof(request)-1) {
        char c=path[n]; request[n++]=c;
        if (!c) break;
    }
    if (!n || request[n-1]) request[0]=0;
    int fd=-1, replaced=0;
    if (request[0] && (flags & (PSP_O_RDWR|PSP_O_TRUNC|PSP_O_CREAT|PSP_O_APPEND))==PSP_O_RDONLY) {
        unsigned k1=pspSdkSetK1(0);
        for (int i=0;i<2 && fd<0;i++) {
            if (io[i].cb.redirect && io[i].cb.redirect(request,flags,redirect,sizeof(redirect))==1) {
                redirect[sizeof(redirect)-1]=0;
                if (redirect[0] && strcmp(redirect,request)!=0) {
                    fd=fn(redirect,flags,mode);
                    replaced=fd>=0;
                }
            }
        }
        pspSdkSetK1(k1);
    }
    if (fd<0) fd=fn(path,flags,mode);
    if (fd>=0) {
        unsigned k1=pspSdkSetK1(0);
        forget_fd(fd);
        for (int i=0;i<2;i++) if (io[i].cb.opened)
            io[i].cb.opened(request,flags,fd,replaced);
        pspSdkSetK1(k1);
    }
    hot_reload_leave();
    return fd;
}
static int async_open_hook(const char *path,int flags,int mode) {
    int fd=((OpenFn)original[OPEN_ASYNC])(path,flags,mode);
    if (fd>=0 && hot_reload_enter()) {
        unsigned k1=pspSdkSetK1(0);
        forget_fd(fd);
        pspSdkSetK1(k1);
        hot_reload_leave();
    } else if (fd>=0) lost_event();
    return fd;
}
static int close_common(int fd,int idx) {
    if (hot_reload_enter()) {
        unsigned k1=pspSdkSetK1(0);
        forget_fd(fd);
        pspSdkSetK1(k1);
        hot_reload_leave();
    } else lost_event();
    return ((CloseFn)original[idx])(fd);
}
static int close_hook(int fd) { return close_common(fd,CLOSE); }
static int async_close_hook(int fd) { return close_common(fd,CLOSE_ASYNC); }
static int read_hook(int fd,void *dst,unsigned bytes) {
    int rc=0,handled=0;
    if (bytes && bytes<=available(dst) && hot_reload_enter()) {
        unsigned k1=pspSdkSetK1(0);
        unsigned epoch=missed;
        if (cleared!=epoch) { forget_fd(-1); cleared=epoch; }
        for (int i=0;i<2 && !handled;i++)
            if (io[i].cb.read) handled=io[i].cb.read(fd,dst,bytes,&rc);
        pspSdkSetK1(k1);
        hot_reload_leave();
    }
    return handled ? rc : ((ReadFn)original[READ])(fd,dst,bytes);
}

/* Display already owns a reader reference. */
void nx_runtime_present(void) {
    if (io_on && !ram_budget_low())
        for (int i=0;i<2;i++) if (io[i].cb.present) io[i].cb.present();
    if (probe) probe(NX_PRESENT,sceKernelGetSystemTimeLow(),0,0);
}

static void sample(unsigned kind,unsigned arg) {
    if (!hot_reload_enter()) return;
    if (probe) {
        unsigned k1=pspSdkSetK1(0);
        unsigned ra=kind>=NX_DELAY ? sceKernelGetSyscallRA() : 0;
        probe(kind,sceKernelGetSystemTimeLow(),ra,arg);
        pspSdkSetK1(k1);
    }
    hot_reload_leave();
}
static int queue_hook(const void *list,void *stall,int id,PspGeListArgs *arg) {
    int r=((int (*)(const void *,void *,int,PspGeListArgs *))original[GE_QUEUE])(list,stall,id,arg);
    if (r>=0) sample(NX_GE_START,(unsigned)r);
    return r;
}
static int sync_hook(int mode) {
    int r=((int (*)(int))original[GE_SYNC])(mode);
    if (!r) sample(NX_GE_DONE,0);
    return r;
}
static int delay_hook(unsigned us) {
    if (us<=20000u) sample(NX_DELAY,us);
    return ((int (*)(unsigned))original[DELAY])(us);
}
static int vblank_hook(void) {
    sample(NX_VBLANK,0);
    return ((int (*)(void))original[VBLANK])();
}
static unsigned time_hook(void) {
    sample(NX_CLOCK,0);
    return ((unsigned (*)(void))original[CLOCK_LOW])();
}
typedef struct { const char *mod,*lib; unsigned nid; void *gate; } Binding;
#define IO(n,f) {"sceIOFileManager","IoFileMgrForUser",n,f}
static const Binding bindings[TOTAL]={
    IO(0x109F50BC,open_hook),IO(0x810C4BC3,close_hook),IO(0x6A638D83,read_hook),
    IO(0x89AA9906,async_open_hook),IO(0xFF5940B6,async_close_hook),
    {"sceGE_Manager","sceGe_user",0xAB49E76A,queue_hook},
    {"sceGE_Manager","sceGe_user",0xB287BD61,sync_hook},
    {"sceThreadManager","ThreadManForUser",0xCEADEB47,delay_hook},
    {"sceDisplay_Service","sceDisplay",0x984C27E7,vblank_hook},
    {"sceThreadManager","ThreadManForUser",0x369ED59D,time_hook}
};
static int bind_range(int start,int end,int enable) {
    if (enable) {
        for (int i=start;i<end;i++) {
            const Binding *b=&bindings[i];
            original[i]=(void *)(uintptr_t)sctrlHENFindFunction(b->mod,b->lib,b->nid);
            if (!original[i]) return -1;
        }
    }
    for (int i=start;i<end;i++) {
        void *fn=original[i], *gate=bindings[i].gate;
        if (enable) sctrlHENPatchSyscall(fn,gate);
        else sctrlHENPatchSyscall(gate,fn);
    }
    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    return 0;
}
enum {
    AUD_CH_RES, AUD_CH_REL, AUD_CH_LEN, AUD_CH_CFG,
    AUD_O2_RES, AUD_O2_LEN, AUD_O2_REL,
    AUD_SRC_RES, AUD_SRC_REL,
    AUD_OUT_BLK, AUD_OUT_PAN_BLK, AUD_O2_OUT, AUD_SRC_OUT,
    AUD_OUT, AUD_OUT_PAN, AUD_CH_VOL, AUD_TOTAL
};
static void *audio_orig[AUD_TOTAL];
static unsigned char audio_patched[AUD_TOTAL];
static unsigned audio_cfg_depth, audio_cfg_collision;
static volatile int game_vol_pct = 100;
static int vol_hook_on;
static int vol_hook_blocked;
static int ch_saved_vol[9][2]; /* Remembered channel L/R volume when game passes -1 */
static unsigned char ch_scaled[9];

static inline int scale_vol_ch(int ch, int side, int v) {
    int p = game_vol_pct;
    int idx = (ch >= 0 && ch < 9) ? ch : 8;
    if (v >= 0) {
        ch_saved_vol[idx][side] = v;
    }
    if (p == 0) {
        ch_scaled[idx] = 1;
        return 0; /* Hard mute even when game passes -1 ("keep current vol") */
    }
    if (p >= 100) {
        if (v < 0 && vol_hook_on && ch_scaled[idx]) {
            int base = ch_saved_vol[idx][side];
            return base > 0 ? base : 0x8000;
        }
        ch_scaled[idx] = 0;
        return v;
    }
    ch_scaled[idx] = 1;
    int base = (v >= 0) ? v : (ch_saved_vol[idx][side] > 0 ? ch_saved_vol[idx][side] : 0x8000);
    return (base * p) / 100;
}

static inline int scale_vol(int v) {
    return scale_vol_ch(8, 0, v);
}

static void refresh_user_limit(void) {
    PspSysmemPartitionInfo info={.size=sizeof(info)};
    if (sceKernelQueryMemoryPartitionInfo(2,&info)>=0 &&
        info.startaddr==0x08800000u && info.memsize<=0x03800000u)
        limit=info.startaddr+info.memsize;
}
static void audio_cfg_begin(void) {
    int irq=sceKernelCpuSuspendIntr();
    if (audio_cfg_depth++) audio_cfg_collision=1;
    sceKernelCpuResumeIntr(irq);
}
static void audio_cfg_end(int rc,unsigned ch,int frames,int stereo,int reserve) {
    int irq=sceKernelCpuSuspendIntr();
    if (audio_cfg_collision) {
        if (audio_cfg_depth==1) {
            for (int i=0;i<9;++i) memset(&audio_meta[i],0,sizeof(audio_meta[i]));
            audio_cfg_collision=0;
        }
    } else if (rc>=0 && ch<9u) {
        NexusAudioMeta *m=&audio_meta[ch];
        if (reserve || m->frames) {
            if (frames>=0) m->frames=(uint16_t)frames;
            if (stereo>=0) m->stereo=(uint8_t)stereo;
            m->active=m->frames>0;
            m->reset_seq=++audio_seq;
        }
    }
    --audio_cfg_depth;
    sceKernelCpuResumeIntr(irq);
}
static void audio_process_call(int ch,void *buf) {
    if ((unsigned)ch>=9u || !buf || ((uintptr_t)buf & 3u) || !hot_reload_enter()) return;
    int irq=sceKernelCpuSuspendIntr();
    NexusAudioMeta m=audio_meta[ch];
    void (*fn)(int,void *,const NexusAudioMeta *)=audio_cb.process;
    int busy=audio_cfg_depth!=0;
    sceKernelCpuResumeIntr(irq);
    if (fn && !busy && m.stereo && m.frames && m.frames<=2048u && available(buf)>=4u*m.frames) {
        unsigned k1=pspSdkSetK1(0);
        fn(ch,buf,&m);
        pspSdkSetK1(k1);
    }
    hot_reload_leave();
}
static int au_ch_res(int ch,int sc,int fmt) {
    int (*fn)(int,int,int)=audio_orig[AUD_CH_RES];
    audio_cfg_begin();
    int r=fn?fn(ch,sc,fmt):-1;
    audio_cfg_end(r,(unsigned)r,sc,fmt==0,1);
    return r;
}
static int au_ch_rel(int ch) {
    int (*fn)(int)=audio_orig[AUD_CH_REL];
    audio_cfg_begin();
    int r=fn?fn(ch):-1;
    audio_cfg_end(r,(unsigned)ch,0,0,0);
    return r;
}
static int au_ch_len(int ch,int sc) {
    int (*fn)(int,int)=audio_orig[AUD_CH_LEN];
    audio_cfg_begin();
    int r=fn?fn(ch,sc):-1;
    audio_cfg_end(r,(unsigned)ch,sc,-1,0);
    return r;
}
static int au_ch_cfg(int ch,int fmt) {
    int (*fn)(int,int)=audio_orig[AUD_CH_CFG];
    audio_cfg_begin();
    int r=fn?fn(ch,fmt):-1;
    audio_cfg_end(r,(unsigned)ch,-1,fmt==0,0);
    return r;
}
static int au_o2_res(int sc) {
    int (*fn)(int)=audio_orig[AUD_O2_RES];
    audio_cfg_begin();
    int r=fn?fn(sc):-1;
    audio_cfg_end(r,8,sc,1,1);
    return r;
}
static int au_o2_len(int sc) {
    int (*fn)(int)=audio_orig[AUD_O2_LEN];
    audio_cfg_begin();
    int r=fn?fn(sc):-1;
    audio_cfg_end(r,8,sc,-1,0);
    return r;
}
static int au_o2_rel(void) {
    int (*fn)(void)=audio_orig[AUD_O2_REL];
    audio_cfg_begin();
    int r=fn?fn():-1;
    audio_cfg_end(r,8,0,0,0);
    return r;
}
static int au_src_res(int sc,int freq,int chs) {
    int (*fn)(int,int,int)=audio_orig[AUD_SRC_RES];
    audio_cfg_begin();
    int r=fn?fn(sc,freq,chs):-1;
    audio_cfg_end(r,8,sc,chs==2,1);
    return r;
}
static int au_src_rel(void) {
    int (*fn)(void)=audio_orig[AUD_SRC_REL];
    audio_cfg_begin();
    int r=fn?fn():-1;
    audio_cfg_end(r,8,0,0,0);
    return r;
}
static int au_out_blk(int ch,int vol,void *buf) {
    int (*fn)(int,int,void *)=audio_orig[AUD_OUT_BLK];
    if (audio_on && ch>=0 && ch<8) audio_process_call(ch,buf);
    return fn?fn(ch,scale_vol_ch(ch,0,vol),buf):-1;
}
static int au_out_pan_blk(int ch,int lv,int rv,void *buf) {
    int (*fn)(int,int,int,void *)=audio_orig[AUD_OUT_PAN_BLK];
    if (audio_on && ch>=0 && ch<8) audio_process_call(ch,buf);
    return fn?fn(ch,scale_vol_ch(ch,0,lv),scale_vol_ch(ch,1,rv),buf):-1;
}
static int au_o2_out(int vol,void *buf) {
    int (*fn)(int,void *)=audio_orig[AUD_O2_OUT];
    if (audio_on) audio_process_call(8,buf);
    return fn?fn(scale_vol(vol),buf):-1;
}
static int au_src_out(int vol,void *buf) {
    int (*fn)(int,void *)=audio_orig[AUD_SRC_OUT];
    if (audio_on) audio_process_call(8,buf);
    return fn?fn(scale_vol(vol),buf):-1;
}
static int au_out(int ch,int vol,void *buf) {
    int (*fn)(int,int,void *)=audio_orig[AUD_OUT];
    if (audio_on && ch>=0 && ch<8) audio_process_call(ch,buf);
    return fn?fn(ch,scale_vol_ch(ch,0,vol),buf):-1;
}
static int au_out_pan(int ch,int lv,int rv,void *buf) {
    int (*fn)(int,int,int,void *)=audio_orig[AUD_OUT_PAN];
    if (audio_on && ch>=0 && ch<8) audio_process_call(ch,buf);
    return fn?fn(ch,scale_vol_ch(ch,0,lv),scale_vol_ch(ch,1,rv),buf):-1;
}
static int au_ch_vol(int ch,int lv,int rv) {
    int (*fn)(int,int,int)=audio_orig[AUD_CH_VOL];
    return fn?fn(ch,scale_vol_ch(ch,0,lv),scale_vol_ch(ch,1,rv)):-1;
}
static const struct { unsigned nid; void *gate; } audio_bindings[AUD_TOTAL]={
    {0x5EC81C55u,au_ch_res},{0x6FC46853u,au_ch_rel},{0xCB2E439Eu,au_ch_len},{0x95FD0C2Du,au_ch_cfg},
    {0x01562BA3u,au_o2_res},{0x63F2889Cu,au_o2_len},{0x43196845u,au_o2_rel},
    {0x38553111u,au_src_res},{0x5C37C0AEu,au_src_rel},
    {0x136CAF51u,au_out_blk},{0x13F592BCu,au_out_pan_blk},
    {0x2D53F36Eu,au_o2_out},{0xE0727056u,au_src_out},
    {0x8C1009B2u,au_out},{0xE2D56B2Du,au_out_pan},{0xB7E1D8E7u,au_ch_vol}
};
static int bind_audio_range(int start,int end,int enable) {
    if (enable) {
        int out_ok=0, conflict=0;
        for (int i=start;i<end;i++) {
            if (audio_orig[i]) {
                if (i>=AUD_OUT_BLK && audio_patched[i]) out_ok=1;
                continue;
            }
            uintptr_t a=sctrlHENFindFunction("sceAudio_Driver","sceAudio",audio_bindings[i].nid);
            if (!a) a=sctrlHENFindFunction("sceAudio","sceAudio",audio_bindings[i].nid);
            if (!a) continue;
            /* Deduplicate aliases (e.g. AUD_O2_OUT == AUD_SRC_OUT on 6.60):
             * never patch the same original export address twice. */
            int dup=0;
            for (int j=0;j<AUD_TOTAL;j++) {
                if (audio_orig[j]==(void *)a && audio_patched[j]) {
                    dup=1;
                    break;
                }
            }
            if (dup) {
                if (i>=AUD_OUT_BLK) out_ok=1;
                continue;
            }
#ifndef NEXUS_RUNTIME_TEST
            if (sceKernelQuerySystemCall((void *)a) < 0) {
                conflict=1;
                continue;
            }
#endif
            audio_orig[i]=(void *)a;
            audio_patched[i]=1;
            sctrlHENPatchSyscall((void *)a,audio_bindings[i].gate);
            if (i>=AUD_OUT_BLK) out_ok=1;
        }
        if (end>AUD_OUT_BLK && !out_ok) {
            if (conflict) vol_hook_blocked=1;
            return -1;
        }
        vol_hook_blocked=0;
    } else {
        for (int i=start;i<end;i++) {
            void *fn=audio_orig[i], *gate=audio_bindings[i].gate;
            if (!fn) continue;
            if (audio_patched[i]) {
                sctrlHENPatchSyscall(gate,fn);
                audio_patched[i]=0;
            }
            audio_orig[i]=NULL;
        }
    }
    sceKernelDcacheWritebackInvalidateAll();
    sceKernelIcacheInvalidateAll();
    return 0;
}
static int bind_audio(int enable) {
    return bind_audio_range(0,AUD_TOTAL,enable);
}

static void detach(int uid,int remove_io,int remove_probe,int remove_v2) {
    if (remove_io) {
        for (int i=0;i<2;i++) if (io[i].owner==uid) memset(&io[i],0,sizeof(io[i]));
        if (io_on && !io[0].owner && !io[1].owner) {
            io_on=0;
            bind_range(OPEN,GE_QUEUE,0);
        }
    }
    if (remove_probe && probe && probe_owner==uid) {
        probe=NULL;
        probe_owner=-1;
        if (probe_on) bind_range(GE_QUEUE,TOTAL,0);
        probe_on=0;
    }
    if (remove_v2) {
        if (audio_owner==uid) {
            memset(&audio_cb,0,sizeof(audio_cb));
            audio_owner=-1;
            if (audio_on) {
                bind_audio_range(0,vol_hook_on ? AUD_OUT_BLK : AUD_TOTAL,0);
                audio_on=0;
            }
        }
        if (ctrl_owner==uid) { ctrl_filter=NULL; ctrl_owner=-1; }
        if (shader_owner==uid) { memset(&shader_cb,0,sizeof(shader_cb)); shader_owner=-1; }
    }
}
static __attribute__((noinline)) int set_io(const NexusIoCallbacks *cb) {
    int owner=nexus_callback_owner(__builtin_return_address(0));
    if (owner<=0 || !hot_reload_writer()) return -1;
    if (!cb) { detach(owner,1,0,0); return 0; }
#define CHECK(field) if (cb->field && nexus_callback_owner((const void *)cb->field)!=owner) return -1
    CHECK(redirect); CHECK(opened); CHECK(read); CHECK(closed); CHECK(present);
#undef CHECK
    int slot=-1;
    for (int i=0;i<2;++i) {
        if (io[i].owner==owner) { slot=i; break; }
        if (!io[i].owner) slot=i;
    }
    if (slot<0) return -1;
    if (!io_on) {
        refresh_user_limit();
        if (bind_range(OPEN,GE_QUEUE,1)<0) return -1;
        io_on=1;
    }
    io[slot]=(IoSlot){owner,*cb};
    return 0;
}
static __attribute__((noinline)) int set_probe(NexusProbe cb) {
    int owner=nexus_callback_owner(__builtin_return_address(0));
    if (owner<=0 || !hot_reload_writer()) return -1;
    if (!cb) { detach(owner,0,1,0); return 0; }
    if (probe || nexus_callback_owner((const void *)cb)!=owner) return -1;
    if (bind_range(GE_QUEUE,TOTAL,1)<0) return -1;
    probe_on=1; probe_owner=owner; probe=cb;
    return 0;
}
static __attribute__((noinline)) int set_audio(const NexusAudioCallbacks *cb) {
    int owner=nexus_callback_owner(__builtin_return_address(0));
    if (owner<=0 || !hot_reload_writer()) return -1;
    if (!cb) {
        if (audio_owner==owner) detach(owner,0,0,1);
        return 0;
    }
    if (cb->size<sizeof(*cb) || !cb->process ||
        nexus_callback_owner((const void *)cb->process)!=owner) return -1;
    if (audio_owner>=0 && audio_owner!=owner) return -1;
    if (!audio_on) {
        refresh_user_limit();
        if (bind_audio(1)<0) return -1;
        audio_on=1;
    }
    audio_cb=*cb;
    audio_owner=owner;
    return 0;
}
static int get_audio_meta(int ch,NexusAudioMeta *out) {
    if ((unsigned)ch>=9u || !out) return -1;
    int irq=sceKernelCpuSuspendIntr();
    *out=audio_meta[ch];
    sceKernelCpuResumeIntr(irq);
    return 0;
}
static __attribute__((noinline)) int set_ctrl_filter(NexusCtrlFilterFn cb) {
    int owner=nexus_callback_owner(__builtin_return_address(0));
    if (owner<=0 || !hot_reload_writer()) return -1;
    if (!cb) {
        if (ctrl_owner==owner) detach(owner,0,0,1);
        return 0;
    }
    if ((ctrl_owner>=0 && ctrl_owner!=owner) ||
        nexus_callback_owner((const void *)cb)!=owner) return -1;
    ctrl_filter=cb;
    ctrl_owner=owner;
    return 0;
}
static __attribute__((noinline)) int set_shader(const NexusShaderCallbacks *cb) {
    int owner=nexus_callback_owner(__builtin_return_address(0));
    if (owner<=0 || !hot_reload_writer()) return -1;
    if (!cb) {
        if (shader_owner==owner) {
            memset(&shader_cb,0,sizeof(shader_cb));
            shader_owner=-1;
        }
        return 0;
    }
    if (cb->size<sizeof(*cb) || (shader_owner>=0 && shader_owner!=owner)) return -1;
#define CHECK_SH(field) if (cb->field && nexus_callback_owner((const void *)cb->field)!=owner) return -1
    CHECK_SH(is_busy); CHECK_SH(apply); CHECK_SH(is_active); CHECK_SH(release_ge);
#undef CHECK_SH
    shader_cb=*cb;
    shader_owner=owner;
    return 0;
}
void nx_runtime_ctrl_filter(unsigned *buttons,unsigned char *lx,unsigned char *ly,int vsh_or_paused) {
    NexusCtrlFilterFn fn=ctrl_filter;
    if (fn) fn(buttons,lx,ly,vsh_or_paused);
}
int nx_runtime_shader_busy(void) {
    return shader_cb.is_busy ? shader_cb.is_busy() : 0;
}
int nx_runtime_shader_active(void) {
    return shader_cb.is_active ? shader_cb.is_active() : 0;
}
int nx_runtime_shader_apply(void *topaddr,int stride,int format,int draw) {
    return shader_cb.apply ? shader_cb.apply(topaddr,stride,format,draw) : 0;
}
int nx_runtime_shader_release_ge(void) {
    return shader_cb.release_ge ? shader_cb.release_ge() : 0;
}
void nx_runtime_init_game_audio(void) {
#ifndef NEXUS_RUNTIME_TEST
    if (vol_hook_on || nexus_ext_is_vsh()) return;
    u32 k1 = pspSdkSetK1(0);
    if (bind_audio_range(0, AUD_TOTAL, 1) == 0) {
        vol_hook_on = 1;
    }
    pspSdkSetK1(k1);
#endif
}
int nx_runtime_audio_hooked(void) {
    if (vol_hook_on) return 1;
    return vol_hook_blocked ? -1 : 0;
}
void nx_runtime_set_game_vol(int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    game_vol_pct = pct;
#ifndef NEXUS_RUNTIME_TEST
    if (pct < 100 && !vol_hook_on && !nexus_ext_is_vsh()) {
        nx_runtime_init_game_audio();
    }
#endif
}
int nx_runtime_get_game_vol(void) { return game_vol_pct; }
static void *rt_alloc_p2(const char *name,unsigned bytes,int *uid) {
#ifndef NEXUS_RUNTIME_TEST
    return ram_budget_alloc(2,name,bytes,uid);
#else
    (void)name; (void)bytes; (void)uid; return NULL;
#endif
}
static void rt_free_p2(int *uid) {
#ifndef NEXUS_RUNTIME_TEST
    ram_budget_release(uid);
#else
    if (uid) *uid=-1;
#endif
}
static int rt_get_lang(void) {
#ifndef NEXUS_RUNTIME_TEST
    return nexus_config_get()->lang;
#else
    return 0;
#endif
}
static const char *rt_get_storage(void) {
#ifndef NEXUS_RUNTIME_TEST
    return nexus_storage();
#else
    return "ms0:";
#endif
}
void nx_runtime_forget(int owner) { detach(owner,1,1,1); }
void nx_runtime_shutdown(void) {
    game_vol_pct = 100;
    nx_runtime_forget(io[0].owner); nx_runtime_forget(io[1].owner);
    nx_runtime_forget(probe_owner);
    nx_runtime_forget(audio_owner);
    if (vol_hook_on) {
        bind_audio_range(AUD_OUT_BLK, AUD_TOTAL, 0);
        vol_hook_on = 0;
    }
    vol_hook_blocked = 0;
    nx_runtime_forget(ctrl_owner);
    nx_runtime_forget(shader_owner);
    push_pad(0,128,128,0);
}
const NexusServices *nexus_ext_get_services(void) {
    static const NexusServices s={sizeof(s),NX_SERVICES_VERSION,
        fps_unlock_get_game_id,nexus_worker_paused,push_pad,set_io,set_probe};
    return &s;
}
const NexusServicesV2 *nexus_ext_get_services_v2(void) {
    static const NexusServicesV2 s={sizeof(s),NX_SERVICES_V2_VERSION,
        fps_unlock_get_game_id,nexus_worker_paused,push_pad,set_io,set_probe,
        set_audio,get_audio_meta,set_ctrl_filter,set_shader,
        rt_alloc_p2,rt_free_p2,rt_get_lang,rt_get_storage};
    return &s;
}
