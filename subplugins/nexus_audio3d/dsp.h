#pragma once
#include <stdint.h>
#include <string.h>

typedef enum {
    AUDIO3D_OFF         = 0,
    AUDIO3D_HEADPHONES  = 1,
    AUDIO3D_SPEAKERS    = 2,
    AUDIO3D_CONCERT     = 3,
    AUDIO3D_NIGHT_BOOST = 4,
    AUDIO3D_COUNT       = 5
} Audio3DPreset;

#define A3D_MAX_FRAMES 2048
#define A3D_NUM_STREAMS 9
#define A3D_ITD_LEN 32
#define A3D_ITD_MASK (A3D_ITD_LEN - 1)
#define A3D_REV_LEN 512
#define A3D_REV_MASK (A3D_REV_LEN - 1)
#define A3D_AP1_LEN 89
#define A3D_AP2_LEN 127

typedef struct {
    int16_t  itd[A3D_ITD_LEN][2];
    uint32_t itd_pos;
    int32_t  shadow[2];
    int32_t  low[2];
    int32_t  side_lp;
    int32_t  env;
    int32_t  gain_smooth;
    uint16_t frames;
    uint8_t  stereo;
    uint8_t  known;
    uint32_t seq;
} AudioStreamState;

typedef struct {
    int16_t  er[A3D_REV_LEN][2];
    int16_t  ap1[A3D_AP1_LEN][2];
    int16_t  ap2[A3D_AP2_LEN][2];
    uint32_t er_pos;
    uint16_t ap1_pos;
    uint16_t ap2_pos;
    int32_t  damp[2];
    int      owner_ch;
} ReverbTank;

typedef struct {
    AudioStreamState streams[A3D_NUM_STREAMS];
    ReverbTank       tanks[2];
    volatile int     preset;
    int              last_preset;
    volatile uint32_t hits;
} Audio3DEngine;

static inline void a3d_reset_stream(Audio3DEngine *eng, int idx, int keep_meta) {
    uint16_t fr = eng->streams[idx].frames;
    uint8_t  st = eng->streams[idx].stereo;
    uint8_t  kn = eng->streams[idx].known;
    uint32_t sq = eng->streams[idx].seq;
    memset(&eng->streams[idx], 0, sizeof(AudioStreamState));
    eng->streams[idx].gain_smooth = 16384;
    if (keep_meta) {
        eng->streams[idx].frames = fr;
        eng->streams[idx].stereo = st;
        eng->streams[idx].known  = kn;
        eng->streams[idx].seq    = sq;
    } else {
        eng->streams[idx].stereo = 1;
    }
}

static inline void a3d_reset_tanks(Audio3DEngine *eng) {
    memset(eng->tanks, 0, sizeof(eng->tanks));
    eng->tanks[0].owner_ch = 8;
    eng->tanks[1].owner_ch = -1;
}

static inline void a3d_reset_all(Audio3DEngine *eng) {
    for (int i = 0; i < A3D_NUM_STREAMS; i++) a3d_reset_stream(eng, i, 0);
    a3d_reset_tanks(eng);
    eng->last_preset = -1;
}

static inline ReverbTank *a3d_acquire_tank(Audio3DEngine *eng, int ch, int frames) {
    if (ch == 8) return &eng->tanks[0];
    if (frames < 256) return NULL;
    if (eng->tanks[1].owner_ch == ch) return &eng->tanks[1];
    if (eng->tanks[1].owner_ch == -1 || !eng->streams[eng->tanks[1].owner_ch].known) {
        memset(&eng->tanks[1], 0, sizeof(ReverbTank));
        eng->tanks[1].owner_ch = ch;
        return &eng->tanks[1];
    }
    return NULL;
}

static inline int16_t a3d_soft_limit(int32_t x) {
    uint32_t a = (x < 0) ? (0u - (uint32_t)x) : (uint32_t)x;
    if (a > 26214u) {
        uint32_t d = a - 26214u;
        if (d > 262144u) d = 262144u;
        a = 26214u + (d * 6553u) / (6553u + d);
    }
    return (int16_t)((x < 0) ? -(int32_t)a : (int32_t)a);
}

static inline void a3d_allpass(ReverbTank *tk, int32_t in_l, int32_t in_r,
                               int32_t *out_l, int32_t *out_r) {
    uint32_t p1 = tk->ap1_pos;
    int32_t d1_l = tk->ap1[p1][0], d1_r = tk->ap1[p1][1];
    int32_t v1_l = in_l + (d1_l >> 1);
    int32_t v1_r = in_r + (d1_r >> 1);
    tk->ap1[p1][0] = a3d_soft_limit(v1_l);
    tk->ap1[p1][1] = a3d_soft_limit(v1_r);
    int32_t y1_l = d1_l - (v1_l >> 1);
    int32_t y1_r = d1_r - (v1_r >> 1);
    if (++p1 >= A3D_AP1_LEN) p1 = 0;
    tk->ap1_pos = (uint16_t)p1;

    uint32_t p2 = tk->ap2_pos;
    int32_t d2_l = tk->ap2[p2][0], d2_r = tk->ap2[p2][1];
    int32_t v2_l = y1_l + (d2_l >> 1);
    int32_t v2_r = y1_r + (d2_r >> 1);
    tk->ap2[p2][0] = a3d_soft_limit(v2_l);
    tk->ap2[p2][1] = a3d_soft_limit(v2_r);
    *out_l = d2_l - (v2_l >> 1);
    *out_r = d2_r - (v2_r >> 1);
    if (++p2 >= A3D_AP2_LEN) p2 = 0;
    tk->ap2_pos = (uint16_t)p2;
}

static inline void a3d_process_block(Audio3DEngine *eng, int ch, int16_t *pcm,
                                     int frames, int stereo, uint32_t seq) {
    int preset = eng->preset;
    if (preset == AUDIO3D_OFF || !pcm || ch < 0 || ch >= A3D_NUM_STREAMS ||
        !stereo || frames <= 0 || frames > A3D_MAX_FRAMES) return;

    AudioStreamState *st = &eng->streams[ch];
    if (!st->known || st->seq != seq || st->frames != (uint16_t)frames) {
        a3d_reset_stream(eng, ch, 0);
        if (ch == 8) memset(&eng->tanks[0], 0, sizeof(ReverbTank));
        else if (eng->tanks[1].owner_ch == ch) eng->tanks[1].owner_ch = -1;
        st->frames = (uint16_t)frames;
        st->stereo = 1;
        st->known = 1;
        st->seq = seq;
    }

    if (preset != eng->last_preset) {
        for (int i = 0; i < A3D_NUM_STREAMS; i++) a3d_reset_stream(eng, i, 1);
        a3d_reset_tanks(eng);
        eng->last_preset = preset;
    }

    ReverbTank *tk = (preset == AUDIO3D_HEADPHONES || preset == AUDIO3D_CONCERT)
                     ? a3d_acquire_tank(eng, ch, frames) : NULL;

    for (int i = 0; i < frames; i++) {
        int32_t raw_l = pcm[i * 2];
        int32_t raw_r = pcm[i * 2 + 1];
        int32_t l = (raw_l * 13000) >> 14;
        int32_t r = (raw_r * 13000) >> 14;

        uint32_t ipos = st->itd_pos;
        st->itd[ipos][0] = (int16_t)l;
        st->itd[ipos][1] = (int16_t)r;

        st->low[0] += (l - st->low[0]) >> 6;
        st->low[1] += (r - st->low[1]) >> 6;
        int32_t sub_mono = (st->low[0] + st->low[1]) >> 1;

        if (preset == AUDIO3D_HEADPHONES) {
            int32_t mid  = (l + r) >> 1;
            int32_t side = (l - r) >> 1;
            st->side_lp += (side - st->side_lp) >> 5;
            int32_t side_hf = side - st->side_lp;
            int32_t wide_side = st->side_lp + ((side_hf * 224) >> 7);
            l = mid + wide_side;
            r = mid - wide_side;

            uint32_t itd_idx = (ipos - 26u) & A3D_ITD_MASK;
            st->shadow[0] += (st->itd[itd_idx][1] - st->shadow[0]) >> 3;
            st->shadow[1] += (st->itd[itd_idx][0] - st->shadow[1]) >> 3;
            l += (st->shadow[0] * 56) >> 8;
            r += (st->shadow[1] * 56) >> 8;

            if (tk) {
                uint32_t rp = tk->er_pos;
                int32_t tap_l = (tk->er[(rp - 311u) & A3D_REV_MASK][0]
                               + tk->er[(rp - 587u) & A3D_REV_MASK][1]
                               - tk->er[(rp - 929u) & A3D_REV_MASK][0]) / 3;
                int32_t tap_r = (tk->er[(rp - 337u) & A3D_REV_MASK][1]
                               + tk->er[(rp - 619u) & A3D_REV_MASK][0]
                               - tk->er[(rp - 967u) & A3D_REV_MASK][1]) / 3;
                tk->damp[0] += (tap_l - tk->damp[0]) >> 2;
                tk->damp[1] += (tap_r - tk->damp[1]) >> 2;

                int32_t diff_l, diff_r;
                a3d_allpass(tk, tk->damp[0], tk->damp[1], &diff_l, &diff_r);

                tk->er[rp][0] = a3d_soft_limit(l + (diff_r >> 3));
                tk->er[rp][1] = a3d_soft_limit(r + (diff_l >> 3));
                tk->er_pos = (rp + 1u) & A3D_REV_MASK;

                l += (diff_l * 72) >> 8;
                r += (diff_r * 72) >> 8;
            }
            l += (sub_mono * 76) >> 8;
            r += (sub_mono * 76) >> 8;

        } else if (preset == AUDIO3D_SPEAKERS) {
            int32_t mid  = (l + r) >> 1;
            int32_t side = (l - r) >> 1;
            st->side_lp += (side - st->side_lp) >> 5;
            int32_t side_hf = side - st->side_lp;

            uint32_t xtc_idx = (ipos - 6u) & A3D_ITD_MASK;
            int32_t xtc_l = st->itd[xtc_idx][1] - st->low[1];
            int32_t xtc_r = st->itd[xtc_idx][0] - st->low[0];

            l = mid + st->side_lp + ((side_hf * 240) >> 7) - ((xtc_l * 84) >> 8);
            r = mid - st->side_lp - ((side_hf * 240) >> 7) - ((xtc_r * 84) >> 8);

            l += (st->low[0] * 92) >> 8;
            r += (st->low[1] * 92) >> 8;
            l = (l * 304) >> 8;
            r = (r * 304) >> 8;

        } else if (preset == AUDIO3D_CONCERT) {
            int32_t mid  = (l + r) >> 1;
            int32_t side = (l - r) >> 1;
            st->side_lp += (side - st->side_lp) >> 5;
            int32_t side_hf = side - st->side_lp;
            l = mid + st->side_lp + ((side_hf * 208) >> 7);
            r = mid - st->side_lp - ((side_hf * 208) >> 7);

            if (tk) {
                uint32_t rp = tk->er_pos;
                int32_t tap_l = (tk->er[(rp - 389u) & A3D_REV_MASK][0]
                               + tk->er[(rp - 673u) & A3D_REV_MASK][1]
                               + tk->er[(rp - 997u) & A3D_REV_MASK][0]) / 3;
                int32_t tap_r = (tk->er[(rp - 419u) & A3D_REV_MASK][1]
                               + tk->er[(rp - 709u) & A3D_REV_MASK][0]
                               + tk->er[(rp - 1019u) & A3D_REV_MASK][1]) / 3;
                tk->damp[0] += (tap_l - tk->damp[0]) >> 2;
                tk->damp[1] += (tap_r - tk->damp[1]) >> 2;

                int32_t diff_l, diff_r;
                a3d_allpass(tk, tk->damp[0], tk->damp[1], &diff_l, &diff_r);

                tk->er[rp][0] = a3d_soft_limit(l + ((diff_r * 112) >> 8));
                tk->er[rp][1] = a3d_soft_limit(r + ((diff_l * 112) >> 8));
                tk->er_pos = (rp + 1u) & A3D_REV_MASK;

                l += (diff_l * 148) >> 8;
                r += (diff_r * 148) >> 8;
            }
            l += (sub_mono * 72) >> 8;
            r += (sub_mono * 72) >> 8;

        } else if (preset == AUDIO3D_NIGHT_BOOST) {
            int32_t al = raw_l < 0 ? -raw_l : raw_l;
            int32_t ar = raw_r < 0 ? -raw_r : raw_r;
            int32_t pk = al > ar ? al : ar;
            if (pk > st->env) st->env += (pk - st->env) >> 4;
            else st->env -= (st->env - pk + 2047) >> 11;
            int32_t env = st->env;
            int32_t target = (env > 4500) ? (4500 + ((env - 4500) >> 2)) : env;
            int32_t desired_g = (env > 64) ? ((target * 28672) / env) : 28672;
            if (desired_g > 30720) desired_g = 30720;
            st->gain_smooth += (desired_g - st->gain_smooth) >> 5;

            l = (raw_l * st->gain_smooth) >> 14;
            r = (raw_r * st->gain_smooth) >> 14;
        }

        st->itd_pos = (ipos + 1u) & A3D_ITD_MASK;
        pcm[i * 2]     = a3d_soft_limit(l);
        pcm[i * 2 + 1] = a3d_soft_limit(r);
    }
    eng->hits++;
}

static inline const char *a3d_preset_name(int preset) {
    switch (preset) {
    case AUDIO3D_HEADPHONES:  return "3D Headphones";
    case AUDIO3D_SPEAKERS:    return "Wide Speakers";
    case AUDIO3D_CONCERT:     return "Concert Hall 3D";
    case AUDIO3D_NIGHT_BOOST: return "Night Boost";
    default:                  return "OFF";
    }
}
