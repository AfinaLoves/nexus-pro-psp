#include "hot_reload.h"
#include <stdint.h>
#include <stddef.h>
#ifndef NEXUS_RELOAD_TEST
#include "bridge_internal.h"
#include "ram_budget.h"
#include "i18n/i18n.h"
#include "fps_unlock.h"
#include <pspkerror.h>
#include "../../core/config.h"
#include "../../ui/hud.h"
#include "../auto_tuner/auto_tuner.h"
#include "../graphs/graphs.h"
#include "../playtime/playtime.h"
#include <pspkernel.h>
#include <pspsdk.h>
#include <psploadexec_kernel.h>
#include <pspiofilemgr.h>
#include <string.h>
#include <systemctrl.h>

#endif

/* Allegrex is single-core. Testing the gate and acquiring a reference
 * must be one atomic operation. Never sleep or run a callback with IRQs off. */
static volatile unsigned s_refs;
static volatile int s_closed;
#ifndef NEXUS_RELOAD_TEST
static volatile SceUID s_writer_thid = -1;
#endif

int hot_reload_writer(void) { return s_closed && !s_refs; }

int hot_reload_enter(void) {
    int irq = sceKernelCpuSuspendIntr();
    int ok = !s_closed;
    if (ok) ++s_refs;
    sceKernelCpuResumeIntr(irq);
    return ok;
}

void hot_reload_leave(void) {
    int irq = sceKernelCpuSuspendIntr();
    --s_refs;
    sceKernelCpuResumeIntr(irq);
}

void hot_reload_end(void) {
    int irq = sceKernelCpuSuspendIntr();
#ifndef NEXUS_RELOAD_TEST
    s_writer_thid = -1;
#endif
    s_closed = 0;
    sceKernelCpuResumeIntr(irq);
}

int hot_reload_begin(void) {
#ifndef NEXUS_RELOAD_TEST
    SceUID me = sceKernelGetThreadId();
#endif
    int irq = sceKernelCpuSuspendIntr();
    int busy = s_closed;
#ifndef NEXUS_RELOAD_TEST
    if (!busy && s_writer_thid == me) busy = 1;
    if (!busy) s_writer_thid = me;
#endif
    s_closed = 1;
    sceKernelCpuResumeIntr(irq);
    if (busy) return -3;
    uint32_t start = sceKernelGetSystemTimeLow();
    for (;;) {
        irq = sceKernelCpuSuspendIntr();
        unsigned n = s_refs;
        sceKernelCpuResumeIntr(irq);
        if (!n) return 0;
        if ((uint32_t)(sceKernelGetSystemTimeLow() - start) >= 500000u) {
            hot_reload_end();
            return -4; /* frozen reader: preserve previous registrations */
        }
        sceKernelDelayThread(1000);
    }
}

/* Keep stopped images tracked if UnloadModule fails. A retry must not call
 * module_stop twice. A failed stop never authorizes unloading live code. */
int hot_reload_stop(int *uid, int *stopped) {
    if (!s_closed || s_refs) return -3;
    if (*uid < 0) return 0;
    uint32_t k1 = pspSdkSetK1(0);
    int status = 0, rc = 0;
    if (!*stopped) {
        rc = sceKernelStopModule(*uid, 0, NULL, &status, NULL);
        /* STOP_FAIL may return a positive module UID. */
        if (rc != 0 || status != 0) {
            pspSdkSetK1(k1);
            return -5;
        }
        *stopped = 1;
    }
    nexus_ext_forget_module(*uid);
    rc = sceKernelUnloadModule(*uid);
    if (rc >= 0) {
        *uid = -1;
        *stopped = 0;
    }
    pspSdkSetK1(k1);
    return rc < 0 ? -6 : 0;
}

static void check_load_error(int rc) {
    switch ((uint32_t)rc) {
    case SCE_KERNEL_ERROR_MEMBLOCK_ALLOC_FAILED:
    case SCE_KERNEL_ERROR_HEAPBLOCK_ALLOC_FAILED:
    case SCE_KERNEL_ERROR_HEAP_ALLOC_FAILED:
    case SCE_KERNEL_ERROR_NO_MEMORY:
        ram_budget_fail(1);
    }
}

int hot_reload_start(const char *path, int *uid, int *stopped) {
    if (!s_closed || s_refs || *uid >= 0) return -3;
    if (ram_budget_low()) return -7;
    uint32_t k1 = pspSdkSetK1(0);
    int mod = sceKernelLoadModule(path, 0, NULL);
    int rc = -1;
    if (mod < 0) {
        check_load_error(mod);
    } else {
        int status = 0;
        int started = sceKernelStartModule(mod, 0, NULL, &status, NULL);
        if (started == mod && !status) {
            *uid = mod;
            *stopped = 0;
            rc = 0;
        } else {
            check_load_error(started);
            check_load_error(status);
            rc = -2;
            /* A non-resident result (0) may already have removed the image. */
            if (sceKernelFindModuleByUID(mod)) {
                *uid = mod;
                *stopped = started <= 0;
                hot_reload_stop(uid, stopped);
            } else {
                nexus_ext_forget_module(mod);
            }
        }
    }
    pspSdkSetK1(k1);
    return rc;
}

static int s_sub_modid = -1, s_sub_stopped;

static int reload_sub(const char *path) {
    int rc = hot_reload_begin();
    if (rc < 0) return rc;
    /* A rejected reload preserves the existing module. Shutdown must
     * still be able to stop it even when the memory latch is set. */
    rc = path && ram_budget_low() ? -7 : hot_reload_stop(&s_sub_modid, &s_sub_stopped);
    if (!rc && path) rc = hot_reload_start(path, &s_sub_modid, &s_sub_stopped);
    hot_reload_end();
    return rc;
}

int hot_reload_shutdown(void) { return reload_sub(NULL); }

#ifndef NEXUS_RELOAD_TEST

const char *hot_reload_action_name(int action) {
    NexusLanguage lang = i18n_get_language();
    switch (action) {
        case HOT_RELOAD_SUB_PRX:     return NX_TEXT(lang, "Reload nexus_sub.prx", "Обновить PRX", "PRX再読み込み");
        case HOT_RELOAD_RESTART_VSH: return NX_TEXT(lang, "Restart VSH", "Рестарт VSH", "VSH再起動");
        case HOT_RELOAD_RETUNE:      return NX_TEXT(lang, "Re-tune Game Profile", "Автоподбор", "自動調整");
        case HOT_RELOAD_SUSPEND:     return NX_TEXT(lang, "Sleep", "Сон", "スリープ");
        case HOT_RELOAD_CALIBRATOR:  return NX_TEXT(lang, "Run Silicon Calibrator", "Калибровка", "NexusCalを起動");
        default:                     return NX_TEXT(lang, "Reload nexus_core.ini", "Прочесть INI", "INI再読み込み");
    }
}

int hot_reload_execute(int action) {
    u32 k1 = pspSdkSetK1(0);
    int rc = 0;

    if (action == HOT_RELOAD_CONFIG) {
        NexusConfig *cfg = nexus_config_get();
        NexusConfig next;
        rc = nexus_config_load(&next);
        if (rc == 0) {
            int irq = sceKernelCpuSuspendIntr();
            *cfg = next;
            sceKernelCpuResumeIntr(irq);
            i18n_set_language((NexusLanguage)cfg->lang);
            fps_unlock_set_cap2((FpsCap2Mode)cfg->fps_cap2);
            fps_unlock_set_mode((FpsUnlockMode)cfg->fps_mode);
            hud_set_mode((HudMode)cfg->hud_mode);
            hud_set_volume(cfg->volume_step);
            nexus_apply_power_mode(cfg->power_mode);
        }
    } else if (action == HOT_RELOAD_SUB_PRX) {
        rc = reload_sub(nexus_storage()[0] == 'e' ?
                        "ef0:/seplugins/nexus_sub.prx" : "ms0:/seplugins/nexus_sub.prx");
    } else if (action == HOT_RELOAD_RESTART_VSH) {
        /* Flush config & daily graphs strictly BEFORE exiting VSH (FAT32 safe!) */
        nexus_config_flush();
        graphs_save_day();
        playtime_save();
        typedef int (*FnExitVsh)(void *);
        FnExitVsh fn = (FnExitVsh)sctrlHENFindFunction("SystemControl", "SystemCtrlForKernel", 0x2794CCF4);
        if (!fn) fn = (FnExitVsh)sctrlHENFindFunction("sceLoadExec", "LoadExecForKernel", 0x08F7166C);
        if (fn) {
            fn(NULL);
            rc = 0;
        } else {
            rc = -1;
        }
    } else if (action == HOT_RELOAD_RETUNE) {
        auto_tuner_retune();
        rc = 0;
    } else if (action == HOT_RELOAD_SUSPEND) {
        /* Flush config & daily graphs strictly BEFORE requesting standby (FAT32 safe!) */
        nexus_config_flush();
        graphs_save_day();
        playtime_save();
        typedef int (*FnSusp)(void);
        FnSusp fn = (FnSusp)sctrlHENFindFunction("scePower_Service", "scePower", 0xAC32C9CC);
        rc = fn ? fn() : -1;
    } else if (action == HOT_RELOAD_CALIBRATOR) {
        static const char *const cal_paths[] = {
            "ms0:/PSP/GAME/NexusCalV2/EBOOT.PBP",
            "ms0:/PSP/GAME/NEXUSCAL/EBOOT.PBP",
            "ef0:/PSP/GAME/NexusCalV2/EBOOT.PBP",
            "ef0:/PSP/GAME/NEXUSCAL/EBOOT.PBP"
        };
        const char *target = NULL;
        for (int i = 0; i < 4; i++) {
            SceIoStat st;
            if (sceIoGetstat(cal_paths[i], &st) >= 0) {
                target = cal_paths[i];
                break;
            }
        }
        if (!target) {
            rc = -2;
        } else {
            extern int nexus_hooks_shutdown(void);
            extern void nx_runtime_shutdown(void);
            extern int nx_runtime_shader_release_ge(void);
            extern void oc_driver_shutdown(void);
            nexus_config_flush();
            graphs_save_day();
            playtime_save();
            (void)nexus_hooks_shutdown();
            nx_runtime_shutdown();
            (void)nx_runtime_shader_release_ge();
            oc_driver_shutdown();
            struct SceKernelLoadExecVSHParam param;
            memset(&param, 0, sizeof(param));
            param.size = sizeof(param);
            param.args = (SceSize)(strlen(target) + 1);
            param.argp = (void *)target;
            param.key = "game";
            rc = (target[0] == 'e')
                 ? sctrlKernelLoadExecVSHEf2(target, &param)
                 : sctrlKernelLoadExecVSHMs2(target, &param);
        }
    }

    pspSdkSetK1(k1);
    return rc;
}

#endif
