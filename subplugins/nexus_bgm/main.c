#include "../client.h"
#include "pcm.h"
#include "helix/mp3dec.h"
#include <pspaudio.h>
#include <pspctrl.h>
#include <pspsysmem.h>
#include <psputils.h>

enum { BLOCK = 2304, MP3_INBUF = 32768, MP3_PCM_SAMPS = MAX_NGRAN * MAX_NCHAN * MAX_NSAMP };
enum { ORDER_LOOP = 0, ORDER_SHUF = 1, ORDER_REP1 = 2, ORDER_COUNT = 3 };
enum { BGM_OK = 0, BGM_ERR = -1, BGM_CONFLICT = -2, BGM_CANCEL = -3 };

/* Pure fixed-point software WAV/MP3 playback via sceAudioOutputBlocking.
 * Zero float/FPU, zero sceUtilityLoadModule, zero sceMp3 / Media Engine conflicts. */
#define BGM_ENABLE_CHECKPOINT 0
#define BGM_MAGIC 0x4D47424Eu
#define BGM_VER   1u
#define BGM_PATH_LEN 256

typedef struct {
    short out[2][BLOCK * 2];
    union {
        uint8_t wav[2048];
        struct {
            uint8_t raw[MP3_INBUF];
            short   pcm[MP3_PCM_SAMPS];
        } mp;
    };
} Buffers;

typedef struct {
    Buffers *buf;
    int channel;
    unsigned fill, bank, generation, checked;
    Resampler mixer;
    int used_resampler;
    const char *error;
    int conflict;
    uint32_t sample_pos;
} Stream;

static char diag_err[32];

#define SET_ERR(s, ...) do { snprintf(diag_err, sizeof(diag_err), __VA_ARGS__); (s)->error = diag_err; } while (0)

typedef struct {
    uint32_t magic;
    uint32_t version;
    uint32_t seq;
    uint32_t sample_pos;
    uint32_t volume;
    uint32_t order_mode;
    uint32_t was_playing;
    char     path[BGM_PATH_LEN];
    uint32_t crc;
} BgmCheckpoint;

static volatile int running, playing, paused_conflict;
static volatile int volume = 35, order_mode = ORDER_LOOP;
static volatile unsigned generation = 1;
static volatile int step_dir = 0; /* -1 prev, +1 next, 0 current/next */
static volatile int jump_to_idx = -1;
static volatile int rescan_req = 1;
static volatile uint8_t cur_progress_pct = 0;
static volatile int toast_req = 0;
static volatile int save_dirty = 0;

#define BGM_CACHE_MAX 64
static char     pl_names[BGM_CACHE_MAX][28];
static uint16_t pl_count = 0;
static uint16_t pl_playing_idx = 0;
static uint16_t pl_cursor_idx = 0;
static uint16_t pl_scroll_top = 0;
static int (*s_reg_drawer)(const NexusBgmDrawer *) = NULL;

static int thread = -1;
static char track_name[40];
static char cur_path[BGM_PATH_LEN];
static uint32_t cur_sample_pos = 0;
static uint32_t ckpt_seq __attribute__((unused)) = 0;
static uint32_t shuf_rng = 0x517CC1B7u;
static unsigned old_pad = 0;

#if BGM_ENABLE_CHECKPOINT
static uint32_t fnv1a(const void *data, unsigned len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void state_path(int slot, char out[64]) {
    snprintf(out, 64, "%s/seplugins/nexus_bgm_%c.bin",
             nx_hw.storage[0] ? nx_hw.storage : "ms0:", slot ? 'b' : 'a');
}

static void save_checkpoint(void) {
    BgmCheckpoint c;
    memset(&c, 0, sizeof(c));
    int irq = sceKernelCpuSuspendIntr();
    c.magic       = BGM_MAGIC;
    c.version     = BGM_VER;
    c.seq         = ++ckpt_seq;
    c.sample_pos  = cur_sample_pos;
    c.volume      = (uint32_t)volume;
    c.order_mode  = (uint32_t)order_mode;
    c.was_playing = playing ? 1u : 0u;
    memcpy(c.path, cur_path, sizeof(c.path));
    sceKernelCpuResumeIntr(irq);
    c.crc = fnv1a(&c, (unsigned)(sizeof(c) - sizeof(c.crc)));

    char fname[64];
    state_path((int)(c.seq & 1u), fname);
    u32 k1 = pspSdkSetK1(0);
    int fd = sceIoOpen(fname, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0666);
    if (fd >= 0) {
        sceIoWrite(fd, &c, sizeof(c));
        sceIoClose(fd);
    }
    pspSdkSetK1(k1);
}

static int load_checkpoint(BgmCheckpoint *out) {
    BgmCheckpoint best;
    int found = 0;
    memset(&best, 0, sizeof(best));
    u32 k1 = pspSdkSetK1(0);
    for (int s = 0; s < 2; s++) {
        char fname[64];
        BgmCheckpoint tmp;
        state_path(s, fname);
        int fd = sceIoOpen(fname, PSP_O_RDONLY, 0);
        if (fd < 0) continue;
        int n = sceIoRead(fd, &tmp, sizeof(tmp));
        sceIoClose(fd);
        if (n != (int)sizeof(tmp)) continue;
        if (tmp.magic != BGM_MAGIC || tmp.version != BGM_VER) continue;
        if (tmp.volume > 100u || tmp.order_mode >= ORDER_COUNT) continue;
        tmp.path[BGM_PATH_LEN - 1] = 0;
        if (tmp.crc != fnv1a(&tmp, (unsigned)(sizeof(tmp) - sizeof(tmp.crc)))) continue;
        if (!found || (int32_t)(tmp.seq - best.seq) > 0) {
            best = tmp;
            found = 1;
        }
    }
    pspSdkSetK1(k1);
    if (found) {
        *out = best;
        ckpt_seq = best.seq;
    }
    return found;
}
#else
static void save_checkpoint(void) {}
static int load_checkpoint(BgmCheckpoint *out) { (void)out; return 0; }
#endif

static const char *order_label(int m, int lang) {
    if (m == ORDER_SHUF) return lang == 1 ? "Случайно" : lang == 2 ? "シャッフル" : "Shuffle";
    if (m == ORDER_REP1) return lang == 1 ? "Повтор 1" : lang == 2 ? "1曲リピート" : "Repeat 1";
    return lang == 1 ? "По кругу" : lang == 2 ? "リピート全曲" : "Loop All";
}

static void change(int cmd, int delta) {
    int irq = sceKernelCpuSuspendIntr();
    if (cmd == 0) {
        playing = !playing;
        paused_conflict = 0;
        toast_req = 1;
    } else if (cmd == 1) {
        step_dir = delta < 0 ? -1 : 1;
        ++generation;
        playing = 1;
        paused_conflict = 0;
        toast_req = 2;
    } else if (cmd == 2) {
        order_mode = (order_mode + ORDER_COUNT + (delta < 0 ? -1 : 1)) % ORDER_COUNT;
        toast_req = 3;
    } else if (cmd == 3) {
        int v = volume + 5 * delta;
        volume = v < 0 ? 0 : v > 100 ? 100 : v;
    }
    save_dirty = 1;
    sceKernelCpuResumeIntr(irq);
}

static void keys(void) {
    SceCtrlData pad;
    u32 k1 = pspSdkSetK1(0);
    int rc = sceCtrlPeekBufferPositive(&pad, 1);
    pspSdkSetK1(k1);
    if (rc <= 0) return;
    unsigned b = pad.Buttons, press = b & ~old_pad;
    old_pad = b;
    /* NOTE + D-pad/Cross quick controls (ignore SELECT/L/R so menu combo NOTE+SELECT never collides). */
    if (nx_paused() || (b & (PSP_CTRL_HOLD | PSP_CTRL_SELECT | PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER))) return;
    if (!(b & PSP_CTRL_NOTE)) return;
    if (press & PSP_CTRL_LEFT)       change(1, -1);
    else if (press & PSP_CTRL_RIGHT) change(1, 1);
    else if (press & PSP_CTRL_CROSS) change(0, 0);
    else if (press & PSP_CTRL_UP)    change(3, 1);
    else if (press & PSP_CTRL_DOWN)  change(3, -1);
}

static int is_media_conflict(void) {
    /* Pause cleanly when VSH video player or Sony Music player owns Media Engine. */
    return sceKernelFindModuleByName("video_main_plugin_module") != NULL ||
           sceKernelFindModuleByName("video_plugin_module") != NULL ||
           sceKernelFindModuleByName("music_player_module") != NULL;
}

static void release_channel(Stream *s) {
    if (s->channel < 0) return;
    for (int i = 0; i < 32 && sceAudioGetChannelRestLen(s->channel) > 0; i++)
        sceKernelDelayThread(1000);
    sceAudioChRelease(s->channel);
    s->channel = -1;
}

static int submit(Stream *s) {
    for (;;) {
        keys();
        if (!running || generation != s->generation) { release_channel(s); return -1; }
        unsigned now = sceKernelGetSystemTimeLow();
        if (now - s->checked >= 1000000u) {
            s->checked = now;
            if (nx_refresh() < 0 || nx_hw.low_ram) { release_channel(s); s->error = "Low RAM"; return -1; }
            if (is_media_conflict()) { release_channel(s); s->conflict = 1; return -1; }
        }
        if (playing && !nx_paused()) break;
        release_channel(s);
        sceKernelDelayThread(20000);
    }
    if (s->channel < 0) {
        s->channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, BLOCK, PSP_AUDIO_FORMAT_STEREO);
        if (s->channel < 0) { s->conflict = 1; return -1; }
    }
    short *p = s->buf->out[s->bank];
    while (s->fill < 2 * BLOCK) p[s->fill++] = 0;
    sceKernelDcacheWritebackRange(p, 2 * BLOCK * (unsigned)sizeof(short));
    int vol = volume * PSP_AUDIO_VOLUME_MAX / 100;
    int rc = sceAudioOutputPannedBlocking(s->channel, vol, vol, p);
    s->bank ^= 1;
    s->fill = 0;
    if (rc < 0) { SET_ERR(s, "AUD 0x%x", (unsigned)rc); s->conflict = 1; return -1; }
    return 0;
}

static int emit(void *ctx, int l, int r) {
    Stream *s = ctx;
    if (s->fill >= 2 * BLOCK) return -1;
    short *p = s->buf->out[s->bank];
    p[s->fill++] = (short)l;
    p[s->fill++] = (short)r;
    return s->fill == 2 * BLOCK ? submit(s) : 0;
}

static int bgm_direct_pcm(Stream *s, const short *pcm, unsigned frames) {
    while (frames > 0) {
        if (!running || s->generation != generation) return -1;
        if (s->fill >= 2u * BLOCK) {
            if (submit(s) < 0) return -1;
        }
        unsigned cap_frames = BLOCK - (s->fill / 2u);
        unsigned take = frames < cap_frames ? frames : cap_frames;
        memcpy(&s->buf->out[s->bank][s->fill], pcm, take * 2u * sizeof(short));
        s->fill += take * 2u;
        pcm += take * 2u;
        frames -= take;
        if (s->fill == 2u * BLOCK && submit(s) < 0) return -1;
    }
    return 0;
}

static int read_at(int fd, unsigned off, void *dst, unsigned n) {
    if (sceIoLseek32(fd, (int)off, PSP_SEEK_SET) != (int)off) return -1;
    return sceIoRead(fd, dst, n);
}

static int wave(Stream *s, int fd, unsigned n, uint32_t target_samples) {
    Pcm p;
    if (wave_header(&p, fd, n, read_at) < 0) return -1;
    unsigned frame_bytes = p.channels * (p.bits / 8u);
    uint32_t skip_samples = target_samples;
    uint32_t max_samples = frame_bytes ? (p.left / frame_bytes) : 0;
    if (skip_samples >= max_samples) skip_samples = 0;
    unsigned skip_bytes = skip_samples * frame_bytes;
    p.off  += skip_bytes;
    p.left -= skip_bytes;
    s->sample_pos = skip_samples;

    unsigned total_data = p.left + skip_bytes;
    if (sceIoLseek32(fd, (int)p.off, PSP_SEEK_SET) != (int)p.off) return -1;
    s->used_resampler = 1;
    while (p.left > 0 && running && s->generation == generation) {
        if (nx_paused()) { release_channel(s); sceKernelDelayThread(25000); continue; }
        unsigned want = p.left > sizeof s->buf->wav ? sizeof s->buf->wav : p.left;
        int got = sceIoRead(fd, s->buf->wav, want);
        if (got <= 0 || convert(&s->mixer, &p, s->buf->wav, (unsigned)got, emit, s) < 0) return -1;
        p.left -= (unsigned)got;
        s->sample_pos += (unsigned)got / frame_bytes;
        cur_sample_pos = s->sample_pos;
        if (total_data > 0u) {
            unsigned done = total_data - p.left;
            cur_progress_pct = (uint8_t)(((uint64_t)done * 100ULL) / total_data);
        }
    }
    return p.left ? -1 : 0;
}

static int mp3_soft(Stream *s, int fd, unsigned n, uint32_t target_samples, void *ws, size_t ws_size) {
    uint8_t tag[10];
    int start = 0;
    if (read_at(fd, 0, tag, 10) == 10) {
        int id3 = mp3_start(tag, n);
        if (id3 >= 0) start = id3;
    }
    if (sceIoLseek32(fd, start, PSP_SEEK_SET) != start) {
        SET_ERR(s, "MP3 seek err");
        return -1;
    }

    HMP3Decoder dec = MP3InitDecoderInPlace(ws, ws_size);
    if (!dec) {
        SET_ERR(s, "MP3 init err");
        return -1;
    }

    Buffers *b = s->buf;
    unsigned file_pos = (unsigned)start;
    unsigned char *read_ptr = b->mp.raw;
    int bytes_left = 0;
    int eof = 0;
    int decoded_any = 0;
    int bad_streak = 0;
    uint32_t decoded_samples = 0;
    unsigned skip_ticks = 0;

    while (running && generation == s->generation) {
        if (!eof && bytes_left < MAINBUF_SIZE) {
            if (nx_paused()) { release_channel(s); sceKernelDelayThread(25000); continue; }
            if (bytes_left > 0 && read_ptr != b->mp.raw) {
                memmove(b->mp.raw, read_ptr, (size_t)bytes_left);
            }
            read_ptr = b->mp.raw;
            unsigned want = (unsigned)(MP3_INBUF - bytes_left);
            if (want > n - file_pos) want = n - file_pos;
            if (want == 0u) {
                eof = 1;
            } else {
                int got = sceIoRead(fd, b->mp.raw + bytes_left, want);
                if (got <= 0) eof = 1;
                else {
                    bytes_left += got;
                    file_pos += (unsigned)got;
                }
            }
        }
        if (bytes_left <= 0) break;

        int off = MP3FindSyncWord(read_ptr, bytes_left);
        if (off < 0) {
            if (eof) break;
            b->mp.raw[0] = read_ptr[bytes_left - 1];
            read_ptr = b->mp.raw;
            bytes_left = 1;
            continue;
        }
        read_ptr += off;
        bytes_left -= off;

        if (!eof && bytes_left < MAINBUF_SIZE) {
            if (nx_paused()) { release_channel(s); sceKernelDelayThread(25000); continue; }
            if (read_ptr != b->mp.raw) {
                memmove(b->mp.raw, read_ptr, (size_t)bytes_left);
                read_ptr = b->mp.raw;
            }
            unsigned want = (unsigned)(MP3_INBUF - bytes_left);
            if (want > n - file_pos) want = n - file_pos;
            if (want == 0u) {
                eof = 1;
            } else {
                int got = sceIoRead(fd, b->mp.raw + bytes_left, want);
                if (got <= 0) eof = 1;
                else {
                    bytes_left += got;
                    file_pos += (unsigned)got;
                }
            }
        }

        unsigned char *before = read_ptr;
        int err = MP3Decode(dec, &read_ptr, &bytes_left, b->mp.pcm, 0);
        if (err == ERR_MP3_INDATA_UNDERFLOW || err == ERR_MP3_MAINDATA_UNDERFLOW) {
            if (eof) break;
            if (bytes_left >= MP3_INBUF && read_ptr == before) {
                read_ptr++;
                bytes_left--;
            }
            continue;
        }
        if (err != ERR_MP3_NONE) {
            if (++bad_streak > 64) {
                SET_ERR(s, "MP3 err %d", err);
                return -1;
            }
            if (read_ptr == before && bytes_left > 0) {
                read_ptr++;
                bytes_left--;
            }
            continue;
        }
        bad_streak = 0;

        MP3FrameInfo fi;
        MP3GetLastFrameInfo(dec, &fi);
        if (fi.outputSamps <= 0 || (fi.nChans != 1 && fi.nChans != 2) ||
            fi.samprate < 8000 || fi.samprate > 96000) {
            continue;
        }

        decoded_any = 1;
        unsigned got_frames = (unsigned)fi.outputSamps / (unsigned)fi.nChans;
        decoded_samples += got_frames;
        if (decoded_samples <= target_samples) {
            if ((++skip_ticks & 15u) == 0u) {
                keys();
                if (!playing) {
                    s->sample_pos = decoded_samples;
                    cur_sample_pos = decoded_samples;
                }
            }
            continue;
        }
        s->sample_pos = decoded_samples;
        cur_sample_pos = decoded_samples;
        if (n > (unsigned)start) {
            unsigned consumed = (file_pos > (unsigned)bytes_left) ? (file_pos - (unsigned)bytes_left) : (unsigned)start;
            unsigned rel = consumed > (unsigned)start ? (consumed - (unsigned)start) : 0u;
            unsigned span = n - (unsigned)start;
            unsigned pct = (unsigned)(((uint64_t)rel * 100ULL) / span);
            cur_progress_pct = (uint8_t)(pct > 100u ? 100u : pct);
        }

        if (fi.samprate == 44100 && fi.nChans == 2) {
            if (bgm_direct_pcm(s, b->mp.pcm, got_frames) < 0) return -1;
        } else {
            Pcm p = { .rate = (unsigned)fi.samprate, .channels = (unsigned)fi.nChans, .bits = 16 };
            s->used_resampler = 1;
            if (convert(&s->mixer, &p, (uint8_t *)b->mp.pcm, (unsigned)fi.outputSamps * 2u, emit, s) < 0)
                return -1;
        }
    }
    return (running && generation == s->generation && decoded_any) ? 0 : -1;
}

static int kind(const char *name) {
    size_t n = strlen(name);
    if (n <= 4 || name[n - 4] != '.') return 0;
    const char *p = name + n - 3;
    if ((p[0] | 32) == 'w' && (p[1] | 32) == 'a' && (p[2] | 32) == 'v') return 1;
    if ((p[0] | 32) == 'm' && (p[1] | 32) == 'p' && p[2] == '3') return 2;
    return 0;
}

typedef struct {
    int fd;
    char dir[192];
} ScanFrame;

static void format_track_title(const char *fname, char out[28]) {
    const char *base = fname;
    for (const char *p = fname; *p; ++p) if (*p == '/' || *p == ':') base = p + 1;
    size_t len = strlen(base);
    if (len > 4 && base[len - 4] == '.') len -= 4;
    if (len >= 27) len = 27;
    /* Keep valid UTF-8 boundary */
    while (len > 0 && (base[len] & 0xC0) == 0x80) len--;
    memcpy(out, base, len);
    out[len] = 0;
}

/* Iterative subfolder scan under MUSIC/ (max depth 3, 0 recursion, 0 malloc).
 * Optionally populates pl_names[] cache when fill_cache != 0. */
static unsigned scan_music_tree(const char *root, int want_idx, const char *match_path,
                                char out_path[BGM_PATH_LEN], int *out_fmt, int *matched_idx,
                                int fill_cache) {
    ScanFrame stack[3];
    int sp = 0;
    unsigned total = 0;
    if (out_path) out_path[0] = 0;
    if (out_fmt) *out_fmt = 0;
    if (matched_idx) *matched_idx = -1;

    snprintf(stack[0].dir, sizeof(stack[0].dir), "%s", root);
    stack[0].fd = sceIoDopen(stack[0].dir);
    if (stack[0].fd < 0) return 0;

    while (sp >= 0 && running) {
        SceIoDirent e;
        memset(&e, 0, sizeof(e));
        if (sceIoDread(stack[sp].fd, &e) <= 0) {
            sceIoDclose(stack[sp].fd);
            sp--;
            continue;
        }
        e.d_name[sizeof(e.d_name) - 1] = 0;
        if (e.d_name[0] == '.') continue;

        char full[BGM_PATH_LEN];
        int flen = snprintf(full, sizeof(full), "%s/%s", stack[sp].dir, e.d_name);
        if (flen <= 0 || flen >= (int)sizeof(full)) continue;

        if (FIO_S_ISDIR(e.d_stat.st_mode)) {
            if (sp + 1 < 3 && flen < (int)sizeof(stack[0].dir)) {
                int dfd = sceIoDopen(full);
                if (dfd >= 0) {
                    sp++;
                    snprintf(stack[sp].dir, sizeof(stack[sp].dir), "%s", full);
                    stack[sp].fd = dfd;
                }
            }
            continue;
        }
        int k = kind(e.d_name);
        if (!k) continue;

        if (fill_cache && total < BGM_CACHE_MAX) {
            char tmp_title[28];
            format_track_title(e.d_name, tmp_title);
            int irq = sceKernelCpuSuspendIntr();
            memcpy(pl_names[total], tmp_title, sizeof(pl_names[0]));
            sceKernelCpuResumeIntr(irq);
        }
        if (match_path && matched_idx && *matched_idx < 0 && strcmp(full, match_path) == 0) {
            *matched_idx = (int)total;
        }
        if ((total == 0 && want_idx >= 0) || (int)total == want_idx) {
            if (out_path) memcpy(out_path, full, (size_t)flen + 1u);
            if (out_fmt) *out_fmt = k;
        }
        total++;
    }
    while (sp >= 0) { sceIoDclose(stack[sp].fd); sp--; }
    return total;
}

static unsigned find_track_ex(unsigned *index, const char *match_path, char out_path[BGM_PATH_LEN],
                              int *out_fmt, int *matched_idx, int fill_cache) {
    char root[32];
    const char *dev = nx_hw.storage[0] ? nx_hw.storage : "ms0:";
    snprintf(root, sizeof(root), "%s/MUSIC", dev);
    unsigned total = scan_music_tree(root, (int)*index, match_path, out_path, out_fmt, matched_idx, fill_cache);
    if (!total && nx_hw.model == 5) {
        snprintf(root, sizeof(root), "%s/MUSIC", dev[0] == 'e' ? "ms0:" : "ef0:");
        total = scan_music_tree(root, (int)*index, match_path, out_path, out_fmt, matched_idx, fill_cache);
    }
    if (fill_cache) {
        int irq = sceKernelCpuSuspendIntr();
        pl_count = (uint16_t)(total > BGM_CACHE_MAX ? BGM_CACHE_MAX : total);
        if (pl_count == 0) {
            pl_cursor_idx = 0;
            pl_scroll_top = 0;
        } else {
            if (pl_cursor_idx >= pl_count) pl_cursor_idx = (uint16_t)(pl_count - 1u);
            if (pl_scroll_top > pl_cursor_idx) pl_scroll_top = pl_cursor_idx;
        }
        sceKernelCpuResumeIntr(irq);
    }
    if (total && *index >= total) *index = 0;
    return total;
}

static unsigned find_track(unsigned *index, const char *match_path, char out_path[BGM_PATH_LEN], int *out_fmt, int *matched_idx) {
    return find_track_ex(index, match_path, out_path, out_fmt, matched_idx, 0);
}

static void set_short_name(const char *path) {
    const char *base = path;
    for (const char *p = path; *p; ++p) if (*p == '/' || *p == ':') base = p + 1;
    unsigned len = 0, glyphs = 0;
    while (base[len] && len < sizeof(track_name) - 1u) {
        if ((base[len] & 0xc0) != 0x80 && ++glyphs > 19u) break;
        ++len;
    }
    while (len && (base[len] & 0xc0) == 0x80) --len;
    int irq = sceKernelCpuSuspendIntr();
    memcpy(track_name, base, len);
    track_name[len] = 0;
    sceKernelCpuResumeIntr(irq);
}

static int play_track(const char *path, int format, unsigned gen, uint32_t target_samples, const char **problem) {
    if (is_media_conflict()) return BGM_CONFLICT;
    int fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) { *problem = "Cannot open track"; return BGM_ERR; }

    int block = -1, rc = BGM_ERR;
    SceOff n = sceIoLseek(fd, 0, PSP_SEEK_END);
    if (n > 0 && n <= 0x7fffffff && (format == 1 || format == 2)) {
        unsigned buf_bytes = (format == 1 ? offsetof(Buffers, wav) + 2048u : sizeof(Buffers));
        unsigned ws_off = (buf_bytes + 63u) & ~63u;
        size_t ws_bytes = (format == 2) ? MP3DecoderMemSize() : 0u;
        unsigned total_bytes = ws_off + (unsigned)ws_bytes + 63u;
        unsigned guard = nx_hw.ram_mb == 32 ? 128u * 1024u : 64u * 1024u;
        if (!nx_hw.low_ram && nx_hw.free_ram > total_bytes + guard)
            block = sceKernelAllocPartitionMemory(2, "NexusBgm", PSP_SMEM_High, total_bytes, NULL);
        void *base = block < 0 ? NULL : sceKernelGetBlockHeadAddr(block);
        if (!base) {
            *problem = "Low RAM";
        } else {
            Buffers *b = (Buffers *)(((uintptr_t)base + 63u) & ~(uintptr_t)63u);
            void *ws = (uint8_t *)b + ws_off;
            memset(b, 0, buf_bytes);
            Stream s = { .buf = b, .channel = -1, .generation = gen, .sample_pos = target_samples };
            int dec = (format == 1)
                ? wave(&s, fd, (unsigned)n, target_samples)
                : mp3_soft(&s, fd, (unsigned)n, target_samples, ws, ws_bytes);
            if (dec == 0 && !s.conflict && running && generation == gen) {
                if ((!s.used_resampler || finish(&s.mixer, emit, &s) == 0) &&
                    (!s.fill || submit(&s) == 0)) dec = 0;
                else dec = -1;
            }
            release_channel(&s);
            if (s.conflict) rc = BGM_CONFLICT;
            else if (dec == 0) rc = BGM_OK;
            else if (!running || generation != gen) rc = BGM_CANCEL;
            else {
                rc = BGM_ERR;
                if (s.error) *problem = s.error;
            }
        }
    }
    if (block >= 0) sceKernelFreePartitionMemory(block);
    sceIoClose(fd);
    return rc;
}

static unsigned pick_next_index(unsigned cur, unsigned total, int dir, int mode) {
    if (total <= 1u) return 0u;
    if (dir == 0 && mode == ORDER_REP1) return cur;
    if (mode == ORDER_SHUF) {
        shuf_rng = (shuf_rng * 1664525u + 1013904223u) ^ sceKernelGetSystemTimeLow();
        unsigned step = 1u + (shuf_rng % (total - 1u));
        return (cur + step) % total;
    }
    if (dir < 0) return (cur + total - 1u) % total;
    return (cur + 1u) % total;
}

static void handle_pending_toasts(void) {
    int irq = sceKernelCpuSuspendIntr();
    int tr = toast_req;
    toast_req = 0;
    int is_play = playing;
    int om = order_mode;
    int dirty = save_dirty;
    save_dirty = 0;
    sceKernelCpuResumeIntr(irq);

    if (tr == 1) {
        nx_toast("BGM", is_play ? (track_name[0] ? track_name : "Playing") : "Paused", 0xff50ccffu);
    } else if (tr == 3) {
        nx_toast("BGM ORDER", order_label(om, (int)nx_hw.lang), 0xff50ccffu);
    }
    if (dirty && !is_play) save_checkpoint();
}

static int worker(SceSize size, void *args) {
    (void)size; (void)args;
    unsigned index = 0;
    uint32_t resume_samples = 0;

    BgmCheckpoint cp;
    if (load_checkpoint(&cp)) {
        volume     = (int)cp.volume;
        order_mode = (int)cp.order_mode;
        char dummy[BGM_PATH_LEN];
        int fmt = 0, matched = -1;
        unsigned total = find_track(&index, cp.path, dummy, &fmt, &matched);
        if (total && matched >= 0) {
            index = (unsigned)matched;
            resume_samples = cp.sample_pos;
            cur_sample_pos = resume_samples;
            memcpy(cur_path, cp.path, sizeof(cur_path));
            set_short_name(cur_path);
        }
        /* Keep user in control on cold boot: never auto-blare at startup unless started. */
        playing = 0;
    }

    while (running) {
        keys();
        handle_pending_toasts();
        if (nx_paused()) {
            sceKernelDelayThread(30000);
            continue;
        }
        if (rescan_req) {
            rescan_req = 0;
            unsigned tmp_idx = index;
            find_track_ex(&tmp_idx, NULL, NULL, NULL, NULL, 1);
        }
        if (!playing) {
            paused_conflict = 0;
            sceKernelDelayThread(30000);
            continue;
        }
        if (is_media_conflict()) {
            paused_conflict = 1;
            sceKernelDelayThread(400000);
            continue;
        }

        unsigned gen = generation;
        int irq_j = sceKernelCpuSuspendIntr();
        int jmp = jump_to_idx;
        jump_to_idx = -1;
        int dir = step_dir;
        step_dir = 0;
        sceKernelCpuResumeIntr(irq_j);

        if (jmp >= 0) {
            index = (unsigned)jmp;
            resume_samples = 0;
            cur_progress_pct = 0;
        } else if (dir != 0) {
            char tmp[BGM_PATH_LEN];
            int dummy_fmt = 0;
            unsigned total = find_track(&index, NULL, tmp, &dummy_fmt, NULL);
            if (total) {
                index = pick_next_index(index, total, dir, order_mode);
                resume_samples = 0;
                cur_progress_pct = 0;
            }
        }

        if (nx_refresh() < 0 || nx_hw.low_ram) {
            playing = 0;
            paused_conflict = 0;
            nx_toast("BGM", "Low RAM", 0xff50ccffu);
            continue;
        }

        char path[BGM_PATH_LEN];
        int format = 0;
        unsigned total = find_track_ex(&index, NULL, path, &format, NULL, pl_count == 0);
        if (!total || !format) {
            playing = 0;
            paused_conflict = 0;
            nx_toast("BGM", "No WAV/MP3 in /MUSIC", 0xff50ccffu);
            continue;
        }

        pl_playing_idx = (uint16_t)index;
        memcpy(cur_path, path, sizeof(cur_path));
        set_short_name(cur_path);
        cur_sample_pos = resume_samples;
        if (toast_req == 2 || dir != 0 || jmp >= 0) {
            toast_req = 0;
            nx_toast("BGM", track_name, 0xff50ccffu);
        }
        save_checkpoint();

        const char *problem = "Unsupported track";
        int rc = play_track(path, format, gen, resume_samples, &problem);
        if (!running) break;

        if (rc == BGM_CONFLICT) {
            paused_conflict = 1;
            resume_samples = cur_sample_pos;
            save_checkpoint();
            sceKernelDelayThread(500000);
            continue;
        }
        paused_conflict = 0;

        if (generation != gen) continue; /* user pressed Prev/Next */
        if (rc == BGM_ERR) {
            playing = 0;
            resume_samples = 0;
            save_checkpoint();
            nx_toast("BGM", problem, 0xff50ccffu);
        } else if (rc == BGM_OK) {
            resume_samples = 0;
            cur_sample_pos = 0;
            index = pick_next_index(index, total, 0, order_mode);
            toast_req = 2;
        }
    }
    return 0;
}

static int drawer_get_state(NexusBgmDrawerState *out) {
    if (!out || out->size < sizeof(*out)) return -1;
    int irq = sceKernelCpuSuspendIntr();
    out->playing      = paused_conflict ? 2u : (playing ? 1u : 0u);
    out->bgm_vol      = (uint8_t)volume;
    out->order_mode   = (uint8_t)order_mode;
    out->progress_pct = cur_progress_pct;
    out->track_count  = pl_count;
    out->playing_idx  = pl_playing_idx;
    out->cursor_idx   = pl_cursor_idx;
    out->scroll_top   = pl_scroll_top;
    unsigned vis = 0;
    if (pl_scroll_top < pl_count) {
        vis = (unsigned)(pl_count - pl_scroll_top);
        if (vis > NX_BGM_VISIBLE_TRACKS) vis = NX_BGM_VISIBLE_TRACKS;
        for (unsigned i = 0; i < vis; i++) {
            memcpy(out->names[i], pl_names[pl_scroll_top + i], sizeof(out->names[i]));
        }
    }
    out->visible_count = (uint16_t)vis;
    memcpy(out->cur_title, track_name, sizeof(out->cur_title) < sizeof(track_name) ? sizeof(out->cur_title) - 1u : sizeof(track_name));
    out->cur_title[sizeof(out->cur_title) - 1u] = 0;
    sceKernelCpuResumeIntr(irq);
    return 0;
}

static int drawer_action(int act) {
    if (act == NX_BGM_ACT_OPEN) {
        int irq = sceKernelCpuSuspendIntr();
        if (pl_count > 0) {
            pl_cursor_idx = pl_playing_idx < pl_count ? pl_playing_idx : 0u;
            if (pl_cursor_idx < pl_scroll_top) pl_scroll_top = pl_cursor_idx;
            else if (pl_cursor_idx >= pl_scroll_top + NX_BGM_VISIBLE_TRACKS)
                pl_scroll_top = (uint16_t)(pl_cursor_idx - (NX_BGM_VISIBLE_TRACKS - 1u));
        }
        if (pl_count == 0) rescan_req = 1;
        sceKernelCpuResumeIntr(irq);
        return 0;
    }
    if (act == NX_BGM_ACT_LIST_UP) {
        int irq = sceKernelCpuSuspendIntr();
        if (pl_count > 0 && pl_cursor_idx > 0) {
            pl_cursor_idx--;
            if (pl_cursor_idx < pl_scroll_top) pl_scroll_top = pl_cursor_idx;
        }
        sceKernelCpuResumeIntr(irq);
        return 0;
    }
    if (act == NX_BGM_ACT_LIST_DOWN) {
        int ret = 1;
        int irq = sceKernelCpuSuspendIntr();
        if (pl_count > 0 && pl_cursor_idx + 1u < pl_count) {
            pl_cursor_idx++;
            if (pl_cursor_idx >= pl_scroll_top + NX_BGM_VISIBLE_TRACKS)
                pl_scroll_top = (uint16_t)(pl_cursor_idx - (NX_BGM_VISIBLE_TRACKS - 1u));
            ret = 0;
        }
        sceKernelCpuResumeIntr(irq);
        return ret;
    }
    if (act == NX_BGM_ACT_PLAY_CURSOR) {
        int irq = sceKernelCpuSuspendIntr();
        if (pl_count == 0) {
            rescan_req = 1;
            playing = 1;
        } else if (playing && pl_cursor_idx == pl_playing_idx) {
            playing = 0;
            paused_conflict = 0;
            toast_req = 1;
        } else {
            jump_to_idx = (int)pl_cursor_idx;
            pl_playing_idx = pl_cursor_idx;
            ++generation;
            playing = 1;
            paused_conflict = 0;
            cur_progress_pct = 0;
            toast_req = 2;
        }
        sceKernelCpuResumeIntr(irq);
        return 0;
    }
    if (act == NX_BGM_ACT_PLAY_PAUSE) { change(0, 0); return 0; }
    if (act == NX_BGM_ACT_PREV_TRACK) { change(1, -1); return 0; }
    if (act == NX_BGM_ACT_NEXT_TRACK) { change(1, 1); return 0; }
    if (act == NX_BGM_ACT_VOL_DOWN)   { change(3, -1); return 0; }
    if (act == NX_BGM_ACT_VOL_UP)     { change(3, 1); return 0; }
    if (act == NX_BGM_ACT_ORDER_PREV) { change(2, -1); return 0; }
    if (act == NX_BGM_ACT_ORDER_NEXT) { change(2, 1); return 0; }
    return -1;
}

static const NexusBgmDrawer s_bgm_drawer = {
    sizeof(NexusBgmDrawer), drawer_get_state, drawer_action
};

static int plugin_start(void) {
    running = 1;
    paused_conflict = 0;
    rescan_req = 1;
    s_reg_drawer = (int (*)(const NexusBgmDrawer *))nx_find("ProjectNexusCore", "NexusRuntime", NX_BGM_DRAWER_NID);
    if (s_reg_drawer) s_reg_drawer(&s_bgm_drawer);
    thread = sceKernelCreateThread("NexusBgm", worker, 0x12, 0x4000, 0, NULL);
    if (thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0) {
        if (s_reg_drawer) s_reg_drawer(NULL);
        running = 0;
        if (thread >= 0) sceKernelDeleteThread(thread);
        thread = -1;
        return -1;
    }
    return 0;
}

static int plugin_stop(void) {
    if (s_reg_drawer) s_reg_drawer(NULL);
    running = 0;
    return nx_stop_thread(&thread);
}

static int panel_action(int row, int action, int lang, char *label, unsigned label_size, char *value, unsigned value_size) {
    if ((unsigned)row >= 4) return -1;
    if (action != NX_PANEL_READ) {
        int d = (action == NX_PANEL_PREV) ? -1 : 1;
        if (row == 0) change(0, 0);
        else if (row == 1) change(1, d);
        else if (row == 2) change(2, d);
        else if (row == 3) change(3, d);
    }
    const char *name =
        row == 0 ? NX_TEXT(lang, "Play/Pause", "Пуск/Пауза", "さいせい") :
        row == 1 ? NX_TEXT(lang, "Track", "Трек", "きょく") :
        row == 2 ? NX_TEXT(lang, "Order", "Режим", "じゅんばん") :
                   NX_TEXT(lang, "Volume", "Громкость", "おんりょう");
    snprintf(label, label_size, "%s", name);
    if (row == 0) {
        snprintf(value, value_size, "%s",
                 paused_conflict ? "WAIT (Video)" : playing ? "PLAY" : "PAUSE");
    } else if (row == 1) {
        char copy[sizeof(track_name)];
        int irq = sceKernelCpuSuspendIntr();
        memcpy(copy, track_name, sizeof(copy));
        sceKernelCpuResumeIntr(irq);
        snprintf(value, value_size, "< %.18s >", copy[0] ? copy : "NOTE+SELECT");
    } else if (row == 2) {
        snprintf(value, value_size, "< %s >", order_label(order_mode, lang));
    } else {
        snprintf(value, value_size, "< %d%% >", volume);
    }
    return 0;
}

NX_PLUGIN("NexusBgm", "BGM", 4, NX_BOTH)
