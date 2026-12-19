#include "../client.h"
#include <pspge.h>
#include "shader_list.h"

#define NID_GE_ENQUEUE_USER   0xAB49E76Au
#define NID_GE_SYNC_USER      0x03444EB4u
#define NID_GE_DRAWSYNC_USER  0xB287BD61u
#define NID_GE_ENQUEUE_DRV660 0xAFE6C9EFu
#define NID_GE_SYNC_DRV660    0x4B9554EBu

typedef int (*FnGeEnQueue)(const void *list, void *stall, int cbid, PspGeListArgs *arg);
typedef int (*FnGeListSync)(int qid, int syncType);
typedef int (*FnGeDrawSync)(int syncType);

static FnGeEnQueue  s_fn_enqueue;
static FnGeListSync s_fn_sync;
static FnGeDrawSync s_fn_draw_sync;
static ShaderBuffers *s_buf;
static int s_buf_uid = -1;
static int s_buf_is_p2 = 0;
static int s_snap_uid = -1;
static int s_snap_is_p2 = 0;
static int s_list_id = -1;
static volatile ShaderMode s_mode = SHADER_OFF;
static volatile AaMode s_aa = AA_OFF;
static volatile uint32_t s_ok_cnt;
static volatile int s_last_rc;
static volatile int s_fail_streak;
static volatile int s_cfg_dirty;

static const char *shader_name(ShaderMode mode) {
    switch (mode) {
    case SHADER_SHARP:       return "SHARP MASK";
    case SHADER_VIVID_POP:   return "VIVID POP";
    case SHADER_RETRO_SCAN:  return "RETRO SCAN";
    case SHADER_CONTRAST:    return "DEEP CONTRAST";
    case SHADER_NIGHT_WARM:  return "NIGHT WARM";
    case SHADER_GAMEBOY:     return "GAMEBOY GREEN";
    case SHADER_CINEMA_COOL: return "CINEMA COOL";
    default:                 return "OFF";
    }
}

static const char *aa_name(AaMode aa) {
    switch (aa) {
    case AA_SOFT_1TAP:   return "SOFT AA";
    case AA_SHARP_MASK:  return "SHARP MASK";
    case AA_CRISP_PIXEL: return "CRISP PIXEL";
    default:             return "OFF";
    }
}

static void save_cfg(void) {
    char path[64], buf[40];
    const char *st = nx_runtime2 ? nx_runtime2->get_storage() : "ms0:";
    snprintf(path, sizeof(path), "%s/seplugins/nexus_shaders.ini", st);
    int fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0666);
    if (fd >= 0) {
        int n = snprintf(buf, sizeof(buf), "shader=%d\naa=%d\n", (int)s_mode, (int)s_aa);
        if (n > 0) sceIoWrite(fd, buf, n);
        sceIoClose(fd);
    }
}

static void load_cfg(void) {
    char path[64], buf[64];
    const char *st = nx_runtime2 ? nx_runtime2->get_storage() : "ms0:";
    snprintf(path, sizeof(path), "%s/seplugins/nexus_shaders.ini", st);
    int fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return;
    int n = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (n <= 0) return;
    buf[n] = 0;
    const char *p = strstr(buf, "shader=");
    if (p) {
        int v = p[7] - '0';
        if (v >= 0 && v < SHADER_COUNT) s_mode = (ShaderMode)v;
    }
    p = strstr(buf, "aa=");
    if (p) {
        int v = p[3] - '0';
        if (v >= 0 && v < AA_COUNT) s_aa = (AaMode)v;
    }
}

/* Allocate GE-accessible Partition 2 User RAM (0x08800000..0x09FFFFFF) ONLY.
 * Never allocate Extra RAM P8/P9 (0x8Axxxxxx KSEG0) for GE textures/lists -
 * feeding KSEG0 addresses to GE hardware crashes/powers off the PSP. */
static void *alloc_ge_ram(const char *name, unsigned bytes, int *out_uid, int *out_is_p2) {
    *out_uid = -1;
    *out_is_p2 = 0;
    void *p = nx_alloc_p2(name, bytes, out_uid);
    if (p) {
        uintptr_t ua = (uintptr_t)p;
        u32 phys = (u32)(ua & 0x1FFFFFFFu);
        if (ua < 0x80000000u && phys >= 0x08800000u && bytes <= 0x0C000000u - phys) {
            *out_is_p2 = 1;
            return p;
        }
        nx_free_p2(out_uid);
    }
    return NULL;
}

static void free_ge_ram(int *uid, int *is_p2) {
    if (*uid < 0) return;
    if (*is_p2) {
        nx_free_p2(uid);
    } else {
        u32 k1 = pspSdkSetK1(0);
        sceKernelFreePartitionMemory(*uid);
        pspSdkSetK1(k1);
        *uid = -1;
    }
    *is_p2 = 0;
}

static int ensure_buffers(void) {
    if (s_buf) return 1;
    uintptr_t p = (uintptr_t)alloc_ge_ram("NexusShBuf", sizeof(ShaderBuffers) + 64, &s_buf_uid, &s_buf_is_p2);
    if (!p) return 0;
    s_buf = (ShaderBuffers *)((p + 63u) & ~63u);
    memset(s_buf, 0, sizeof(*s_buf));
    shader_buffers_init(s_buf);
    return 1;
}

static void ensure_snapshot(void) {
    if (!ensure_buffers() || s_buf->snapshot || s_snap_uid >= 0) return;
    uintptr_t p = (uintptr_t)alloc_ge_ram("NexusShSnap", SH_SNAPSHOT_BYTES + 64, &s_snap_uid, &s_snap_is_p2);
    if (p) s_buf->snapshot = (u32 *)((p + 63u) & ~63u);
}

static void release_if_idle(void) {
    if (s_mode != SHADER_OFF || s_aa != AA_OFF) return;
    if (s_list_id >= 0) return;
    if (s_snap_uid >= 0) { free_ge_ram(&s_snap_uid, &s_snap_is_p2); if (s_buf) s_buf->snapshot = NULL; }
    if (s_buf_uid >= 0) { free_ge_ram(&s_buf_uid, &s_buf_is_p2); s_buf = NULL; }
}

static int sh_is_busy(void) {
    if (s_list_id < 0) return 0;
    u32 k1 = pspSdkSetK1(0);
    int rc = s_fn_sync ? s_fn_sync(s_list_id, 1) : -1;
    pspSdkSetK1(k1);
    if (rc != 0) return 1;
    s_list_id = -1;
    return 0;
}

static int sh_is_active(void) {
    return (s_mode != SHADER_OFF || s_aa != AA_OFF) ? 1 : 0;
}

static int sh_release_ge(void) {
    s_mode = SHADER_OFF;
    s_aa = AA_OFF;
    if (s_list_id >= 0) {
        int done = 0;
        for (int i = 0; i < 40 && s_fn_sync; i++) {
            if (s_fn_sync(s_list_id, 1) == 0) { done = 1; break; }
            sceKernelDelayThread(500);
        }
        if (!done) return -1;
        s_list_id = -1;
    }
    if (s_snap_uid >= 0) { free_ge_ram(&s_snap_uid, &s_snap_is_p2); if (s_buf) s_buf->snapshot = NULL; }
    if (s_buf_uid >= 0) { free_ge_ram(&s_buf_uid, &s_buf_is_p2); }
    s_buf = NULL;
    return 0;
}

static int sh_apply(void *topaddr, int stride, int format, int draw) {
    if (!s_buf || !draw || !topaddr || stride < 480 || (stride & (stride - 1)) != 0 ||
        (unsigned)format > 3u || !s_fn_enqueue || !s_fn_sync) return 0;
    ShaderMode mode = s_mode;
    AaMode aa = s_aa;
    if (mode == SHADER_SHARP) mode = SHADER_VIVID_POP;
    if (aa != AA_OFF && !s_buf->snapshot) aa = AA_OFF;
    if (mode == SHADER_OFF && aa == AA_OFF) return 0;
    if (sh_is_busy()) return 0;
    u32 k1 = pspSdkSetK1(0);
    /* Never enqueue behind an active/stalled game GE list inside sceDisplaySetFrameBuf */
    if (s_fn_draw_sync && s_fn_draw_sync(1) != 0) {
        pspSdkSetK1(k1);
        return 0;
    }

    u32 fb_phys = (u32)(uintptr_t)topaddr & 0x1FFFFFFFu;
    if (fb_phys < 0x04000000u || fb_phys >= 0x04200000u) { pspSdkSetK1(k1); return 0; }
    u32 list_phys = (u32)(uintptr_t)s_buf->list & 0x1FFFFFFFu;
    if (list_phys < 0x08800000u || list_phys >= 0x0C000000u) { pspSdkSetK1(k1); return 0; }

    u32 *end = build_shader_list(s_buf, fb_phys, stride, format, mode, aa);
    if (!end || end <= s_buf->list) { pspSdkSetK1(k1); return 0; }
    memset(&s_buf->list_args, 0, sizeof(s_buf->list_args));
    s_buf->list_args.size = sizeof(s_buf->list_args);
    s_buf->list_args.context = &s_buf->ctx;
    sceKernelDcacheWritebackRange(s_buf->list, (unsigned)(end - s_buf->list) * sizeof(u32));
    sceKernelDcacheWritebackRange(s_buf->vertices, sizeof(s_buf->vertices));
    sceKernelDcacheWritebackRange(&s_buf->list_args, sizeof(s_buf->list_args));

    int qid = s_fn_enqueue((const void *)s_buf->list, NULL, -1, &s_buf->list_args);
    s_last_rc = qid;
    if (qid < 0) {
        pspSdkSetK1(k1);
        s_fail_streak++;
        return 0;
    }
    int done = 0;
    for (int i = 0; i < 25; i++) {
        if (s_fn_sync(qid, 1) == 0) {
            done = 1;
            break;
        }
        pspSdkSetK1(k1);
        sceKernelDelayThread(100);
        k1 = pspSdkSetK1(0);
    }
    pspSdkSetK1(k1);
    if (!done) {
        s_list_id = qid;
        s_fail_streak++;
        return 0;
    }
    s_list_id = -1;
    s_fail_streak = 0;
    s_ok_cnt++;
    return 1;
}

static int panel_action(int row, int action, int lang, char *l, unsigned z, char *v, unsigned m) {
    if (row == 0) {
        if (action == NX_PANEL_PREV || action == NX_PANEL_NEXT || action == NX_PANEL_APPLY) {
            int d = (action == NX_PANEL_PREV) ? -1 : 1;
            ShaderMode next = (ShaderMode)(((int)s_mode + SHADER_COUNT + d) % SHADER_COUNT);
            if (next != SHADER_OFF && !ensure_buffers()) {
                s_mode = SHADER_OFF;
                nx_toast("GE SHADER OFF", NX_TEXT(lang, "Low Game RAM", "Мало своб. ОЗУ", "空きRAM不足"), 0xFF00D0FFu);
            } else {
                s_mode = next;
                release_if_idle();
            }
            if (!nx_paused()) save_cfg();
            else s_cfg_dirty = 1;
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "GE Shader", "GE Шейдер", "GEシェーダー"));
        snprintf(v, m, "%s", shader_name(s_mode));
    } else if (row == 1) {
        if (action == NX_PANEL_PREV || action == NX_PANEL_NEXT || action == NX_PANEL_APPLY) {
            int d = (action == NX_PANEL_PREV) ? -1 : 1;
            AaMode next = (AaMode)(((int)s_aa + AA_COUNT + d) % AA_COUNT);
            if (next != AA_OFF) ensure_snapshot();
            if (next != AA_OFF && (!s_buf || !s_buf->snapshot)) {
                s_aa = AA_OFF;
                nx_toast("AA OFF", NX_TEXT(lang, "Need 544KB free Game RAM", "Нужно 544 КБ своб. ОЗУ", "空きRAM 544KB 必要"), 0xFF00D0FFu);
            } else {
                s_aa = next;
                release_if_idle();
            }
            if (!nx_paused()) save_cfg();
            else s_cfg_dirty = 1;
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "AA / Smooth", "Сглаживание", "スムージング"));
        snprintf(v, m, "%s", aa_name(s_aa));
    } else {
        snprintf(l, z, "GE List");
        snprintf(v, m, "OK:%u rc:%d", (unsigned)s_ok_cnt, s_last_rc);
    }
    return 0;
}

static const NexusShaderCallbacks s_shader_cbs = {
    sizeof(NexusShaderCallbacks), sh_is_busy, sh_apply, sh_is_active, sh_release_ge
};

static int plugin_start(void) {
    if (!nx_runtime2) return -1;

    /* Prefer sceGe_user for Partition 2 User RAM display lists & list_args */
    s_fn_enqueue = (FnGeEnQueue)sctrlHENFindFunction("sceGE_Manager", "sceGe_user", NID_GE_ENQUEUE_USER);
    if (!s_fn_enqueue) s_fn_enqueue = (FnGeEnQueue)sctrlHENFindFunction("sceGE_Manager", "sceGe_driver", NID_GE_ENQUEUE_DRV660);
    s_fn_sync = (FnGeListSync)sctrlHENFindFunction("sceGE_Manager", "sceGe_user", NID_GE_SYNC_USER);
    if (!s_fn_sync) s_fn_sync = (FnGeListSync)sctrlHENFindFunction("sceGE_Manager", "sceGe_driver", NID_GE_SYNC_DRV660);
    s_fn_draw_sync = (FnGeDrawSync)sctrlHENFindFunction("sceGE_Manager", "sceGe_user", NID_GE_DRAWSYNC_USER);
    if (!s_fn_enqueue || !s_fn_sync) {
        return -1;
    }

    /* Zero-Crash lazy allocation: do NOT touch Partition 2 User RAM during game
     * boot when shaders and AA are both OFF (critical for high-RAM titles like Danganronpa). */
    load_cfg();
    if (s_mode != SHADER_OFF || s_aa != AA_OFF) {
        if (!ensure_buffers()) {
            s_mode = SHADER_OFF;
            s_aa = AA_OFF;
        } else if (s_aa != AA_OFF) {
            ensure_snapshot();
            if (!s_buf || !s_buf->snapshot) s_aa = AA_OFF;
        }
    }
    if (nx_set_shader(&s_shader_cbs) < 0) {
        sh_release_ge();
        return -1;
    }
    return 0;
}

static int plugin_stop(void) {
    s_mode = SHADER_OFF;
    s_aa = AA_OFF;
    if (!nx_rebooting && s_cfg_dirty && !nx_paused()) {
        s_cfg_dirty = 0;
        save_cfg();
    }
    nx_set_shader(NULL);
    for (int i = 0; i < 200 && sh_is_busy(); i++) sceKernelDelayThread(1000);
    if (sh_release_ge() < 0) return nx_rebooting ? 0 : -1;
    return 0;
}

NX_PLUGIN("NexusShaders", "GE Post-Shaders", 3, NX_GAME)
