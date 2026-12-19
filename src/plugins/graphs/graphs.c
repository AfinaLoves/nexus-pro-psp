#include "graphs.h"
#include <stdio.h>
#include <string.h>

#ifndef NEXUS_HOST_SIM
#include "../../core/ram_budget.h"
#include "../../core/bridge_internal.h"
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <psprtc.h>
#include <pspsdk.h>
#endif

typedef struct {
    GraphSample buf[GRAPH_POINTS];
    int head;
    int count;
} GraphRing;

typedef struct {
    uint32_t magic;      /* 0x5247584E "NXGR" */
    uint32_t version;    /* 1 */
    uint32_t yyyymmdd;   /* Validated RTC date (year >= 2020) */
    uint32_t crc32;      /* CRC32 of slots[] */
    GraphSample slots[GRAPH_DAY_SLOTS];
} GraphDayFile;

#define GRAPH_FILE_MAGIC   0x5247584Eu
#define GRAPH_FILE_VERSION 1u

typedef struct {
    GraphRing rings[GRAPH_SCALE_COUNT];
    GraphSample day_slots[GRAPH_DAY_SLOTS];
} GraphCache;
#ifdef NEXUS_HOST_SIM
static GraphCache host_cache;
#else
static int cache_uid = -1;
#endif
static GraphCache *cache;
#define s_rings (cache->rings)
#define s_day_slots (cache->day_slots)
static uint32_t s_day_yyyymmdd = 0;
static int s_day_rtc_ok = 0;
static int s_day_dirty  = 0;
static int s_day_last_slot = -1;
static int s_enabled;

typedef struct {
    uint32_t fps_sum;
    uint32_t ft_sum;
    uint32_t ma_sum;
    uint32_t mv_sum;
    uint32_t tmp_sum;
    uint32_t cpu_sum;
    int      n;
} GraphAcc;

static GraphAcc s_acc_min;
static GraphAcc s_acc_day;
static GraphAcc s_acc_slot;

#ifndef NEXUS_HOST_SIM
static const char *graph_path(void) {
    return nexus_storage()[0] == 'e' ? "ef0:/seplugins/nexus_graphs.bin" : NEXUS_GRAPHS_BIN;
}

static uint32_t calc_crc32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}
#endif

static int get_rtc_date_slot(uint32_t *out_ymd, int *out_slot) {
#ifndef NEXUS_HOST_SIM
    ScePspDateTime t;
    memset(&t, 0, sizeof(t));
    u32 k1 = pspSdkSetK1(0);
    int rc = sceRtcGetCurrentClockLocalTime(&t);
    pspSdkSetK1(k1);
    if (rc < 0 || t.year < 2020 || t.year > 2099 || t.month < 1 || t.month > 12 || t.day < 1 || t.day > 31) {
        return 0;
    }
    if (out_ymd)  *out_ymd  = (uint32_t)t.year * 10000u + (uint32_t)t.month * 100u + (uint32_t)t.day;
    int mins = (int)t.hour * 60 + (int)t.minute;
    int sl = mins / 20;
    if (sl < 0) sl = 0;
    if (sl >= GRAPH_DAY_SLOTS) sl = GRAPH_DAY_SLOTS - 1;
    if (out_slot) *out_slot = sl;
    return 1;
#else
    if (out_ymd)  *out_ymd  = 20261207u;
    if (out_slot) *out_slot = 36;
    return 1;
#endif
}

static void ring_push(GraphRing *r, const GraphSample *s) {
    r->buf[r->head] = *s;
    r->head = (r->head + 1) % GRAPH_POINTS;
    if (r->count < GRAPH_POINTS) r->count++;
}

int graphs_load_day(void) {
    if (!cache) return -1;
#ifndef NEXUS_HOST_SIM
    GraphDayFile s_df_io;
    uint32_t today = 0;
    int cur_slot = 0;
    if (!get_rtc_date_slot(&today, &cur_slot)) {
        s_day_rtc_ok = 0;
        return -1;
    }
    s_day_rtc_ok = 1;
    s_day_yyyymmdd = today;
    s_day_last_slot = cur_slot;

    u32 k1 = pspSdkSetK1(0);
    SceUID fd = sceIoOpen(graph_path(), PSP_O_RDONLY, 0);
    if (fd < 0) {
        pspSdkSetK1(k1);
        return -1;
    }
    int n = sceIoRead(fd, &s_df_io, sizeof(s_df_io));
    sceIoClose(fd);
    pspSdkSetK1(k1);

    if (n != (int)sizeof(s_df_io)) return -2;
    if (s_df_io.magic != GRAPH_FILE_MAGIC || s_df_io.version != GRAPH_FILE_VERSION) return -3;
    if (s_df_io.crc32 != calc_crc32(s_df_io.slots, sizeof(s_df_io.slots))) return -4;
    if (s_df_io.yyyymmdd != today) {
        /* New day: cleanly start fresh */
        memset(s_day_slots, 0, sizeof(s_day_slots));
        s_day_dirty = 0;
        return 1;
    }
    memcpy(s_day_slots, s_df_io.slots, sizeof(s_day_slots));
    s_day_dirty = 0;
    return 0;
#else
    s_day_rtc_ok = 1;
    s_day_yyyymmdd = 20261207u;
    return 0;
#endif
}

int graphs_save_day(void) {
#ifndef NEXUS_HOST_SIM
    GraphDayFile s_df_io;
    if (!s_enabled || !s_day_rtc_ok || !s_day_dirty || s_day_yyyymmdd < 20200101u) return 0;

    /* Flush current slot accumulator if we have samples */
    if (s_acc_slot.n > 0 && s_day_last_slot >= 0 && s_day_last_slot < GRAPH_DAY_SLOTS) {
        uint32_t d = (uint32_t)s_acc_slot.n;
        GraphSample *dst = &s_day_slots[s_day_last_slot];
        dst->fps       = (uint8_t)(s_acc_slot.fps_sum / d);
        dst->ft_ms     = (uint8_t)(s_acc_slot.ft_sum  / d);
        dst->drain_ma  = (uint16_t)(s_acc_slot.ma_sum / d);
        dst->batt_mv   = (uint16_t)(s_acc_slot.mv_sum / d);
        dst->temp_c    = (uint8_t)(s_acc_slot.tmp_sum / d);
        dst->cpu_10mhz = (uint8_t)(s_acc_slot.cpu_sum / d);
    }

    s_df_io.magic    = GRAPH_FILE_MAGIC;
    s_df_io.version  = GRAPH_FILE_VERSION;
    s_df_io.yyyymmdd = s_day_yyyymmdd;
    memcpy(s_df_io.slots, s_day_slots, sizeof(s_df_io.slots));
    s_df_io.crc32    = calc_crc32(s_df_io.slots, sizeof(s_df_io.slots));

    u32 k1 = pspSdkSetK1(0);
    SceUID fd = sceIoOpen(graph_path(), PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
        pspSdkSetK1(k1);
        return -1;
    }
    int w = sceIoWrite(fd, &s_df_io, sizeof(s_df_io));
    sceIoClose(fd);
    pspSdkSetK1(k1);
    if (w == (int)sizeof(s_df_io)) {
        s_day_dirty = 0;
        return 0;
    }
    return -2;
#else
    return 0;
#endif
}

void graphs_init(void) {
    if (cache) return;
#ifdef NEXUS_HOST_SIM
    cache = &host_cache;
#else
    cache = ram_budget_alloc(1, "NexusGraphs", sizeof(*cache), &cache_uid);
    if (!cache) return;
#endif
    memset(cache, 0, sizeof(*cache));
    memset(&s_acc_min, 0, sizeof(s_acc_min));
    memset(&s_acc_day, 0, sizeof(s_acc_day));
    memset(&s_acc_slot, 0, sizeof(s_acc_slot));
    s_day_dirty = 0;
    s_day_last_slot = -1;
    s_enabled = 1;
    graphs_load_day();
}

void graphs_set_enabled(int enabled) {
#ifndef NEXUS_HOST_SIM
    if (ram_budget_low()) enabled = 0;
#endif
    if (enabled) {
        graphs_init();
    } else if (cache) {
#ifndef NEXUS_HOST_SIM
        if (!ram_budget_low()) graphs_save_day();
        ram_budget_release(&cache_uid);
#endif
        cache = NULL;
        s_enabled = 0;
    }
}

int graphs_is_enabled(void) {
    return s_enabled;
}

void graphs_push_1s(int fps, int ft_ms, int drain_ma, int batt_mv, int temp_c, int cpu_mhz) {
    if (!s_enabled) return;
    if (fps < 0) fps = 0;
    if (fps > 65) fps = 65;
    if (ft_ms < 0) ft_ms = 0;
    if (ft_ms > 60) ft_ms = 60;
    if (drain_ma < 0) drain_ma = -drain_ma;
    if (drain_ma > 1500) drain_ma = 1500;
    if (batt_mv < 0) batt_mv = 0;
    if (batt_mv > 5000) batt_mv = 5000;
    if (temp_c < 0) temp_c = 0;
    if (temp_c > 99) temp_c = 99;
    if (cpu_mhz < 0) cpu_mhz = 0;

    GraphSample s;
    s.fps       = (uint8_t)fps;
    s.ft_ms     = (uint8_t)ft_ms;
    s.drain_ma  = (uint16_t)drain_ma;
    s.batt_mv   = (uint16_t)batt_mv;
    s.temp_c    = (uint8_t)temp_c;
    s.cpu_10mhz = (uint8_t)(cpu_mhz / 10);

    ring_push(&s_rings[GRAPH_SCALE_1MIN], &s);

    /* Update persistent 24h RTC slot (checks RTC every 30s) */
    static int s_rtc_poll = 0;
    if (s_rtc_poll <= 0) {
        uint32_t ymd = 0;
        int sl = 0;
        if (get_rtc_date_slot(&ymd, &sl)) {
            if (s_day_rtc_ok && ymd != s_day_yyyymmdd) {
                memset(s_day_slots, 0, sizeof(s_day_slots));
                memset(&s_acc_slot, 0, sizeof(s_acc_slot));
            }
            s_day_rtc_ok = 1;
            s_day_yyyymmdd = ymd;
            if (sl != s_day_last_slot) {
                memset(&s_acc_slot, 0, sizeof(s_acc_slot));
                s_day_last_slot = sl;
            }
        }
        s_rtc_poll = 30;
    } else {
        s_rtc_poll--;
    }

    if (s_day_rtc_ok && s_day_last_slot >= 0 && s_day_last_slot < GRAPH_DAY_SLOTS) {
        s_acc_slot.fps_sum += s.fps;
        s_acc_slot.ft_sum  += s.ft_ms;
        s_acc_slot.ma_sum  += s.drain_ma;
        s_acc_slot.mv_sum  += s.batt_mv;
        s_acc_slot.tmp_sum += s.temp_c;
        s_acc_slot.cpu_sum += s.cpu_10mhz;
        s_acc_slot.n++;
        uint32_t d = (uint32_t)s_acc_slot.n;
        GraphSample *dst = &s_day_slots[s_day_last_slot];
        dst->fps       = (uint8_t)(s_acc_slot.fps_sum / d);
        dst->ft_ms     = (uint8_t)(s_acc_slot.ft_sum  / d);
        dst->drain_ma  = (uint16_t)(s_acc_slot.ma_sum / d);
        dst->batt_mv   = (uint16_t)(s_acc_slot.mv_sum / d);
        dst->temp_c    = (uint8_t)(s_acc_slot.tmp_sum / d);
        dst->cpu_10mhz = (uint8_t)(s_acc_slot.cpu_sum / d);
        s_day_dirty = 1;
    }

    /* Rollup -> 1 HOUR (1 point / 60s) */
    s_acc_min.fps_sum += s.fps;
    s_acc_min.ft_sum  += s.ft_ms;
    s_acc_min.ma_sum  += s.drain_ma;
    s_acc_min.mv_sum  += s.batt_mv;
    s_acc_min.tmp_sum += s.temp_c;
    s_acc_min.cpu_sum += s.cpu_10mhz;
    s_acc_min.n++;
    if (s_acc_min.n >= 60) {
        GraphSample m;
        m.fps       = (uint8_t)(s_acc_min.fps_sum / 60u);
        m.ft_ms     = (uint8_t)(s_acc_min.ft_sum  / 60u);
        m.drain_ma  = (uint16_t)(s_acc_min.ma_sum / 60u);
        m.batt_mv   = (uint16_t)(s_acc_min.mv_sum / 60u);
        m.temp_c    = (uint8_t)(s_acc_min.tmp_sum / 60u);
        m.cpu_10mhz = (uint8_t)(s_acc_min.cpu_sum / 60u);
        ring_push(&s_rings[GRAPH_SCALE_1HOUR], &m);
        memset(&s_acc_min, 0, sizeof(s_acc_min));
    }

    /* Fallback RAM Day ring (when RTC is not set) */
    s_acc_day.fps_sum += s.fps;
    s_acc_day.ft_sum  += s.ft_ms;
    s_acc_day.ma_sum  += s.drain_ma;
    s_acc_day.mv_sum  += s.batt_mv;
    s_acc_day.tmp_sum += s.temp_c;
    s_acc_day.cpu_sum += s.cpu_10mhz;
    s_acc_day.n++;
    if (s_acc_day.n >= 600) {
        GraphSample d;
        d.fps       = (uint8_t)(s_acc_day.fps_sum / 600u);
        d.ft_ms     = (uint8_t)(s_acc_day.ft_sum  / 600u);
        d.drain_ma  = (uint16_t)(s_acc_day.ma_sum / 600u);
        d.batt_mv   = (uint16_t)(s_acc_day.mv_sum / 600u);
        d.temp_c    = (uint8_t)(s_acc_day.tmp_sum / 600u);
        d.cpu_10mhz = (uint8_t)(s_acc_day.cpu_sum / 600u);
        ring_push(&s_rings[GRAPH_SCALE_DAY], &d);
        memset(&s_acc_day, 0, sizeof(s_acc_day));
    }
}

const char *graphs_scale_name(int scale, int lang) {
    if (lang == 2) return scale == GRAPH_SCALE_DAY ? "24じかん" :
                           (scale == GRAPH_SCALE_1HOUR ? "1じかん" : "1ぷん");
    int ru = lang == 1;
    if (scale == GRAPH_SCALE_1HOUR) return ru ? "1 ЧАС (1м/т)" : "1 HOUR (1m/pt)";
    if (scale == GRAPH_SCALE_DAY)   return ru ? "ДЕНЬ 24Ч (RTC)" : "DAY 24H (RTC)";
    return ru ? "1 МИН (1с/т)" : "1 MIN (1s/pt)";
}

static void draw_mini_chart(int x, int y, int w, int h, const char *title, const char *right_val,
                            const GraphRing *r, int use_day_slots, int metric, int min_v, int max_v,
                            uint32_t bar_col, const NexusTheme *th) {
    renderer_fill_round_rect(x, y, w, h, 5, th->card_bg);
    renderer_draw_round_rect(x, y, w, h, 5, th->border);
    renderer_draw_text_font(x + 8, y + 5, title, th->text_dim, NEXUS_FONT_MICRO);
    int rw = renderer_get_text_width_font(right_val, NEXUS_FONT_MICRO);
    renderer_draw_text_font(x + w - rw - 8, y + 5, right_val, bar_col, NEXUS_FONT_MICRO);

    int gx = x + 8, gy = y + 19, gw = w - 16, gh = h - 25;
    renderer_fill_rect(gx, gy, gw, gh, 0xCC060910u);
    renderer_draw_rect(gx, gy, gw, gh, 0xFF1A2434u);
    renderer_fill_rect(gx + 1, gy + gh / 2, gw - 2, 1, 0xFF141E2Cu);

    int span = max_v - min_v;
    if (span < 1) span = 1;

    if (use_day_slots) {
        int any = 0;
        for (int i = 0; i < GRAPH_DAY_SLOTS; i++) {
            const GraphSample *s = &s_day_slots[i];
            if (s->batt_mv == 0 && s->fps == 0 && s->drain_ma == 0) continue; /* Honest empty gap */
            any = 1;
            int val = (metric == 0) ? s->fps : ((metric == 1) ? s->drain_ma : ((metric == 2) ? s->ft_ms : s->batt_mv));
            int norm = ((val - min_v) * (gh - 4)) / span;
            if (norm < 1) norm = 1;
            if (norm > gh - 4) norm = gh - 4;
            int bx = gx + 2 + (i * (gw - 4)) / GRAPH_DAY_SLOTS;
            int bw = (gw - 4) / GRAPH_DAY_SLOTS;
            if (bw < 2) bw = 2;
            uint32_t c = bar_col;
            if (metric == 0) c = (val >= 50) ? th->ok : ((val >= 28) ? th->warn : th->err);
            else if (metric == 1) c = (val >= 550) ? th->err : ((val >= 380) ? th->warn : th->accent);
            renderer_fill_rect(bx, gy + gh - 2 - norm, bw, norm, c);
        }
        if (!any) {
            renderer_draw_text_font(gx + 10, gy + gh / 2 - 4, "No day data yet...", th->text_dim, NEXUS_FONT_MICRO);
        }
        return;
    }

    if (r->count <= 0) {
        renderer_draw_text_font(gx + 10, gy + gh / 2 - 4, "Collecting...", th->text_dim, NEXUS_FONT_MICRO);
        return;
    }

    int start = (r->head - r->count + GRAPH_POINTS) % GRAPH_POINTS;
    for (int i = 0; i < r->count; i++) {
        const GraphSample *s = &r->buf[(start + i) % GRAPH_POINTS];
        int val = (metric == 0) ? s->fps : ((metric == 1) ? s->drain_ma : ((metric == 2) ? s->ft_ms : s->batt_mv));

        int norm = ((val - min_v) * (gh - 4)) / span;
        if (norm < 1) norm = 1;
        if (norm > gh - 4) norm = gh - 4;

        int bx = gx + 2 + (i * (gw - 4)) / GRAPH_POINTS;
        int bw = (gw - 4) / GRAPH_POINTS;
        if (bw < 2) bw = 2;
        uint32_t c = bar_col;
        if (metric == 0) c = (val >= 50) ? th->ok : ((val >= 28) ? th->warn : th->err);
        else if (metric == 1) c = (val >= 550) ? th->err : ((val >= 380) ? th->warn : th->accent);
        renderer_fill_rect(bx, gy + gh - 2 - norm, bw, norm, c);
    }
}

void graphs_render_tab(int x, int y, int w, int h, int scale, int lang,
                       int cur_ma, int cur_mw, int rem_mah, int full_mah, int health_pct, int charging,
                       const NexusTheme *th) {
    (void)h;
    if (scale < 0 || scale >= GRAPH_SCALE_COUNT) scale = 0;
    const GraphRing *r = cache ? &s_rings[scale] : NULL;
    int use_day = (scale == GRAPH_SCALE_DAY && s_day_rtc_ok);
    int ru = lang == 1, jp = lang == 2;

    char hdr[72];
    int w_whole = cur_mw / 1000;
    int w_dec   = (cur_mw % 1000) / 10;
    snprintf(hdr, sizeof(hdr), "%s: < %s >  |  %s%d mA (%d.%02dW)  |  %d/%d mAh",
             jp ? "きかん" : ru ? "Шкала" : "Scale", graphs_scale_name(scale, lang),
             charging ? "+" : "-", cur_ma < 0 ? -cur_ma : cur_ma, w_whole, w_dec,
             rem_mah, full_mah);
    (void)health_pct;
    renderer_fill_round_rect(x, y, w, 20, 5, th->card_bg);
    renderer_draw_round_rect(x, y, w, 20, 5, th->accent);
    renderer_draw_text_font(x + 8, y + 6, hdr, th->text_main, NEXUS_FONT_MICRO);

    if (!s_enabled || !r) {
        renderer_fill_round_rect(x, y + 26, w, 126, 6, th->card_bg);
        const char *why = jp ? "ぐらふ OFF" : ru ? "Модуль графиков выключен (включи в МОДУЛИ)" :
                           "Analytics Graphs disabled (enable in MODULES)";
#ifndef NEXUS_HOST_SIM
        if (ram_budget_low()) why = jp ? "RAM ふそく" : ru ? "Мало памяти" : "Low RAM";
#endif
        renderer_draw_text_font(x + 16, y + 76,
            why,
            th->warn, NEXUS_FONT_BODY);
        return;
    }

    int cw = (w - 8) / 2;
    int ch = 61;
    int cy0 = y + 25;
    int cy1 = cy0 + ch + 5;

    int last_fps = 0, last_ma = cur_ma < 0 ? -cur_ma : cur_ma, last_ft = 0, last_mv = 0, last_tmp = 0;
    if (use_day && s_day_last_slot >= 0 && s_day_last_slot < GRAPH_DAY_SLOTS) {
        const GraphSample *ls = &s_day_slots[s_day_last_slot];
        last_fps = ls->fps; last_ma = ls->drain_ma; last_ft = ls->ft_ms;
        last_mv  = ls->batt_mv; last_tmp = ls->temp_c;
    } else if (r->count > 0) {
        const GraphSample *ls = &r->buf[(r->head - 1 + GRAPH_POINTS) % GRAPH_POINTS];
        last_fps = ls->fps; last_ma = ls->drain_ma; last_ft = ls->ft_ms;
        last_mv  = ls->batt_mv; last_tmp = ls->temp_c;
    }
    char v0[24], v1[24], v2[24], v3[24];
    snprintf(v0, sizeof(v0), "%d FPS", last_fps);
    snprintf(v1, sizeof(v1), "%d mA", last_ma);
    snprintf(v2, sizeof(v2), "%d ms", last_ft);
    snprintf(v3, sizeof(v3), "%dmV %dC", last_mv, last_tmp);

    draw_mini_chart(x,          cy0, cw, ch, jp ? "FPS りれき" : ru ? "FPS ИСТОРИЯ" : "FPS HISTORY",       v0, r, use_day, 0, 0,    65,   th->ok,     th);
    draw_mini_chart(x + cw + 8, cy0, cw, ch, jp ? "しょうひ mA" : ru ? "ПОТРЕБЛЕНИЕ mA" : "POWER DRAIN mA", v1, r, use_day, 1, 0,    750,  th->accent, th);
    draw_mini_chart(x,          cy1, cw, ch, jp ? "じかん ms" : ru ? "ФРЕЙМТАЙМ ms" : "FRAMETIME ms",     v2, r, use_day, 2, 0,    50,   th->warn,   th);
    draw_mini_chart(x + cw + 8, cy1, cw, ch, jp ? "でんあつ / おんど" : ru ? "ВОЛЬТАЖ / ТЕМП" : "VOLT mV / TEMP", v3, r, use_day, 3, 3400, 4250, th->ok,     th);
}
