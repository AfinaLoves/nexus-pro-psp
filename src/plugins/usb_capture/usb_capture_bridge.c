#include "usb_capture.h"
#include "display.h"
#include "audio.h"
#include "usb.h"
#include "session.h"
#include "log.h"

#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspsdk.h>
#include <systemctrl.h>
#include <string.h>

static volatile int s_usb_driver_ok = 0;
static volatile int s_usb_started = 0;
static volatile int s_enabled = 0;
static volatile int s_stop_req = 0;
static SceUID s_thid = -1;

/* Shared latest framebuffer state updated by Nexus hook_sceDisplaySetFrameBuf */
static display_frame s_latest;
static volatile u32 s_flip_count = 0;
static volatile int s_notify_on = 0;
static void (*s_on_flip_cb)(void) = NULL;

/* --- display.h implementation (zero extra syscall hooks) --- */
int display_init(void) {
    return 0;
}

int display_get_frame(display_frame *frame) {
    if (!frame) return -1;
    int irq = sceKernelCpuSuspendIntr();
    u32 cnt = s_flip_count;
    display_frame f = s_latest;
    sceKernelCpuResumeIntr(irq);
    if (cnt > 0 && f.addr != NULL) {
        *frame = f;
        return 0;
    }
    void *top = NULL;
    int bw = 0, pf = 0;
    typedef int (*FnGetFB)(void **, int *, int *, int);
    static FnGetFB s_fn_getfb = NULL;
    if (!s_fn_getfb) {
        s_fn_getfb = (FnGetFB)sctrlHENFindFunction("sceDisplay_Service", "sceDisplay", 0xEEDA2E54);
    }
    int rc = s_fn_getfb ? s_fn_getfb(&top, &bw, &pf, PSP_DISPLAY_SETBUF_IMMEDIATE) : -1;
    if (rc < 0 || !top) return -1;
    frame->addr = top;
    frame->stride = bw;
    frame->pixel_format = pf;
    return 0;
}

void display_wait_vblank(void) {
    sceDisplayWaitVblankStart();
}

int display_hook_install(void (*on_flip)(void)) {
    s_on_flip_cb = on_flip;
    return 0;
}

void display_hook_remove(void) {
    s_notify_on = 0;
    s_on_flip_cb = NULL;
}

int display_hook_installed(void) {
    return 1;
}

void display_set_notify(int on) {
    s_notify_on = on ? 1 : 0;
}

u32 display_flip_count(void) {
    return s_flip_count;
}

int display_latest(display_frame *frame, u32 *flip_id) {
    int irq = sceKernelCpuSuspendIntr();
    u32 cnt = s_flip_count;
    display_frame f = s_latest;
    sceKernelCpuResumeIntr(irq);
    if (cnt == 0 || !f.addr) return -1;
    if (frame) *frame = f;
    if (flip_id) *flip_id = cnt;
    return 0;
}

void usb_capture_on_flip(void *topaddr, int stride, int pixelformat) {
    if (!topaddr || stride <= 0) return;
    int irq = sceKernelCpuSuspendIntr();
    s_latest.addr = topaddr;
    s_latest.stride = stride;
    s_latest.pixel_format = pixelformat;
    s_flip_count++;
    int notify = s_notify_on;
    void (*cb)(void) = s_on_flip_cb;
    sceKernelCpuResumeIntr(irq);

    if (notify && cb) {
        cb();
    }
}

/* --- audio.h ring buffer fed directly by Nexus audio_hooks.c (zero duplicate hooks!) --- */
#define UCAP_AUDIO_SLOTS 6
#define UCAP_AUDIO_MAX_BYTES 4096

typedef struct {
    pspcap_audio_info info;
    u16 bytes;
    u8  pcm[UCAP_AUDIO_MAX_BYTES];
} UcapAudioSlot;

static UcapAudioSlot s_aud_ring[UCAP_AUDIO_SLOTS];
static volatile u32 s_aud_head = 0;
static volatile u32 s_aud_tail = 0;
static volatile u32 s_aud_dropped = 0;
static volatile int s_aud_cap_on = 0;
static void (*s_aud_cb)(void) = NULL;

int audio_hooks_install(void (*on_data)(void)) {
    s_aud_cb = on_data;
    return 1;
}
void audio_hooks_remove(void) {
    s_aud_cap_on = 0;
    s_aud_cb = NULL;
}
int audio_hooks_installed(void) { return 1; }

void audio_set_capture(int on) {
    int irq = sceKernelCpuSuspendIntr();
    s_aud_cap_on = on ? 1 : 0;
    if (!on) {
        s_aud_head = s_aud_tail = 0;
    }
    sceKernelCpuResumeIntr(irq);
}

void usb_capture_on_audio(const void *pcm, int frames, int channels, int rate) {
    if (!s_aud_cap_on || !pcm || frames <= 0 || channels <= 0) return;
    int bytes = frames * channels * 2;
    if (bytes <= 0 || bytes > UCAP_AUDIO_MAX_BYTES) return;

    int irq = sceKernelCpuSuspendIntr();
    u32 next = (s_aud_head + 1U) % UCAP_AUDIO_SLOTS;
    if (next == s_aud_tail) {
        s_aud_dropped++;
        sceKernelCpuResumeIntr(irq);
        return;
    }
    UcapAudioSlot *sl = &s_aud_ring[s_aud_head];
    sl->info.source = 0;
    sl->info.rate = (uint32_t)(rate > 0 ? rate : 44100);
    sl->info.channels = (uint32_t)channels;
    sl->info.samples = (uint32_t)frames;
    sl->info.bytes = (uint32_t)bytes;
    sl->info.vol_left = 0x8000;
    sl->info.vol_right = 0x8000;
    sl->info.psp_time_us = (uint64_t)sceKernelGetSystemTimeWide();
    sl->bytes = (u16)bytes;
    memcpy(sl->pcm, pcm, (size_t)bytes);
    s_aud_head = next;
    void (*cb)(void) = s_aud_cb;
    sceKernelCpuResumeIntr(irq);

    if (cb) cb();
}

int audio_pop(pspcap_audio_info *info, void *pcm, int max) {
    int irq = sceKernelCpuSuspendIntr();
    if (s_aud_tail == s_aud_head) {
        sceKernelCpuResumeIntr(irq);
        return 0;
    }
    UcapAudioSlot *sl = &s_aud_ring[s_aud_tail];
    int n = sl->bytes;
    if (n > max) n = max;
    if (info) *info = sl->info;
    if (pcm && n > 0) memcpy(pcm, sl->pcm, (size_t)n);
    s_aud_tail = (s_aud_tail + 1U) % UCAP_AUDIO_SLOTS;
    sceKernelCpuResumeIntr(irq);
    return n;
}

u32 audio_dropped(void) { return s_aud_dropped; }

void audio_diag(pspcap_audio_diag *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    int irq = sceKernelCpuSuspendIntr();
    u32 used = (s_aud_head + UCAP_AUDIO_SLOTS - s_aud_tail) % UCAP_AUDIO_SLOTS;
    sceKernelCpuResumeIntr(irq);
    out->ring_used = (u8)used;
}

/* --- USB Capture worker thread --- */
static int usb_capture_thread(SceSize args, void *argp) {
    (void)args; (void)argp;
    u32 k1 = pspSdkSetK1(0);

    if (!s_usb_started) {
        if (usb_start() != 0) {
            s_enabled = 0;
            pspSdkSetK1(k1);
            return 0;
        }
        s_usb_started = 1;
    }

    display_hook_install(usb_wake);
    audio_hooks_install(usb_wake);

    while (s_enabled && !s_stop_req) {
        int speed = usb_wait_attach(500 * 1000);
        if (speed < 0) continue;
        if (!s_enabled || s_stop_req) break;
        session_run(speed);
    }

    audio_hooks_remove();
    display_hook_remove();
    pspSdkSetK1(k1);
    return 0;
}

void usb_capture_module_init(void) {
    if (s_usb_driver_ok) return;
    /* Only register on real PSP with CFW (safe no-op if usb_init fails) */
    if (sceKernelFindModuleByName("sceVsh_Module") != NULL) {
        return; /* Never hijack XMB USB mass storage! */
    }
    if (usb_init() == 0) {
        s_usb_driver_ok = 1;
    }
}

int usb_capture_set_enabled(int enabled) {
    int want = enabled ? 1 : 0;
    if (want == s_enabled) return 0;
    if (want) {
        if (!s_usb_driver_ok) {
            if (sceKernelFindModuleByName("sceVsh_Module") != NULL) return -1;
            if (usb_init() == 0) s_usb_driver_ok = 1;
            else return -1;
        }
        s_stop_req = 0;
        s_enabled = 1;
        s_thid = sceKernelCreateThread("nexus_usbcap", usb_capture_thread, 0x22, 0x3000, 0, NULL);
        if (s_thid >= 0) {
            sceKernelStartThread(s_thid, 0, NULL);
            return 0;
        }
        s_enabled = 0;
        return -1;
    } else {
        s_enabled = 0;
        usb_wake();
        if (s_thid >= 0) {
            sceKernelWaitThreadEnd(s_thid, NULL);
            sceKernelDeleteThread(s_thid);
            s_thid = -1;
        }
        return 0;
    }
}

int usb_capture_is_enabled(void) {
    return s_enabled;
}

int usb_capture_is_attached(void) {
    return s_usb_started ? usb_attached() : 0;
}

void usb_capture_shutdown(void) {
    s_stop_req = 1;
    s_enabled = 0;
    usb_wake();
    if (s_thid >= 0) {
        sceKernelWaitThreadEnd(s_thid, NULL);
        sceKernelDeleteThread(s_thid);
        s_thid = -1;
    }
    if (s_usb_started || s_usb_driver_ok) {
        usb_term();
        s_usb_started = 0;
        s_usb_driver_ok = 0;
    }
}
