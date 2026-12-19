#include "audio3d.h"
#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#include <pspsdk.h>
#include <systemctrl.h>
#endif
#include <stdint.h>
#include <string.h>

/* Verified sceAudio NIDs (PSP-3000 6.60/6.61) */
#define NID_sceAudioChReserve             0x5EC81C55u
#define NID_sceAudioChRelease             0x6FC46853u
#define NID_sceAudioSetChannelDataLen     0xCB2E439Eu
#define NID_sceAudioChangeChannelConfig   0x95FD0C2Du
#define NID_sceAudioOutput                0x8C1009B2u
#define NID_sceAudioOutputBlocking        0x136CAF51u
#define NID_sceAudioOutputPanned          0xE2D56B2Du
#define NID_sceAudioOutputPannedBlocking  0x13F592BCu
#define NID_sceAudioSRCChReserve          0x38553111u
#define NID_sceAudioSRCChRelease          0x5C37C0AEu
#define NID_sceAudioSRCOutputBlocking     0xE0727056u
#define NID_sceAudioOutput2Reserve        0x01562BA3u
#define NID_sceAudioOutput2ChangeLength   0x63F2889Cu
#define NID_sceAudioOutput2Release        0x43196845u
#define NID_sceAudioOutput2OutputBlocking 0x2D53F36Eu

#define MAX_FRAMES   2048
#define NUM_STREAMS  9       /* 0..7: standard channels, 8: Output2 / SRC */
#define ITD_LEN      32      /* Power-of-two ring for Bauer ITD & XTC (~0.72 ms) */
#define ITD_MASK     (ITD_LEN - 1)
#define REV_LEN      512     /* ~11.6 ms circular tank per reverb unit (bss-lean) */
#define REV_MASK     (REV_LEN - 1)
#define AP1_LEN      89      /* Prime all-pass diffuser 1 (~2.0 ms) */
#define AP2_LEN      127     /* Prime all-pass diffuser 2 (~2.9 ms) */

typedef int (*fn_out_t)(int ch, int vol, void *buf);
typedef int (*fn_out_pan_t)(int ch, int lvol, int rvol, void *buf);
typedef int (*fn_ch_res_t)(int ch, int samplecount, int fmt);
typedef int (*fn_ch_1_t)(int ch);
typedef int (*fn_ch_2_t)(int ch, int arg);
typedef int (*fn_o2_0_t)(void);
typedef int (*fn_o2_1_t)(int samplecount);
typedef int (*fn_src_res_t)(int samplecount, int freq, int channels);
typedef int (*fn_o2_out_t)(int vol, void *buf);

#ifndef NEXUS_HOST_SIM
static fn_out_t     o_out_blk;
static fn_out_pan_t o_out_pan_blk;
static fn_ch_res_t  o_ch_res;
static fn_ch_1_t    o_ch_rel;
static fn_ch_2_t    o_ch_len, o_ch_cfg;
static fn_o2_1_t    o_o2_res, o_o2_len;
static fn_o2_0_t    o_o2_rel, o_src_rel;
static fn_src_res_t o_src_res;
static fn_o2_out_t  o_o2_out, o_src_out;

/* Bridge to pspcap.prx (PspCapAudio exports) when both PRX are loaded */
#define NID_pspcapAudioSetPreset 0xBA4931FFu
#define NID_pspcapAudioGetHits   0xFB04AC51u
typedef void (*fn_pspcap_set_t)(int preset);
typedef uint32_t (*fn_pspcap_hits_t)(void);
static fn_pspcap_set_t  s_ext_set  = NULL;
static fn_pspcap_hits_t s_ext_hits = NULL;

static int resolve_pspcap_bridge(void) {
    s_ext_set = NULL; s_ext_hits = NULL;
    if (!sceKernelFindModuleByName("pspcap")) return 0;
    u32 a1 = sctrlHENFindFunction("pspcap", "PspCapAudio", NID_pspcapAudioSetPreset);
    u32 a2 = sctrlHENFindFunction("pspcap", "PspCapAudio", NID_pspcapAudioGetHits);
    if (a1 && a2) {
        s_ext_set  = (fn_pspcap_set_t)a1;
        s_ext_hits = (fn_pspcap_hits_t)a2;
        return 1;
    }
    return 0;
}
#endif

/* Per-channel isolated filter state (164 bytes * 9 = 1,476 bytes) */
typedef struct {
    int16_t  itd[ITD_LEN][2]; /* Binaural ITD (26 smp) & Transaural XTC (6 smp) */
    uint32_t itd_pos;
    int32_t  shadow[2];       /* Head-shadow 1.8 kHz LPF */
    int32_t  low[2];          /* Sub-bass 160 Hz LPF */
    int32_t  side_lp;         /* Side-channel 200 Hz LPF (keeps bass centered) */
    int32_t  env;             /* Linked peak envelope for Night Boost DRC */
    int32_t  gain_smooth;     /* Smoothed Q14 DRC gain (prevents zipper clicks) */
    uint16_t frames;
    uint8_t  stereo;
    uint8_t  known;
} AudioStreamState;

/* Shared high-density Reverb + All-Pass Diffuser Tank (2 units: BGM ch + Output2/SRC) */
typedef struct {
    int16_t  er[REV_LEN][2];
    int16_t  ap1[AP1_LEN][2];
    int16_t  ap2[AP2_LEN][2];
    uint32_t er_pos;
    uint16_t ap1_pos;
    uint16_t ap2_pos;
    int32_t  damp[2];         /* 4.5 kHz air-absorption LPF inside reverb tank */
    int      owner_ch;
} ReverbTank;

static AudioStreamState s_streams[NUM_STREAMS];
static ReverbTank       s_tanks[2];

static volatile int      s_preset      = AUDIO3D_OFF;
static volatile int      s_hooked      = 0;
static volatile int      s_busy        = 0;
static volatile uint32_t s_hits        = 0;
static int               s_last_preset = -1;
#ifndef NEXUS_HOST_SIM
/* Only the DSP owner changes stream histories and reverb. The control
 * wrappers publish metadata separately. Never hold IRQ across a driver call. */
typedef struct { uint16_t frames; uint8_t stereo, reset; } Meta;
static Meta metadata[NUM_STREAMS];
static unsigned configuring, collision, reset_epoch;
static void config_begin(void) {
    int irq = sceKernelCpuSuspendIntr();
    if (configuring++) collision = 1;
    sceKernelCpuResumeIntr(irq);
}
static void config_end(int rc, unsigned ch, int frames, int stereo, int reserve) {
    int irq = sceKernelCpuSuspendIntr();
    if (collision) {
        if (configuring == 1) {
            for (int i=0; i<NUM_STREAMS; ++i) metadata[i].frames = 0;
            collision = 0;
        }
    } else if (rc >= 0 && ch < NUM_STREAMS) {
        Meta *m = metadata + ch;
        if (reserve || m->frames) {
            if (frames >= 0) m->frames = frames;
            if (stereo >= 0) m->stereo = stereo;
            m->reset = 1;
        }
    }
    --configuring;
    sceKernelCpuResumeIntr(irq);
}
#endif
static void reset_stream(int idx, int keep_meta) {
    uint16_t fr = s_streams[idx].frames;
    uint8_t  st = s_streams[idx].stereo;
    uint8_t  kn = s_streams[idx].known;
    memset(&s_streams[idx], 0, sizeof(AudioStreamState));
    s_streams[idx].gain_smooth = 16384;
    if (keep_meta) {
        s_streams[idx].frames = fr;
        s_streams[idx].stereo = st;
        s_streams[idx].known  = kn;
    } else {
        s_streams[idx].frames = 0;
        s_streams[idx].stereo = 1;
        s_streams[idx].known  = 0;
    }
}

static void reset_tanks(void) {
    memset(s_tanks, 0, sizeof(s_tanks));
    s_tanks[0].owner_ch = 8; /* Tank 0 dedicated to Output2/SRC */
    s_tanks[1].owner_ch = -1;
}

static ReverbTank *acquire_tank(int ch, int frames) {
    if (ch == 8) return &s_tanks[0];
    if (frames < 256) return NULL; /* Short SFX channels skip heavy reverb tank */
    if (s_tanks[1].owner_ch == ch) return &s_tanks[1];
    if (s_tanks[1].owner_ch == -1 || !s_streams[s_tanks[1].owner_ch].known) {
        memset(&s_tanks[1], 0, sizeof(ReverbTank));
        s_tanks[1].owner_ch = ch;
        return &s_tanks[1];
    }
    return NULL;
}

/* Smooth rational soft-knee limiter (knee starts at 26214 = -1.9 dBFS, asymptote 32767) */
static inline int16_t soft_limit(int32_t x) {
    uint32_t a = (x < 0) ? (0u - (uint32_t)x) : (uint32_t)x;
    if (a > 26214u) {
        uint32_t d = a - 26214u;
        if (d > 262144u) d = 262144u;
        a = 26214u + (d * 6553u) / (6553u + d);
    }
    return (int16_t)((x < 0) ? -(int32_t)a : (int32_t)a);
}

/* Cascaded Schroeder All-Pass Diffuser (g = 0.5 -> shift >> 1, flat frequency response) */
static inline void run_allpass_diffuser(ReverbTank *tk, int32_t in_l, int32_t in_r,
                                        int32_t *out_l, int32_t *out_r) {
    uint32_t p1 = tk->ap1_pos;
    int32_t d1_l = tk->ap1[p1][0], d1_r = tk->ap1[p1][1];
    int32_t v1_l = in_l + (d1_l >> 1);
    int32_t v1_r = in_r + (d1_r >> 1);
    tk->ap1[p1][0] = soft_limit(v1_l);
    tk->ap1[p1][1] = soft_limit(v1_r);
    int32_t y1_l = d1_l - (v1_l >> 1);
    int32_t y1_r = d1_r - (v1_r >> 1);
    if (++p1 >= AP1_LEN) p1 = 0;
    tk->ap1_pos = (uint16_t)p1;

    uint32_t p2 = tk->ap2_pos;
    int32_t d2_l = tk->ap2[p2][0], d2_r = tk->ap2[p2][1];
    int32_t v2_l = y1_l + (d2_l >> 1);
    int32_t v2_r = y1_r + (d2_r >> 1);
    tk->ap2[p2][0] = soft_limit(v2_l);
    tk->ap2[p2][1] = soft_limit(v2_r);
    *out_l = d2_l - (v2_l >> 1);
    *out_r = d2_r - (v2_r >> 1);
    if (++p2 >= AP2_LEN) p2 = 0;
    tk->ap2_pos = (uint16_t)p2;
}

static void process_stream(int ch, void *buf) {
    int preset = s_preset;
    if (preset == AUDIO3D_OFF || !buf || ch < 0 || ch >= NUM_STREAMS) return;

    AudioStreamState *st = &s_streams[ch];
#ifdef NEXUS_HOST_SIM
    if (!st->known || !st->stereo || !st->frames || st->frames > MAX_FRAMES) return;
#else
    u32 a = (u32)(uintptr_t)buf;
    int irq = sceKernelCpuSuspendIntr();
    static unsigned seen_epoch;
    Meta m = metadata[ch];
    preset = s_preset;
    if (s_hooked != 1 || !preset || s_busy || configuring || !m.stereo ||
        !m.frames || m.frames > MAX_FRAMES || a < 0x08800000u ||
        (a & 3u) || a > 0x0A000000u - 4u*m.frames) {
        sceKernelCpuResumeIntr(irq);
        return;
    }
    s_busy = 1;
    if (seen_epoch != reset_epoch) { seen_epoch = reset_epoch; s_last_preset = -1; }
    int owner = s_tanks[1].owner_ch;
    if (owner >= 0 && metadata[owner].reset) s_tanks[1].owner_ch = -1;
    metadata[ch].reset = 0;
    sceKernelCpuResumeIntr(irq);
    if (m.reset) {
        reset_stream(ch, 0);
        if (ch == 8) memset(&s_tanks[0], 0, sizeof(ReverbTank));
        else if (s_tanks[1].owner_ch == ch) s_tanks[1].owner_ch = -1;
    }
    st->stereo = st->known = 1;
    st->frames = m.frames;
#endif

    if (preset != s_last_preset) {
        for (int i = 0; i < NUM_STREAMS; i++) reset_stream(i, 1);
        reset_tanks();
        s_last_preset = preset;
    }

    int frames = (int)st->frames;
    int16_t *pcm = (int16_t *)buf;
    ReverbTank *tk = (preset == AUDIO3D_HEADPHONES || preset == AUDIO3D_CONCERT) ? acquire_tank(ch, frames) : NULL;

    for (int i = 0; i < frames; i++) {
        int32_t raw_l = pcm[i * 2];
        int32_t raw_r = pcm[i * 2 + 1];

        /* 1. True -2.0 dB input headroom pad (13000 / 16384 = 0.793) to prevent clipping */
        int32_t l = (raw_l * 13000) >> 14;
        int32_t r = (raw_r * 13000) >> 14;

        /* Push into per-channel ITD delay line (32 frames) */
        uint32_t ipos = st->itd_pos;
        st->itd[ipos][0] = (int16_t)l;
        st->itd[ipos][1] = (int16_t)r;

        /* Sub-bass extractor (~160 Hz @ 44.1kHz, alpha = 1/64) */
        st->low[0] += (l - st->low[0]) >> 6;
        st->low[1] += (r - st->low[1]) >> 6;
        int32_t sub_mono = (st->low[0] + st->low[1]) >> 1;

        if (preset == AUDIO3D_HEADPHONES) {
            /* Frequency-split M/S: bass centered, clean 1.40x HF width (no harsh HF clipping) */
            int32_t mid  = (l + r) >> 1;
            int32_t side = (l - r) >> 1;
            st->side_lp += (side - st->side_lp) >> 5;
            int32_t side_hf = side - st->side_lp;
            int32_t wide_side = st->side_lp + ((side_hf * 179) >> 7); /* 1.40x HF width */
            l = mid + wide_side;
            r = mid - wide_side;

            /* Bauer Binaural Crossfeed: 26-sample ITD (~0.59 ms) + 1.8 kHz head-shadow LPF */
            uint32_t itd_idx = (ipos - 26u) & ITD_MASK;
            st->shadow[0] += (st->itd[itd_idx][1] - st->shadow[0]) >> 3;
            st->shadow[1] += (st->itd[itd_idx][0] - st->shadow[1]) >> 3;
            l += (st->shadow[0] * 42) >> 8;
            r += (st->shadow[1] * 42) >> 8;

            /* Early reflections + All-Pass diffusion (if tank attached) */
            if (tk) {
                uint32_t rp = tk->er_pos;
                int32_t tap_l = (tk->er[(rp - 311u) & REV_MASK][0]
                               + tk->er[(rp - 587u) & REV_MASK][1]
                               - tk->er[(rp - 929u) & REV_MASK][0]) / 3;
                int32_t tap_r = (tk->er[(rp - 337u) & REV_MASK][1]
                               + tk->er[(rp - 619u) & REV_MASK][0]
                               - tk->er[(rp - 967u) & REV_MASK][1]) / 3;
                tk->damp[0] += (tap_l - tk->damp[0]) >> 2;
                tk->damp[1] += (tap_r - tk->damp[1]) >> 2;

                int32_t diff_l, diff_r;
                run_allpass_diffuser(tk, tk->damp[0], tk->damp[1], &diff_l, &diff_r);

                tk->er[rp][0] = soft_limit(l + (diff_r >> 3));
                tk->er[rp][1] = soft_limit(r + (diff_l >> 3));
                tk->er_pos = (rp + 1u) & REV_MASK;

                l += (diff_l * 44) >> 8;
                r += (diff_r * 44) >> 8;
            }

            /* Warm centered sub-bass shelf (+1.8 dB below 160 Hz) */
            l += (sub_mono * 42) >> 8;
            r += (sub_mono * 42) >> 8;

        } else if (preset == AUDIO3D_SPEAKERS) {
            /* Transaural Crosstalk Cancellation (XTC) for PSP-3000 built-in stereo speakers */
            int32_t mid  = (l + r) >> 1;
            int32_t side = (l - r) >> 1;
            st->side_lp += (side - st->side_lp) >> 5;
            int32_t side_hf = side - st->side_lp;

            uint32_t xtc_idx = (ipos - 6u) & ITD_MASK;
            int32_t xtc_l = st->itd[xtc_idx][1] - st->low[1];
            int32_t xtc_r = st->itd[xtc_idx][0] - st->low[0];

            l = mid + st->side_lp + ((side_hf * 186) >> 7) - ((xtc_l * 52) >> 8);
            r = mid - st->side_lp - ((side_hf * 186) >> 7) - ((xtc_r * 52) >> 8);

            l += (st->low[0] * 56) >> 8;
            r += (st->low[1] * 56) >> 8;
            l = (l * 280) >> 8;
            r = (r * 280) >> 8;

        } else if (preset == AUDIO3D_CONCERT) {
            int32_t mid  = (l + r) >> 1;
            int32_t side = (l - r) >> 1;
            st->side_lp += (side - st->side_lp) >> 5;
            int32_t side_hf = side - st->side_lp;
            l = mid + st->side_lp + ((side_hf * 176) >> 7);
            r = mid - st->side_lp - ((side_hf * 176) >> 7);

            if (tk) {
                uint32_t rp = tk->er_pos;
                int32_t tap_l = (tk->er[(rp - 389u) & REV_MASK][0]
                               + tk->er[(rp - 673u) & REV_MASK][1]
                               + tk->er[(rp - 997u) & REV_MASK][0]) / 3;
                int32_t tap_r = (tk->er[(rp - 419u) & REV_MASK][1]
                               + tk->er[(rp - 709u) & REV_MASK][0]
                               + tk->er[(rp - 1019u) & REV_MASK][1]) / 3;
                tk->damp[0] += (tap_l - tk->damp[0]) >> 2;
                tk->damp[1] += (tap_r - tk->damp[1]) >> 2;

                int32_t diff_l, diff_r;
                run_allpass_diffuser(tk, tk->damp[0], tk->damp[1], &diff_l, &diff_r);

                tk->er[rp][0] = soft_limit(l + ((diff_r * 68) >> 8));
                tk->er[rp][1] = soft_limit(r + ((diff_l * 68) >> 8));
                tk->er_pos = (rp + 1u) & REV_MASK;

                l += (diff_l * 80) >> 8;
                r += (diff_r * 80) >> 8;
            }

            l += (sub_mono * 48) >> 8;
            r += (sub_mono * 48) >> 8;

        } else if (preset == AUDIO3D_NIGHT_BOOST) {
            int32_t al = raw_l < 0 ? -raw_l : raw_l;
            int32_t ar = raw_r < 0 ? -raw_r : raw_r;
            int32_t pk = al > ar ? al : ar;
            if (pk > st->env) {
                st->env += (pk - st->env) >> 4;
            } else {
                st->env -= (st->env - pk + 2047) >> 11;
            }
            int32_t env = st->env;
            int32_t target = (env > 5500) ? (5500 + ((env - 5500) >> 2)) : env;
            int32_t desired_g = (env > 64) ? ((target * 24576) / env) : 24576;
            if (desired_g > 26624) desired_g = 26624;
            st->gain_smooth += (desired_g - st->gain_smooth) >> 5;

            l = (raw_l * st->gain_smooth) >> 14;
            r = (raw_r * st->gain_smooth) >> 14;
        }

        st->itd_pos = (ipos + 1u) & ITD_MASK;
        pcm[i * 2]     = soft_limit(l);
        pcm[i * 2 + 1] = soft_limit(r);
    }

#ifndef NEXUS_HOST_SIM
    u32 k1 = pspSdkSetK1(0);
    sceKernelDcacheWritebackRange(pcm, frames * 4);
    pspSdkSetK1(k1);
    s_hits++;

    irq = sceKernelCpuSuspendIntr();
    s_busy = 0;
    sceKernelCpuResumeIntr(irq);
#else
    s_hits++;
#endif
}

#ifdef NEXUS_HOST_SIM
void audio3d_host_setup_stream(int ch, uint16_t frames, uint8_t stereo) {
    if (ch < 0 || ch >= NUM_STREAMS) return;
    reset_stream(ch, 0);
    s_streams[ch].frames = frames;
    s_streams[ch].stereo = stereo;
    s_streams[ch].known  = 1;
}
void audio3d_host_process(int ch, int16_t *pcm) {
    process_stream(ch, pcm);
}
#else

static int hk_ch_res(int ch, int sc, int fmt) {
    config_begin();
    int r = o_ch_res(ch, sc, fmt);
    config_end(r, r, sc, fmt == 0, 1);
    return r;
}

static int hk_ch_rel(int ch) {
    config_begin();
    int r = o_ch_rel(ch);
    config_end(r, ch, 0, 0, 0);
    return r;
}

static int hk_ch_len(int ch, int sc) {
    config_begin();
    int r = o_ch_len(ch, sc);
    config_end(r, ch, sc, -1, 0);
    return r;
}

static int hk_ch_cfg(int ch, int fmt) {
    config_begin();
    int r = o_ch_cfg(ch, fmt);
    config_end(r, ch, -1, fmt == 0, 0);
    return r;
}

static int hk_o2_res(int sc) {
    config_begin();
    int r = o_o2_res(sc);
    config_end(r, 8, sc, 1, 1);
    return r;
}

static int hk_o2_len(int sc) {
    config_begin();
    int r = o_o2_len(sc);
    config_end(r, 8, sc, -1, 0);
    return r;
}

static int hk_o2_rel(void) {
    config_begin();
    int r = o_o2_rel();
    config_end(r, 8, 0, 0, 0);
    return r;
}

static int hk_src_res(int sc, int freq, int chs) {
    config_begin();
    int r = o_src_res(sc, freq, chs);
    config_end(r, 8, sc, chs == 2, 1);
    return r;
}

static int hk_src_rel(void) {
    config_begin();
    int r = o_src_rel();
    config_end(r, 8, 0, 0, 0);
    return r;
}

/* In-place processing still assumes caller ownership of the entire PCM block. */
static int hk_out_blk(int ch, int vol, void *buf) {
    if (ch >= 0 && ch < 8) process_stream(ch, buf);
    return o_out_blk(ch, vol, buf);
}

static int hk_out_pan_blk(int ch, int lv, int rv, void *buf) {
    if (ch >= 0 && ch < 8) process_stream(ch, buf);
    return o_out_pan_blk(ch, lv, rv, buf);
}

static int hk_o2_out(int vol, void *buf) {
    process_stream(8, buf);
    return o_o2_out(vol, buf);
}

static int hk_src_out(int vol, void *buf) {
    process_stream(8, buf);
    return o_src_out(vol, buf);
}

#define PATCH_FN(var, nid, hk) do { \
    u32 a = sctrlHENFindFunction("sceAudio_Driver", "sceAudio", (nid)); \
    if (!a) a = sctrlHENFindFunction("sceAudio", "sceAudio", (nid)); \
    if (a) { var = (void *)a; sctrlHENPatchSyscall((void *)a, (hk)); } \
} while (0)

#define UNPATCH_FN(var, hk) do { \
    if (var) sctrlHENPatchSyscall((hk), (void *)(var)); \
} while (0)

void audio3d_init(int enabled_in_game) {
    if (s_hooked) return;
    for (int i = 0; i < NUM_STREAMS; i++) reset_stream(i, 0);
    reset_tanks();
    s_hits = 0;
    if (!enabled_in_game) return;
    if (resolve_pspcap_bridge()) return;

    u32 k1 = pspSdkSetK1(0);
    PATCH_FN(o_ch_res,      NID_sceAudioChReserve,             hk_ch_res);
    PATCH_FN(o_ch_rel,      NID_sceAudioChRelease,             hk_ch_rel);
    PATCH_FN(o_ch_len,      NID_sceAudioSetChannelDataLen,     hk_ch_len);
    PATCH_FN(o_ch_cfg,      NID_sceAudioChangeChannelConfig,   hk_ch_cfg);
    PATCH_FN(o_o2_res,      NID_sceAudioOutput2Reserve,        hk_o2_res);
    PATCH_FN(o_o2_len,      NID_sceAudioOutput2ChangeLength,   hk_o2_len);
    PATCH_FN(o_o2_rel,      NID_sceAudioOutput2Release,        hk_o2_rel);
    PATCH_FN(o_src_res,     NID_sceAudioSRCChReserve,          hk_src_res);
    PATCH_FN(o_src_rel,     NID_sceAudioSRCChRelease,          hk_src_rel);
    PATCH_FN(o_out_blk,     NID_sceAudioOutputBlocking,        hk_out_blk);
    PATCH_FN(o_out_pan_blk, NID_sceAudioOutputPannedBlocking,  hk_out_pan_blk);
    PATCH_FN(o_o2_out,      NID_sceAudioOutput2OutputBlocking, hk_o2_out);
    PATCH_FN(o_src_out,     NID_sceAudioSRCOutputBlocking,     hk_src_out);
    /* PRO rewrites a data table. These checks cover resolution only. */
    s_hooked = o_ch_res && o_ch_rel && o_ch_len && o_ch_cfg && o_o2_res &&
        o_o2_len && o_o2_rel && o_src_res && o_src_rel &&
        (o_out_blk || o_out_pan_blk || o_o2_out || o_src_out) ? 1 : -1;
    pspSdkSetK1(k1);
}

void audio3d_shutdown(void) {
    s_preset = AUDIO3D_OFF;
    if (!s_hooked && s_ext_set && resolve_pspcap_bridge()) s_ext_set(AUDIO3D_OFF);
    if (!s_hooked) return;
    u32 k1 = pspSdkSetK1(0);
    UNPATCH_FN(o_out_blk,     hk_out_blk);
    UNPATCH_FN(o_out_pan_blk, hk_out_pan_blk);
    UNPATCH_FN(o_o2_out,      hk_o2_out);
    UNPATCH_FN(o_src_out,     hk_src_out);
    UNPATCH_FN(o_ch_res,      hk_ch_res);
    UNPATCH_FN(o_ch_rel,      hk_ch_rel);
    UNPATCH_FN(o_ch_len,      hk_ch_len);
    UNPATCH_FN(o_ch_cfg,      hk_ch_cfg);
    UNPATCH_FN(o_o2_res,      hk_o2_res);
    UNPATCH_FN(o_o2_len,      hk_o2_len);
    UNPATCH_FN(o_o2_rel,      hk_o2_rel);
    UNPATCH_FN(o_src_res,     hk_src_res);
    UNPATCH_FN(o_src_rel,     hk_src_rel);
    s_hooked = 0;
    pspSdkSetK1(k1);
}
#endif

void audio3d_force_off(void) {
    s_preset = AUDIO3D_OFF;
#ifndef NEXUS_HOST_SIM
    ++reset_epoch;
    if (!s_hooked && resolve_pspcap_bridge()) {
        s_ext_set(AUDIO3D_OFF);
    }
#endif
}

void audio3d_set_preset(int preset) {
    if (preset < 0) preset = 0;
    if (preset >= AUDIO3D_COUNT) preset = AUDIO3D_COUNT - 1;
    s_preset = preset;
#ifndef NEXUS_HOST_SIM
    if (preset == AUDIO3D_OFF) ++reset_epoch;
    if (!s_hooked && resolve_pspcap_bridge()) s_ext_set(preset);
#endif
}

int audio3d_get_preset(void) {
    return s_preset;
}

uint32_t audio3d_get_hits(void) {
#ifndef NEXUS_HOST_SIM
    if (!s_hooked && s_ext_hits && resolve_pspcap_bridge()) return s_ext_hits();
#endif
    return s_hits;
}

const char *audio3d_preset_name(int preset) {
    switch (preset) {
    case AUDIO3D_HEADPHONES:  return "3D Headphones";
    case AUDIO3D_SPEAKERS:    return "Wide Speakers";
    case AUDIO3D_CONCERT:     return "Concert Hall 3D";
    case AUDIO3D_NIGHT_BOOST: return "Night Boost";
    default:                  return "OFF";
    }
}
