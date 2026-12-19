#include "bgm_drawer.h"
#include "renderer.h"
#include "../core/config.h"
#include "../core/runtime.h"
#include "../i18n/i18n.h"
#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#include <pspctrl.h>
#include "../plugins/hot_reload/hot_reload.h"
#else
#define PSP_CTRL_UP       0x000010
#define PSP_CTRL_RIGHT    0x000020
#define PSP_CTRL_DOWN     0x000040
#define PSP_CTRL_LEFT     0x000080
#define PSP_CTRL_LTRIGGER 0x000100
#define PSP_CTRL_RTRIGGER 0x000200
#define PSP_CTRL_CROSS    0x004000
#define PSP_CTRL_SQUARE   0x008000
#define PSP_CTRL_CIRCLE   0x002000
#define PSP_CTRL_TRIANGLE 0x001000
static inline int sceKernelCpuSuspendIntr(void) { return 0; }
static inline void sceKernelCpuResumeIntr(int x) { (void)x; }
static inline int hot_reload_enter(void) { return 1; }
static inline void hot_reload_leave(void) {}
#endif
#include <stdio.h>
#include <string.h>

enum {
    FOCUS_LIST = 0,
    FOCUS_BGM_VOL = 1,
    FOCUS_GAME_VOL = 2,
    FOCUS_ORDER = 3,
    FOCUS_COUNT = 4
};

typedef struct {
    NexusBgmDrawerState st;
    int slide;      /* 0..100 */
    int focus;      /* FOCUS_* */
    int game_vol;   /* 0..100 */
    int lang;
    int theme_id;
    uint32_t tick;
    int valid;
} DrawerSnap;

static NexusBgmDrawer s_cb;
static int            s_owner = -1;
static volatile int   s_open = 0;
static volatile int   s_dirty = 1;
static int            s_slide = 0;
static int            s_focus = FOCUS_LIST;
static int            s_saved_game_vol = 100;
static uint32_t       s_tick = 0;
static DrawerSnap     s_snaps[2];

void bgm_drawer_mark_dirty(void) { s_dirty = 1; }
int  bgm_drawer_consume_dirty(void) {
    int d = s_dirty;
    s_dirty = 0;
    return d;
}

int bgm_drawer_register(int owner, const NexusBgmDrawer *drawer) {
    if (owner < 0) return -1;
    int irq = sceKernelCpuSuspendIntr();
    if (!drawer) {
        if (s_owner == owner) {
            memset(&s_cb, 0, sizeof(s_cb));
            s_owner = -1;
            s_open = 0;
            s_slide = 0;
        }
        sceKernelCpuResumeIntr(irq);
        return 0;
    }
    if (drawer->size < sizeof(*drawer) || !drawer->get_state || !drawer->action ||
        (s_owner >= 0 && s_owner != owner)) {
        sceKernelCpuResumeIntr(irq);
        return -1;
    }
    s_cb = *drawer;
    s_owner = owner;
    sceKernelCpuResumeIntr(irq);
    return 0;
}

void bgm_drawer_forget(int owner) {
    if (owner < 0) return;
    int irq = sceKernelCpuSuspendIntr();
    if (s_owner == owner) {
        memset(&s_cb, 0, sizeof(s_cb));
        s_owner = -1;
        s_open = 0;
        s_slide = 0;
    }
    sceKernelCpuResumeIntr(irq);
}

int bgm_drawer_is_registered(void) {
    int irq = sceKernelCpuSuspendIntr();
    int reg = (s_owner >= 0 && s_cb.get_state && s_cb.action) ? 1 : 0;
    sceKernelCpuResumeIntr(irq);
    return reg;
}

int bgm_drawer_is_open(void) {
    return s_open;
}

int bgm_drawer_is_visible(void) {
    return (s_open || s_slide > 0) && bgm_drawer_is_registered();
}

static int drawer_call_action(int act) {
    if (!hot_reload_enter()) return -1;
    int irq = sceKernelCpuSuspendIntr();
    int (*fn)(int) = (s_owner >= 0) ? s_cb.action : NULL;
    sceKernelCpuResumeIntr(irq);
    int rc = fn ? fn(act) : -1;
    hot_reload_leave();
    return rc;
}

static int drawer_call_state(NexusBgmDrawerState *st) {
    if (!hot_reload_enter()) return -1;
    int irq = sceKernelCpuSuspendIntr();
    int (*fn)(NexusBgmDrawerState *) = (s_owner >= 0) ? s_cb.get_state : NULL;
    sceKernelCpuResumeIntr(irq);
    int rc = fn ? fn(st) : -1;
    hot_reload_leave();
    return rc;
}

void bgm_drawer_set_open(int open) {
    if (!bgm_drawer_is_registered()) {
        s_open = 0;
        return;
    }
    int next = open ? 1 : 0;
    if (next && !s_open) {
        s_focus = FOCUS_LIST;
        drawer_call_action(NX_BGM_ACT_OPEN);
    }
    s_open = next;
    s_dirty = 1;
}

void bgm_drawer_toggle(void) {
    bgm_drawer_set_open(!s_open);
}

void bgm_drawer_close(void) {
    bgm_drawer_set_open(0);
}

static void toggle_game_mute(void) {
    int gv = nx_runtime_get_game_vol();
    if (gv > 0) {
        s_saved_game_vol = gv;
        nx_runtime_set_game_vol(0);
    } else {
        nx_runtime_set_game_vol(s_saved_game_vol > 0 ? s_saved_game_vol : 100);
    }
}

void bgm_drawer_handle_input(uint32_t pressed, uint32_t cur) {
    (void)cur;
    if (!s_open || !bgm_drawer_is_registered()) return;
    s_dirty = 1;

    if (pressed & PSP_CTRL_CIRCLE) {
        s_open = 0;
        return;
    }
    if (pressed & PSP_CTRL_SQUARE) {
        drawer_call_action(NX_BGM_ACT_PLAY_PAUSE);
        return;
    }
    if (pressed & PSP_CTRL_TRIANGLE) {
        toggle_game_mute();
        return;
    }
    if (pressed & PSP_CTRL_LTRIGGER) {
        drawer_call_action(NX_BGM_ACT_PREV_TRACK);
        return;
    }
    if (pressed & PSP_CTRL_RTRIGGER) {
        drawer_call_action(NX_BGM_ACT_NEXT_TRACK);
        return;
    }

    if (s_focus == FOCUS_LIST) {
        if (pressed & PSP_CTRL_UP) {
            drawer_call_action(NX_BGM_ACT_LIST_UP);
        } else if (pressed & PSP_CTRL_DOWN) {
            /* Action returns 1 when cursor reached bottom of playlist -> move to mixer */
            if (drawer_call_action(NX_BGM_ACT_LIST_DOWN) == 1) {
                s_focus = FOCUS_BGM_VOL;
            }
        } else if (pressed & PSP_CTRL_CROSS) {
            drawer_call_action(NX_BGM_ACT_PLAY_CURSOR);
        } else if (pressed & PSP_CTRL_LEFT) {
            drawer_call_action(NX_BGM_ACT_VOL_DOWN);
        } else if (pressed & PSP_CTRL_RIGHT) {
            drawer_call_action(NX_BGM_ACT_VOL_UP);
        }
    } else if (s_focus == FOCUS_BGM_VOL) {
        if (pressed & PSP_CTRL_UP)         s_focus = FOCUS_LIST;
        else if (pressed & PSP_CTRL_DOWN)  s_focus = FOCUS_GAME_VOL;
        else if (pressed & PSP_CTRL_LEFT)  drawer_call_action(NX_BGM_ACT_VOL_DOWN);
        else if (pressed & PSP_CTRL_RIGHT) drawer_call_action(NX_BGM_ACT_VOL_UP);
        else if (pressed & PSP_CTRL_CROSS) drawer_call_action(NX_BGM_ACT_PLAY_PAUSE);
    } else if (s_focus == FOCUS_GAME_VOL) {
        if (pressed & PSP_CTRL_UP)         s_focus = FOCUS_BGM_VOL;
        else if (pressed & PSP_CTRL_DOWN)  s_focus = FOCUS_ORDER;
        else if (pressed & PSP_CTRL_LEFT) {
            int gv = nx_runtime_get_game_vol() - 10;
            if (gv < 0) gv = 0;
            nx_runtime_set_game_vol(gv);
        } else if (pressed & PSP_CTRL_RIGHT) {
            int gv = nx_runtime_get_game_vol() + 10;
            if (gv > 100) gv = 100;
            nx_runtime_set_game_vol(gv);
        } else if (pressed & PSP_CTRL_CROSS) {
            toggle_game_mute();
        }
    } else if (s_focus == FOCUS_ORDER) {
        if (pressed & PSP_CTRL_UP)         s_focus = FOCUS_GAME_VOL;
        else if (pressed & PSP_CTRL_DOWN)  s_focus = FOCUS_LIST;
        else if (pressed & PSP_CTRL_LEFT)  drawer_call_action(NX_BGM_ACT_ORDER_PREV);
        else if (pressed & (PSP_CTRL_RIGHT | PSP_CTRL_CROSS)) drawer_call_action(NX_BGM_ACT_ORDER_NEXT);
    }
}

void bgm_drawer_prepare(int slot) {
    DrawerSnap *d = &s_snaps[slot & 1];
    if (!bgm_drawer_is_registered()) {
        s_slide = 0;
        d->valid = 0;
        d->slide = 0;
        return;
    }

    if (s_open) {
        s_slide += 34;
        if (s_slide > 100) s_slide = 100;
    } else if (s_slide > 0) {
        s_slide -= 34;
        if (s_slide < 0) s_slide = 0;
    }

    d->slide = s_slide;
    if (s_slide <= 0) {
        d->valid = 0;
        return;
    }

    s_tick++;
    memset(&d->st, 0, sizeof(d->st));
    d->st.size = sizeof(d->st);
    if (drawer_call_state(&d->st) == 0) {
        NexusConfig *cfg = nexus_config_get();
        d->focus    = s_focus;
        d->game_vol = nx_runtime_get_game_vol();
        d->lang     = cfg->lang;
        d->theme_id = cfg->ui_theme;
        d->tick     = s_tick;
        d->valid    = 1;
    } else {
        d->valid = 0;
    }
}

static const char *order_text(int m, int lang) {
    if (m == 1) return NX_TEXT(lang, "Shuffle", "Случайно", "シャッフル");
    if (m == 2) return NX_TEXT(lang, "Repeat 1", "Повтор 1", "1曲リピート");
    return NX_TEXT(lang, "Loop All", "По кругу", "リピート全曲");
}

void bgm_drawer_render(int slot) {
    const DrawerSnap *d = &s_snaps[slot & 1];
    if (!d->valid || d->slide <= 0) return;

    const NexusTheme *th = renderer_get_theme(d->theme_id);
    const NexusBgmDrawerState *st = &d->st;
    const int w = 178;
    const int h = 252;
    const int y = 10;
    const int x = SCREEN_WIDTH - (((w + 6) * d->slide) / 100);
    if (x >= SCREEN_WIDTH) return;

    /* 1. 100% write-only opaque dark glass panel (ZERO uncached VRAM reads ->
     * ~10x faster than CPU alpha-blend, eliminates audio underrun completely!) */
    renderer_fill_round_rect_grad_v(x, y, w, h, 8, th->bg_top, th->bg_bot);
    renderer_draw_round_rect(x, y, w, h, 8, th->border_hi);
    renderer_fill_round_rect(x + 2, y + 8, 2, h - 16, 1, th->accent);

    /* 2. Header: title + animated mini equalizer + PLAY/PAUSE pill */
    renderer_draw_text_font(x + 10, y + 8, "NEXUS BGM", th->accent, NEXUS_FONT_BODY);

    for (int b = 0; b < 5; b++) {
        int bh = 2;
        if (st->playing == 1) {
            unsigned ph = (d->tick / 3u + (unsigned)b * 3u) & 7u;
            static const uint8_t wave[8] = { 3, 7, 10, 6, 9, 4, 8, 5 };
            bh = wave[ph];
        }
        renderer_fill_rect(x + 88 + b * 4, y + 18 - bh, 2, bh,
                           st->playing == 1 ? th->ok : th->text_dim);
    }

    const char *badge = st->playing == 2 ? "WAIT" : st->playing == 1 ? "PLAY" : "PAUSE";
    u32 bcol = st->playing == 2 ? th->warn : st->playing == 1 ? th->ok : th->text_dim;
    renderer_draw_pill(x + w - 45, y + 6, 37, 13, th->card_bg, bcol, badge, bcol, NEXUS_FONT_MICRO);

    renderer_draw_line(x + 8, y + 23, x + w - 8, y + 23, th->border);

    /* 3. Playlist section (6 visible rows) */
    int ly = y + 27;
    int vis = st->visible_count;
    if (vis > NX_BGM_VISIBLE_TRACKS) vis = NX_BGM_VISIBLE_TRACKS;
    if (st->track_count == 0 || vis == 0) {
        renderer_draw_text_font(x + 12, ly + 30,
            NX_TEXT(d->lang, "No MP3/WAV in /MUSIC", "Нет MP3/WAV в /MUSIC", "/MUSIC に曲なし"),
            th->text_dim, NEXUS_FONT_MICRO);
    } else {
        for (int i = 0; i < vis; i++) {
            int ry = ly + i * 16;
            uint16_t abs_idx = (uint16_t)(st->scroll_top + i);
            int is_sel = (d->focus == FOCUS_LIST && abs_idx == st->cursor_idx);
            int is_now = (abs_idx == st->playing_idx && st->playing == 1);

            if (is_sel) {
                renderer_fill_round_rect(x + 8, ry, w - 20, 15, 4, th->card_sel_top);
                renderer_draw_round_rect(x + 8, ry, w - 20, 15, 4, th->accent);
            } else if (is_now) {
                renderer_fill_round_rect(x + 8, ry, w - 20, 15, 4, th->card_bg);
            }

            char line[32];
            snprintf(line, sizeof(line), "%c%.20s", is_now ? '>' : ' ', st->names[i]);
            u32 tc = is_sel ? th->text_main : is_now ? th->accent : th->text_dim;
            renderer_draw_text_font(x + 10, ry + 3, line, tc, NEXUS_FONT_MICRO);
        }

        if (st->track_count > NX_BGM_VISIBLE_TRACKS) {
            int sb_x = x + w - 9;
            int sb_h = NX_BGM_VISIBLE_TRACKS * 16 - 2;
            renderer_fill_rect(sb_x, ly, 2, sb_h, th->border);
            int th_h = (sb_h * NX_BGM_VISIBLE_TRACKS) / (int)st->track_count;
            if (th_h < 12) th_h = 12;
            int max_top = (int)st->track_count - NX_BGM_VISIBLE_TRACKS;
            int th_y = ly + ((sb_h - th_h) * (int)st->scroll_top) / (max_top > 0 ? max_top : 1);
            renderer_fill_rect(sb_x, th_y, 2, th_h, th->accent);
        }
    }

    /* 4. Track progress bar + counter */
    int py = y + 125;
    renderer_draw_line(x + 8, py, x + w - 8, py, th->border);
    char cnt[20];
    if (st->track_count > 0)
        snprintf(cnt, sizeof(cnt), "%u/%u", (unsigned)(st->playing_idx + 1u), (unsigned)st->track_count);
    else
        snprintf(cnt, sizeof(cnt), "0/0");
    renderer_draw_text_font(x + 10, py + 4, cnt, th->text_dim, NEXUS_FONT_MICRO);
    renderer_draw_slider(x + 42, py + 6, w - 52, 5, st->progress_pct, 100, th->accent, th->card_bg);

    /* 5. Mixer rows: BGM Vol, GAME Vol (0%=MUTE), Order */
    int my = y + 142;
    int rw = w - 16;

    {
        int sel = (d->focus == FOCUS_BGM_VOL);
        renderer_fill_round_rect(x + 8, my, rw, 22, 5, sel ? th->card_sel_top : th->card_bg);
        renderer_draw_round_rect(x + 8, my, rw, 22, 5, sel ? th->accent : th->border);
        renderer_draw_text_font(x + 13, my + 2, NX_TEXT(d->lang, "MUSIC", "МУЗЫКА", "BGM"),
                                sel ? th->accent : th->text_main, NEXUS_FONT_MICRO);
        char vb[16];
        snprintf(vb, sizeof(vb), "%u%%", (unsigned)st->bgm_vol);
        int vw = renderer_get_text_width_font(vb, NEXUS_FONT_MICRO);
        renderer_draw_text_font(x + 8 + rw - vw - 5, my + 2, vb, th->text_main, NEXUS_FONT_MICRO);
        renderer_draw_slider(x + 13, my + 13, rw - 10, 5, st->bgm_vol, 100, th->accent, COLOR_RGBA(32, 40, 56, 255));
    }

    {
        int gy = my + 25;
        int sel = (d->focus == FOCUS_GAME_VOL);
        int muted = (d->game_vol == 0);
        int blocked = (nx_runtime_audio_hooked() < 0);
        u32 gcol = (blocked || muted) ? th->err : th->ok;
        renderer_fill_round_rect(x + 8, gy, rw, 22, 5, sel ? th->card_sel_top : th->card_bg);
        renderer_draw_round_rect(x + 8, gy, rw, 22, 5, sel ? th->accent : ((blocked || muted) ? th->err : th->border));
        renderer_draw_text_font(x + 13, gy + 2, NX_TEXT(d->lang, "GAME AUDIO", "ЗВУК ИГРЫ", "ゲームおん"),
                                sel ? th->accent : th->text_main, NEXUS_FONT_MICRO);
        char vb[16];
        if (blocked) snprintf(vb, sizeof(vb), "CONFLICT");
        else if (muted) snprintf(vb, sizeof(vb), "MUTE");
        else snprintf(vb, sizeof(vb), "%d%%", d->game_vol);
        int vw = renderer_get_text_width_font(vb, NEXUS_FONT_MICRO);
        renderer_draw_text_font(x + 8 + rw - vw - 5, gy + 2, vb, gcol, NEXUS_FONT_MICRO);
        renderer_draw_slider(x + 13, gy + 13, rw - 10, 5, d->game_vol, 100, gcol, COLOR_RGBA(32, 40, 56, 255));
    }

    {
        int oy = my + 50;
        int sel = (d->focus == FOCUS_ORDER);
        renderer_fill_round_rect(x + 8, oy, rw, 17, 5, sel ? th->card_sel_top : th->card_bg);
        renderer_draw_round_rect(x + 8, oy, rw, 17, 5, sel ? th->accent : th->border);
        renderer_draw_text_font(x + 13, oy + 4, NX_TEXT(d->lang, "MODE", "РЕЖИМ", "モード"),
                                sel ? th->accent : th->text_dim, NEXUS_FONT_MICRO);
        char ob[32];
        snprintf(ob, sizeof(ob), "< %s >", order_text(st->order_mode, d->lang));
        int ow = renderer_get_text_width_font(ob, NEXUS_FONT_MICRO);
        renderer_draw_text_font(x + 8 + rw - ow - 5, oy + 4, ob, th->text_main, NEXUS_FONT_MICRO);
    }

    /* 6. Footer hints */
    int fy = y + h - 23;
    renderer_draw_text_font(x + 10, fy,
        NX_TEXT(d->lang, "[X] Play  [L/R] Track", "[X] Пуск  [L/R] Трек", "[X] 再生 [L/R] 曲"),
        th->text_dim, NEXUS_FONT_MICRO);
    renderer_draw_text_font(x + 10, fy + 10,
        NX_TEXT(d->lang, "[^] MuteGame [O] Close", "[^] МутИгры [O] Скрыть", "[^] 無音  [O] 閉じる"),
        th->text_dim, NEXUS_FONT_MICRO);
}
