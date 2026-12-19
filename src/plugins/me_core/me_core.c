#include "me_core.h"
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspsysevent.h>
#include <pspinit.h>
#include <systemctrl.h>
#include <string.h>
#define HW(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern unsigned char nexus_me_boot[], nexus_me_boot_end[], me_image_start[], me_image_end[];
static MeMailbox mailbox;
static MeStatus status;
static uint32_t boot_saved[0x620/4];
static volatile int owned, busy_job, suspended, fault;
static int available, registered, initialized;
static int (*reset_on)(void), (*reset_off)(void), (*clock_on)(void), (*clock_off)(void);
static int (*register_event)(PspSysEventHandler *), (*unregister_event)(PspSysEventHandler *);
static volatile MeMailbox *mb(void) { return (volatile MeMailbox *)ME_UNCACHED(&mailbox); }
int me_core_cfw_available(void) {
    return sceKernelFindModuleByName("SystemControl") || sceKernelFindModuleByName("sceSystemControl") ||
        sceKernelFindModuleByName("PRO_SystemControl") || sceKernelFindModuleByName("ME_SystemControl") ||
        sceKernelFindModuleByName("ARK_SystemControl");
}
static uintptr_t resolve(const char *mod, const char *lib, uint32_t nid, uint32_t old) {
    uintptr_t p=sctrlHENFindFunction(mod,lib,nid);
    if (!p && old) p=sctrlHENFindFunction(mod,lib,old);
    if (!p) p=sctrlHENFindFunction(lib,lib,nid);
    if (!p && old) p=sctrlHENFindFunction(lib,lib,old);
    return p;
}
static int media_busy(void) {
    static const char *const names[]={"sceMpeg", "sceMpeg_library", "sceAudiocodec", "sceAtrac3plus",
        "sceMp3", "sceAvcodec", "sceVideocodec", "NexusCalibrator", "NexusCalibration", "sceMeCodecWrapper"};
    unsigned i;
    for(i=0;i<sizeof(names)/sizeof(names[0]);++i)
        if (me_policy_is_owner(names[i]) && sceKernelFindModuleByName(names[i])) return 1;
    return 0;
}
static int force_allowed(void) {
    /* MS2 (0x141): standalone PSP PBP, excluding UMD/ISO and NPDRM apitypes. */
    if(status.mode!=ME_MODE_FORCE) return 0;
    return sceKernelFindModuleByName("sceVsh_Module") || sceKernelInitApitype()==0x141;
}
static void stop_locked(MeState state) {
    if (owned) {
        unsigned i;
        reset_on(); /* Stop all shared writes BEFORE the caller falls back to CPU. */
        __asm__ volatile("sync" ::: "memory");
        status.jobs_done=mb()->jobs_done; status.heartbeat=mb()->heartbeat;
        for(i=0;i<sizeof(boot_saved)/4;++i) HW(0xBFC00000U+4*i)=boot_saved[i];
        __asm__ volatile("sync" ::: "memory");
        clock_off();
        owned=0;
    }
    status.state=state;
}
static void start_locked(void) {
    unsigned i;
    volatile MeMailbox *m=mb();
    /* A standalone reset-vector worker cannot restore Sony's live eDRAM image.
       Never steal a running firmware, even under FORCE. A codec wrapper which
       subsequently starts owns the reset/firmware boot sequence itself. */
    if (sceKernelFindModuleByName("sceMeCodecWrapper") ||
            (status.mode!=ME_MODE_FORCE && !(HW(0xBC10004CU)&4U))) {
        status.state=ME_STATE_YIELDED_GAME;
        return;
    }
    reset_on(); clock_on(); HW(0xBC100050U)|=7U;
    for(i=0;i<sizeof(boot_saved)/4;++i) boot_saved[i]=HW(0xBFC00000U+4*i);
    memset(&mailbox,0,sizeof(mailbox));
    sceKernelDcacheWritebackInvalidateRange(&mailbox,sizeof(mailbox));
    m->jobs_done=status.jobs_done; m->heartbeat=status.heartbeat;
    for(i=0;i<(unsigned)(nexus_me_boot_end-nexus_me_boot);++i)
        *(volatile unsigned char *)(0xBFC00000U+i)=nexus_me_boot[i];
    HW(0xBFC00600U)=ME_IMAGE_BASE;
    HW(0xBFC00604U)=ME_STACK_TOP;
    HW(0xBFC00608U)=ME_UNCACHED(&mailbox);
    HW(0xBFC0060CU)=ME_UNCACHED(me_image_start);
    HW(0xBFC00610U)=(uint32_t)(me_image_end-me_image_start);
    sceKernelDcacheWritebackInvalidateAll(); sceKernelIcacheInvalidateAll();
    __asm__ volatile("sync" ::: "memory");
    owned=1; reset_off();
    status.state=ME_STATE_ACTIVE;
}
static int event_cb(int id,char *name,void *param,int *result) {
    int irq;
    (void)name;(void)param;(void)result;
    if (!available) return 0;
    irq=sceKernelCpuSuspendIntr();
    if(id==0x101 || id==0x00400000) suspended=0; /* restart on worker, not event stack */
    else if(id>=0x100 && id<=0x402) { suspended=1; stop_locked(ME_STATE_SUSPENDED); }
    sceKernelCpuResumeIntr(irq);
    return 0;
}
static PspSysEventHandler event_handler={sizeof(PspSysEventHandler),"NexusME",0x00FFFF00,event_cb,0,0,NULL,{0}};
int me_core_init(MeMode mode) {
    u32 k1;
    initialized=1; status.mode=mode; status.state=ME_STATE_UNAVAILABLE;
    if (!me_core_cfw_available()) return ME_ERR_UNAVAILABLE;
    k1=pspSdkSetK1(0);
    reset_on=(void *)resolve("sceLowIO_Driver","sceSysreg_driver",0x457FEBA9,0xDE59DACB);
    reset_off=(void *)resolve("sceLowIO_Driver","sceSysreg_driver",0x48F1C4AD,0x2DB0EB28);
    clock_on=(void *)resolve("sceLowIO_Driver","sceSysreg_driver",0x38527743,0x44F6CDA7);
    clock_off=(void *)resolve("sceLowIO_Driver","sceSysreg_driver",0xC4C21CAB,0x158AD4FC);
    register_event=(void *)resolve("sceSystemMemoryManager","sceSysEventForKernel",0xCD9E4BB5,0);
    unregister_event=(void *)resolve("sceSystemMemoryManager","sceSysEventForKernel",0xD7D3FDCD,0);
    if(reset_on && reset_off && clock_on && clock_off && register_event && unregister_event)
        registered=register_event(&event_handler)>=0;
    available=registered;
    pspSdkSetK1(k1);
    me_core_poll();
    return available ? ME_OK : ME_ERR_UNAVAILABLE;
}
void me_core_set_mode(MeMode mode) {
    int irq=sceKernelCpuSuspendIntr();
    if(mode<ME_MODE_OFF || mode>ME_MODE_FORCE) mode=ME_MODE_AUTO_SAFE;
    if(status.mode!=mode) fault=0;
    status.mode=mode;
    /* Hardware start is deferred to worker. OFF takes effect immediately. */
    if(mode==ME_MODE_OFF && available) stop_locked(ME_STATE_OFF);
    sceKernelCpuResumeIntr(irq);
}
void me_core_poll(void) {
    MeState target;
    int irq;
    u32 k1;
    if (!initialized || !available) return;
    k1=pspSdkSetK1(0);
    target=me_policy_target(status.mode,available,suspended,fault,media_busy(),force_allowed());
    if(sceKernelFindModuleByName("sceMeCodecWrapper") && target==ME_STATE_ACTIVE)
        target=ME_STATE_YIELDED_GAME;
    irq=sceKernelCpuSuspendIntr();
    if(!available || !initialized) {
        sceKernelCpuResumeIntr(irq); pspSdkSetK1(k1); return;
    }
    if(target!=ME_STATE_ACTIVE) stop_locked(target);
    else if(!owned && !busy_job) start_locked();
    sceKernelCpuResumeIntr(irq);
    if(owned && !busy_job) (void)me_core_submit_job(ME_JOB_PING,NULL,ME_AUDIO_TIMEOUT_US);
    pspSdkSetK1(k1);
}
int me_core_submit_job(unsigned command,void *payload,unsigned timeout_us) {
    int irq, result;
    uint32_t seq, start;
    volatile MeMailbox *m;
    if(!available || !owned) return ME_ERR_UNAVAILABLE;
    if(command!=ME_JOB_PING && command!=ME_JOB_AUDIO_DSP) return ME_ERR_JOB;
    /* Guard on every submission, not only the 16ms maintenance tick. */
    if(sceKernelFindModuleByName("sceMeCodecWrapper") ||
            (status.mode==ME_MODE_AUTO_SAFE && media_busy())) {
        irq=sceKernelCpuSuspendIntr(); stop_locked(ME_STATE_YIELDED_GAME);
        sceKernelCpuResumeIntr(irq); return ME_ERR_BUSY;
    }
    irq=sceKernelCpuSuspendIntr();
    if(busy_job || !owned || suspended) { sceKernelCpuResumeIntr(irq); return ME_ERR_BUSY; }
    busy_job=1; m=mb(); seq=m->sequence+1U; if(!seq) seq=1;
    m->payload=payload?(uint32_t)ME_UNCACHED(payload):0;
    m->command=command;
    __asm__ volatile("sync" ::: "memory"); m->sequence=seq;
    sceKernelCpuResumeIntr(irq);
    if(!timeout_us || timeout_us>ME_AUDIO_TIMEOUT_US) timeout_us=ME_AUDIO_TIMEOUT_US;
    start=sceKernelGetSystemTimeLow(); result=ME_ERR_TIMEOUT;
    while(owned && !suspended) {
        if(me_mailbox_complete(m,seq)) { __asm__ volatile("sync" ::: "memory"); result=m->result; break; }
        if(me_deadline_expired(start,sceKernelGetSystemTimeLow(),timeout_us)) break;
    }
    irq=sceKernelCpuSuspendIntr();
    if(result==ME_ERR_TIMEOUT && !owned) result=ME_ERR_BUSY;
    if(result==ME_ERR_TIMEOUT) { ++status.timeouts; fault=1; stop_locked(ME_STATE_FAULT); }
    busy_job=0;
    sceKernelCpuResumeIntr(irq);
    return result;
}
void me_core_get_status(MeStatus *out) {
    int irq=sceKernelCpuSuspendIntr();
    *out=status;
    if(owned) { out->jobs_done=mb()->jobs_done; out->heartbeat=mb()->heartbeat; }
    sceKernelCpuResumeIntr(irq);
}
void me_core_shutdown(void) {
    int irq;
    u32 k1=pspSdkSetK1(0);
    irq=sceKernelCpuSuspendIntr();
    if(available) stop_locked(ME_STATE_OFF);
    available=0; initialized=0;
    sceKernelCpuResumeIntr(irq);
    if(registered) { unregister_event(&event_handler); registered=0; }
    pspSdkSetK1(k1);
}
