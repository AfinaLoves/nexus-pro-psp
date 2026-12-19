#include "shaders.h"
#include "shader_list.h"
#include "../../core/ram_budget.h"
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspge.h>
#ifndef NEXUS_HOST_SIM
#include <systemctrl.h>
#endif
#include <stdio.h>
#include <string.h>

/* Invariant sceGe_user NIDs (1.50..6.61) + 6.60 sceGe_driver fallbacks */
#define NID_GE_ENQUEUE_USER   0xAB49E76Au
#define NID_GE_SYNC_USER      0x03444EB4u
#define NID_GE_ENQUEUE_DRV660 0xAFE6C9EFu
#define NID_GE_SYNC_DRV660    0x4B9554EBu

typedef int (*FnGeEnQueue)(const void *list, void *stall, int cbid, PspGeListArgs *arg);
typedef int (*FnGeListSync)(int qid, int syncType);

static FnGeEnQueue  s_fn_enqueue = NULL;
static FnGeListSync s_fn_sync    = NULL;

static ShaderBuffers *s_buf = NULL;
static SceUID s_buf_uid = -1;
static SceUID s_snap_uid = -1;
static int    s_enabled_in_game = 0;
static int    s_initialized = 0;
static int    s_list_id = -1;
static volatile ShaderMode s_mode = SHADER_OFF;
static volatile AaMode     s_aa   = AA_OFF;
static volatile uint32_t s_ok_cnt = 0;
static volatile uint32_t s_draw_cnt = 0;
static volatile int s_last_rc = 0;

static void resolve_ge_funcs(void) {
#ifndef NEXUS_HOST_SIM
    if (s_fn_enqueue && s_fn_sync) return;
    u32 k1 = pspSdkSetK1(0);
    s_fn_enqueue = (FnGeEnQueue)sctrlHENFindFunction("sceGE_Manager", "sceGe_driver", NID_GE_ENQUEUE_DRV660);
    if (!s_fn_enqueue) s_fn_enqueue = (FnGeEnQueue)sctrlHENFindFunction("sceGE_Manager", "sceGe_user", NID_GE_ENQUEUE_USER);
    s_fn_sync = (FnGeListSync)sctrlHENFindFunction("sceGE_Manager", "sceGe_driver", NID_GE_SYNC_DRV660);
    if (!s_fn_sync) s_fn_sync = (FnGeListSync)sctrlHENFindFunction("sceGE_Manager", "sceGe_user", NID_GE_SYNC_USER);
    pspSdkSetK1(k1);
#endif
}

static void ensure_snapshot_alloc(void) {
    if (!s_buf || s_buf->snapshot != NULL || s_snap_uid >= 0) return;
    /* Allocate 544 KB in User Main RAM (Partition 2, 0x088xxxxx): GE DMA cannot reach Partition 1
     * and hangs on Partition 8/9 (0x0Axxxxxx) in standard 32MB games without MEMSIZE=1. */
    uintptr_t p = (uintptr_t)ram_budget_alloc(2, "NexusShSnap", SH_SNAPSHOT_BYTES + 64, &s_snap_uid);
    if (p) {
        p = (p + 63u) & ~63u;
        s_buf->snapshot = (u32 *)p;
    }
}

static void free_snapshot(void) {
    ram_budget_release(&s_snap_uid);
    if (s_buf) s_buf->snapshot = NULL;
}

void shaders_init(int game) {
    s_enabled_in_game = game ? 1 : 0;
    s_list_id = -1;
    s_ok_cnt = 0;
    s_draw_cnt = 0;
    s_last_rc = 0;
    if (!s_enabled_in_game) {
        s_initialized = 0;
        return;
    }
    if (!s_buf) {
        uintptr_t p = (uintptr_t)ram_budget_alloc(2, "NexusShBuf", sizeof(ShaderBuffers) + 64, &s_buf_uid);
        if (p) {
            p = (p + 63u) & ~63u;
            s_buf = (ShaderBuffers *)p;
            memset(s_buf, 0, sizeof(*s_buf));
        }
    }
    if (!s_buf) {
        s_initialized = 0;
        return;
    }
    shader_buffers_init(s_buf);
    resolve_ge_funcs();
    s_initialized = 1;
}

int shaders_shutdown(void) {
    s_mode = SHADER_OFF;
    s_aa = AA_OFF;
    if (!s_initialized) return 0;
    if (s_list_id >= 0 && s_fn_sync) {
        u32 k1 = pspSdkSetK1(0);
        int st = s_fn_sync(s_list_id, 1); /* Non-blocking check */
        pspSdkSetK1(k1);
        if (st != 0) {
            return -1; /* GE still busy with our list */
        }
        s_list_id = -1;
    }
    free_snapshot();
    ram_budget_release(&s_buf_uid);
    s_buf = NULL;
    s_initialized = 0;
    return 0;
}

void shaders_set_mode(ShaderMode mode) {
    if ((int)mode < 0 || (int)mode >= SHADER_COUNT) mode = SHADER_OFF;
    __asm__ volatile("sync" ::: "memory");
    s_mode = ram_budget_low() ? SHADER_OFF : mode;
}

ShaderMode shaders_get_mode(void) {
    return s_mode;
}

void shaders_set_aa(AaMode aa) {
    if ((int)aa < 0 || (int)aa >= AA_COUNT) aa = AA_OFF;
    /* Called on the worker, never allocate from SetFrameBuf. */
    if (aa != AA_OFF && !ram_budget_low()) ensure_snapshot_alloc();
    __asm__ volatile("sync" ::: "memory");
    s_aa = ram_budget_low() ? AA_OFF : aa;
}

AaMode shaders_get_aa(void) {
    return s_aa;
}

const char *shaders_get_aa_name(AaMode aa) {
    switch (aa) {
        case AA_SOFT_1TAP:   return "SOFT AA";
        case AA_SHARP_MASK:  return "SHARP MASK";
        case AA_CRISP_PIXEL: return "CRISP PIXEL";
        default:             return "OFF";
    }
}

const char *shaders_get_name(ShaderMode mode) {
    switch (mode) {
        case SHADER_SHARP:      return "SHARP MASK";
        case SHADER_VIVID_POP:  return "VIVID POP";
        case SHADER_RETRO_SCAN: return "RETRO SCAN";
        case SHADER_CONTRAST:   return "DEEP CONTRAST";
        case SHADER_NIGHT_WARM: return "NIGHT WARM";
        case SHADER_GAMEBOY:    return "GAMEBOY GREEN";
        case SHADER_CINEMA_COOL:return "CINEMA COOL";
        default:                return "OFF";
    }
}

int shaders_busy(void) {
    if (s_list_id < 0) return 0;
    if (!s_fn_sync || s_fn_sync(s_list_id, 1) != 0) return 1;
    s_list_id = -1;
    return 0;
}

int shaders_apply_postprocess(void *topaddr, int stride, int format, int draw) {
    if (ram_budget_low() || !s_enabled_in_game || !s_initialized || !s_buf || !draw) return 0;
    ShaderMode mode = s_mode;
    AaMode aa = s_aa;
    if ((mode == SHADER_OFF && aa == AA_OFF) || !topaddr || stride < 480 || !s_fn_enqueue || !s_fn_sync) return 0;
    u32 k1 = pspSdkSetK1(0);
    if (mode == SHADER_SHARP) {
        mode = SHADER_VIVID_POP;
    }
    if (aa != AA_OFF && !s_buf->snapshot) {
        aa = AA_OFF;
    }
    if (mode == SHADER_OFF && aa == AA_OFF) {
        pspSdkSetK1(k1);
        return 0;
    }

    if (shaders_busy()) {
        pspSdkSetK1(k1);
        return 0;
    }

    u32 fb_phys = (u32)(uintptr_t)topaddr & 0x1FFFFFFFu;
    if (fb_phys < 0x04000000u || fb_phys >= 0x04200000u) {
        pspSdkSetK1(k1);
        return 0;
    }

    /* 3. Build GE display list in User RAM (Partition 2) & flush D-cache */
    u32 *end = build_shader_list(s_buf, fb_phys, stride, format, mode, aa);
    sceKernelDcacheWritebackRange(s_buf->list, (end - s_buf->list) * sizeof(u32));
    sceKernelDcacheWritebackRange(s_buf->vertices, sizeof(s_buf->vertices));

    /* 4. Enqueue with saved PspGeContext and sync before SetFrameBuf presents */
    PspGeListArgs args = {0};
    args.size = sizeof(args);
    args.context = &s_buf->ctx;

    int qid = s_fn_enqueue((const void *)s_buf->list, NULL, -1, &args);
    s_last_rc = qid;
    s_draw_cnt++;
    if (qid >= 0) {
        s_list_id = s_fn_sync(qid, 0) == 0 ? -1 : qid;
        s_ok_cnt++;
    }

    pspSdkSetK1(k1);
    return qid >= 0;
}

void shaders_get_diag(uint32_t *ok_cnt, int *last_rc) {
    if (ok_cnt)  *ok_cnt  = s_ok_cnt;
    if (last_rc) *last_rc = s_last_rc;
}

int shaders_format_debug(char *buf, int cap) {
    if (!buf || cap <= 0) return 0;
    return snprintf(buf, (size_t)cap, "GE:%u rc:%d", (unsigned)s_ok_cnt, s_last_rc);
}

uint32_t shaders_get_draw_cnt(void) {
    return s_draw_cnt;
}
