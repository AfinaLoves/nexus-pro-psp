#include "../client.h"
#include "dsp.h"

#define NID_pspcapAudioSetPreset 0xBA4931FFu
#define NID_pspcapAudioGetHits   0xFB04AC51u
typedef void (*fn_pspcap_set_t)(int preset);
typedef uint32_t (*fn_pspcap_hits_t)(void);

static Audio3DEngine s_eng;
static volatile int s_busy;
static fn_pspcap_set_t s_ext_set;
static fn_pspcap_hits_t s_ext_hits;

static int resolve_pspcap(void) {
    s_ext_set = NULL; s_ext_hits = NULL;
    if (!sceKernelFindModuleByName("pspcap")) return 0;
    u32 a1 = sctrlHENFindFunction("pspcap", "PspCapAudio", NID_pspcapAudioSetPreset);
    u32 a2 = sctrlHENFindFunction("pspcap", "PspCapAudio", NID_pspcapAudioGetHits);
    if (a1 && a2) {
        s_ext_set = (fn_pspcap_set_t)a1;
        s_ext_hits = (fn_pspcap_hits_t)a2;
        return 1;
    }
    return 0;
}

static void save_preset(int preset) {
    char path[64], buf[32];
    const char *st = nx_runtime2 ? nx_runtime2->get_storage() : "ms0:";
    snprintf(path, sizeof(path), "%s/seplugins/nexus_audio3d.ini", st);
    int fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0666);
    if (fd >= 0) {
        int n = snprintf(buf, sizeof(buf), "preset=%d\n", preset);
        if (n > 0) sceIoWrite(fd, buf, n);
        sceIoClose(fd);
    }
}

static int load_preset(void) {
    char path[64], buf[32];
    const char *st = nx_runtime2 ? nx_runtime2->get_storage() : "ms0:";
    snprintf(path, sizeof(path), "%s/seplugins/nexus_audio3d.ini", st);
    int fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return AUDIO3D_HEADPHONES;
    int n = sceIoRead(fd, buf, sizeof(buf) - 1);
    sceIoClose(fd);
    if (n <= 0) return AUDIO3D_HEADPHONES;
    buf[n] = 0;
    const char *p = strstr(buf, "preset=");
    if (!p) return AUDIO3D_HEADPHONES;
    int v = p[7] - '0';
    return (v >= 0 && v < AUDIO3D_COUNT) ? v : AUDIO3D_HEADPHONES;
}

static void apply_preset(int preset) {
    if (preset < 0) preset = AUDIO3D_COUNT - 1;
    if (preset >= AUDIO3D_COUNT) preset = 0;
    s_eng.preset = preset;
    if (s_ext_set) s_ext_set(preset);
}

static void on_audio_process(int ch, void *buf, const NexusAudioMeta *meta) {
    if (!meta || !buf || s_ext_set || meta->frames == 0 || meta->frames > A3D_MAX_FRAMES) return;
    int irq = sceKernelCpuSuspendIntr();
    if (s_busy) { sceKernelCpuResumeIntr(irq); return; }
    s_busy = 1;
    sceKernelCpuResumeIntr(irq);

    a3d_process_block(&s_eng, ch, (int16_t *)buf, (int)meta->frames, (int)meta->stereo, meta->reset_seq);
    sceKernelDcacheWritebackRange(buf, (unsigned)meta->frames * (meta->stereo ? 4u : 2u));

    irq = sceKernelCpuSuspendIntr();
    s_busy = 0;
    sceKernelCpuResumeIntr(irq);
}

static int panel_action(int row, int action, int lang, char *l, unsigned z, char *v, unsigned m) {
    if (row == 0) {
        if (action == NX_PANEL_PREV || action == NX_PANEL_NEXT || action == NX_PANEL_APPLY) {
            int d = (action == NX_PANEL_PREV) ? -1 : 1;
            apply_preset((s_eng.preset + AUDIO3D_COUNT + d) % AUDIO3D_COUNT);
            save_preset(s_eng.preset);
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Preset", "Пресет", "プリセット"));
        snprintf(v, m, "%s", a3d_preset_name(s_eng.preset));
    } else if (row == 1) {
        uint32_t hits = s_ext_hits ? s_ext_hits() : s_eng.hits;
        snprintf(l, z, "%s", NX_TEXT(lang, "DSP Blocks", "Блоков DSP", "DSPブロック"));
        snprintf(v, m, "%u", (unsigned)hits);
    } else {
        if (action == NX_PANEL_APPLY) {
            a3d_reset_all(&s_eng);
            nx_toast("AUDIO 3D", NX_TEXT(lang, "DSP state reset", "Буфер сброшен", "リセット"), 0xFF55FF55u);
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Reset Tanks", "Сброс буфера", "リセット"));
        snprintf(v, m, "[X]");
    }
    return 0;
}

static const NexusAudioCallbacks s_audio_cbs = { sizeof(NexusAudioCallbacks), on_audio_process };

static int plugin_start(void) {
    if (!nx_runtime2) return -1;
    a3d_reset_all(&s_eng);
    s_eng.hits = 0;
    int p = load_preset();
    if (resolve_pspcap()) {
        apply_preset(p);
        return 0;
    }
    if (nx_set_audio(&s_audio_cbs) < 0) return -1;
    apply_preset(p);
    return 0;
}

static int plugin_stop(void) {
    apply_preset(AUDIO3D_OFF);
    if (!s_ext_set) nx_set_audio(NULL);
    for (int i = 0; i < 200 && s_busy; i++) sceKernelDelayThread(1000);
    return 0;
}

NX_PLUGIN("NexusAudio3D", "Audio 3D DSP", 3, NX_GAME)
