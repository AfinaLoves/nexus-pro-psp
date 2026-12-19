#pragma once
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspiofilemgr.h>
#include <systemctrl.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include "../src/core/nexus_services.h"
#include "../src/i18n/i18n.h"

enum { NX_GAME=1, NX_VSH=2, NX_BOTH=3 };
static NexusHwInfo nx_hw;
static const NexusServices *nx_runtime;
static const NexusServicesV2 *nx_runtime2;
static int (*nx_info_fn)(NexusHwInfo *);
static int (*nx_panel_fn)(const NexusPanel *);
static void (*nx_toast_fn)(const char *,const char *,unsigned);
static int nx_started;
static volatile int nx_rebooting;

static inline unsigned nx_find(const char *mod,const char *lib,unsigned nid) {
    return sctrlHENFindFunction(mod,lib,nid);
}
static inline unsigned nx_bridge(unsigned nid) {
    return nx_find("ProjectNexusCore","NexusBridge",nid);
}
static inline int nx_refresh(void) {
    NexusHwInfo next={.size=sizeof(next)};
    if (!nx_info_fn || nx_info_fn(&next)<0) return -1;
    int irq=sceKernelCpuSuspendIntr();
    nx_hw=next;
    sceKernelCpuResumeIntr(irq);
    return 0;
}
static inline const char *nx_game_id(void) {
    return nx_runtime ? nx_runtime->game_id() : "UNKNOWN";
}
static inline int nx_paused(void) { return nx_runtime && nx_runtime->paused(); }
static inline int nx_push_pad(unsigned b,int lx,int ly,unsigned ttl) {
    return nx_runtime ? nx_runtime->push_pad(b,lx,ly,ttl) : -1;
}
static inline int nx_set_io(const NexusIoCallbacks *cb) {
    return nx_runtime ? nx_runtime->set_io(cb) : -1;
}
static inline int nx_set_probe(NexusProbe cb) {
    return nx_runtime ? nx_runtime->set_probe(cb) : -1;
}
static inline int nx_set_audio(const NexusAudioCallbacks *cb) {
    return nx_runtime2 ? nx_runtime2->set_audio(cb) : -1;
}
static inline int nx_get_audio_meta(int ch,NexusAudioMeta *out) {
    return nx_runtime2 ? nx_runtime2->get_audio_meta(ch,out) : -1;
}
static inline int nx_set_ctrl_filter(NexusCtrlFilterFn cb) {
    return nx_runtime2 ? nx_runtime2->set_ctrl_filter(cb) : -1;
}
static inline int nx_set_shader(const NexusShaderCallbacks *cb) {
    return nx_runtime2 ? nx_runtime2->set_shader(cb) : -1;
}
static inline void *nx_alloc_p2(const char *name,unsigned bytes,int *uid) {
    return nx_runtime2 ? nx_runtime2->alloc_p2(name,bytes,uid) : NULL;
}
static inline void nx_free_p2(int *uid) {
    if (nx_runtime2) nx_runtime2->free_p2(uid);
}
static inline void nx_toast(const char *a,const char *b,unsigned color) {
    if (nx_toast_fn) nx_toast_fn(a,b,color);
}
static inline int nx_set_render(NexusExtRenderFn cb) {
    int (*fn)(NexusExtRenderFn) = (void *)nx_bridge(NID_NEXUS_EXT_REGISTER_RENDER);
    return fn ? fn(cb) : -1;
}
static inline int nx_is_vsh(void) {
    int (*fn)(void) = (void *)nx_bridge(NID_NEXUS_EXT_IS_VSH);
    return fn ? fn() : 0;
}
static inline int nx_stop_thread(SceUID *thid) {
    if (!thid || *thid < 0) return 0;
    if (sceKernelGetThreadId() == *thid) { *thid = -1; return 0; }
    SceUInt to = nx_rebooting ? 150000u : 1000000u;
    if (sceKernelWaitThreadEnd(*thid, &to) < 0) {
        if (!nx_rebooting) return -1;
        sceKernelTerminateDeleteThread(*thid);
    } else {
        sceKernelDeleteThread(*thid);
    }
    *thid = -1;
    return 0;
}
static int nx_connect(int mode) {
    int (*version)(void)=(void *)nx_bridge(NID_NEXUS_EXT_GET_ABI_VERSION);
    int (*vsh)(void)=(void *)nx_bridge(NID_NEXUS_EXT_IS_VSH);
    if (!version || version()!=NEXUS_BRIDGE_ABI || !vsh) return -1;
    nx_info_fn=(void *)nx_bridge(NID_NEXUS_EXT_GET_HW_INFO);
    nx_panel_fn=(void *)nx_bridge(NID_NEXUS_EXT_REGISTER_PANEL);
    nx_toast_fn=(void *)nx_bridge(NID_NEXUS_EXT_TOAST);
    if (!nx_panel_fn || !nx_toast_fn || nx_refresh()<0) return -1;
    if (!(mode & (vsh()?NX_VSH:NX_GAME)) || nx_hw.low_ram) return -1;
    const NexusServices *(*services)(void)=(void *)nx_find("ProjectNexusCore","NexusRuntime",NX_SERVICES_NID);
    nx_runtime=services ? services() : NULL;
    if (nx_runtime && (nx_runtime->size<sizeof(*nx_runtime) ||
        nx_runtime->version!=NX_SERVICES_VERSION)) nx_runtime=NULL;
    const NexusServicesV2 *(*services2)(void)=(void *)nx_find("ProjectNexusCore","NexusRuntime",NX_SERVICES_V2_NID);
    nx_runtime2=services2 ? services2() : NULL;
    if (nx_runtime2 && (nx_runtime2->size<sizeof(*nx_runtime2) ||
        nx_runtime2->version!=NX_SERVICES_V2_VERSION)) nx_runtime2=NULL;
    return 0;
}

/* The loader holds the writer side of hot_reload during start/stop.
 * Register before starting workers so a full registry cannot strand one. */
#define NX_PLUGIN(module_name,panel_name,nrows,scope) \
    PSP_MODULE_INFO(module_name, PSP_MODULE_KERNEL, 1, 0); \
    PSP_NO_CREATE_MAIN_THREAD(); \
    _Static_assert((nrows)>0 && (nrows)<=NX_PANEL_ROWS,"Invalid NexusPanel size"); \
    static const NexusPanel nx_desc={sizeof(NexusPanel),panel_name,nrows,panel_action}; \
    int module_start(SceSize size,void *args) { \
        (void)size; (void)args; \
        if (nx_connect(scope)<0 || nx_panel_fn(&nx_desc)<0) return -1; \
        int rc=plugin_start(); \
        if (rc<0) { nx_panel_fn(NULL); return rc; } \
        nx_started=1; return 0; \
    } \
    int module_stop(SceSize size,void *args) { \
        (void)size; (void)args; \
        if (!nx_started) return 0; \
        if (plugin_stop()<0 && !nx_rebooting) return -1; \
        nx_started=0; nx_panel_fn(NULL); return 0; \
    } \
    int module_reboot_before(SceSize size,void *args) { \
        nx_rebooting = 1; \
        (void)module_stop(size, args); \
        return 0; \
    }
