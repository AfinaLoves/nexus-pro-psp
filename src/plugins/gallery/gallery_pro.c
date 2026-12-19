/* Nexus Pro - Async Zero-Deadlock Screenshot Gallery (ms0: / ef0: PICTURE BMP viewer)
 * All sceIo* calls happen strictly inside gallery_tick() on the worker thread.
 * gallery_open / next / prev / delete / render NEVER touch the filesystem. */
#include "gallery_pro.h"
#include "../../core/config.h"
#include "../../i18n/i18n.h"
#include "../../ui/renderer.h"

#ifndef NEXUS_HOST_SIM
#include "../../core/ram_budget.h"
#include "../../core/bridge_internal.h"
#include <pspkernel.h>
#include <pspsdk.h>
#endif
#include <pspiofilemgr.h>
#include <stdio.h>
#include <string.h>

#define GAL_MAX       32
#define GAL_NAME_LEN  32
#define GAL_FULL_W    480
#define GAL_FULL_H    272
#define GAL_HALF_W    240
#define GAL_HALF_H    136
#define GAL_FULL_BYTES (GAL_FULL_W * GAL_FULL_H * 2) /* 261,120 bytes native 1:1 RGB565 */
#define GAL_HALF_BYTES (GAL_HALF_W * GAL_HALF_H * 2) /*  65,280 bytes low-RAM fallback */
#define BAR_H         16
#define HINT_H        14

static char s_names[GAL_MAX][GAL_NAME_LEN];
#ifdef NEXUS_HOST_SIM
static u16  s_preview_arr[GAL_FULL_W * GAL_FULL_H];
static u16 *s_preview = s_preview_arr;
static int  s_pw = GAL_FULL_W;
static int  s_ph = GAL_FULL_H;
#else
static u16  *s_preview;
static int   preview_uid = -1;
static int   s_pw = 0;
static int   s_ph = 0;
#endif

static volatile int s_count;
static volatile int s_index;
static volatile int s_open;
static volatile int s_ready;
static volatile int s_empty;
static volatile int s_req_scan;
static volatile int s_req_load;
static volatile int s_req_delete;
static volatile int s_req_close;

static const char *gallery_dir(void) {
#ifndef NEXUS_HOST_SIM
    if (nexus_storage()[0] == 'e') return "ef0:/PICTURE";
#endif
    return "ms0:/PICTURE";
}

static void worker_scan(void) {
    SceIoDirent de;
    int cnt = 0;
#ifndef NEXUS_HOST_SIM
    u32 k1 = pspSdkSetK1(0);
#endif
    int d = sceIoDopen(gallery_dir());
    if (d >= 0) {
        memset(&de, 0, sizeof(de));
        while (cnt < GAL_MAX && sceIoDread(d, &de) > 0) {
            const char *n = de.d_name;
            size_t ln = strlen(n);
            if (ln >= 5 && ln < GAL_NAME_LEN &&
                (strcmp(n + ln - 4, ".bmp") == 0 || strcmp(n + ln - 4, ".BMP") == 0)) {
                snprintf(s_names[cnt], GAL_NAME_LEN, "%s", n);
                cnt++;
            }
            memset(&de, 0, sizeof(de));
        }
        sceIoDclose(d);
    }
#ifndef NEXUS_HOST_SIM
    pspSdkSetK1(k1);
#endif
    s_count = cnt;
    s_empty = (cnt <= 0) ? 1 : 0;
    if (s_index >= cnt) s_index = (cnt > 0) ? (cnt - 1) : 0;
}

static __attribute__((noinline)) void worker_load_current(void) {
    int idx = s_index;
    int cnt = s_count;
    if (!s_preview || cnt <= 0 || idx < 0 || idx >= cnt) {
        s_ready = 0;
        return;
    }
    static u8 s_row[SCREEN_WIDTH * 3];
    char path[80];
    snprintf(path, sizeof(path), "%s/%s", gallery_dir(), s_names[idx]);
#ifndef NEXUS_HOST_SIM
    u32 k1 = pspSdkSetK1(0);
#endif
    int ok = 0;
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd >= 0) {
        u8 hdr[54];
        if (sceIoRead(fd, hdr, 54) == 54 && hdr[0] == 'B' && hdr[1] == 'M') {
            u32 w = (u32)hdr[18] | ((u32)hdr[19] << 8) | ((u32)hdr[20] << 16) | ((u32)hdr[21] << 24);
            u32 h = (u32)hdr[22] | ((u32)hdr[23] << 8) | ((u32)hdr[24] << 16) | ((u32)hdr[25] << 24);
            if (w == SCREEN_WIDTH && h == SCREEN_HEIGHT && hdr[28] == 24 && !hdr[29] &&
                hdr[10] == 54 && !(hdr[11]|hdr[12]|hdr[13]|hdr[30]|hdr[31]|hdr[32]|hdr[33])) {
                int full_res = (s_pw == GAL_FULL_W && s_ph == GAL_FULL_H);
                for (u32 y = 0; y < h; y++) {
                    if (sceIoRead(fd, s_row, sizeof(s_row)) != (int)sizeof(s_row)) break;
                    if (full_res) {
                        u32 dst_y = h - 1u - y;
                        u16 *dst = s_preview + dst_y * GAL_FULL_W;
                        for (u32 x = 0; x < GAL_FULL_W; x++) {
                            u32 b = s_row[x * 3u + 0u];
                            u32 g = s_row[x * 3u + 1u];
                            u32 r = s_row[x * 3u + 2u];
                            dst[x] = (u16)(((r >> 3) & 0x1Fu) | (((g >> 2) & 0x3Fu) << 5) | (((b >> 3) & 0x1Fu) << 11));
                        }
                    } else if ((y & 1u) == 0u) {
                        u32 dst_y = (h - 1u - y) >> 1;
                        if (dst_y < (u32)s_ph) {
                            u16 *dst = s_preview + dst_y * s_pw;
                            for (u32 x = 0; x < (u32)s_pw; x++) {
                                u32 sx = x * 2u;
                                u32 b = s_row[sx * 3u + 0u];
                                u32 g = s_row[sx * 3u + 1u];
                                u32 r = s_row[sx * 3u + 2u];
                                dst[x] = (u16)(((r >> 3) & 0x1Fu) | (((g >> 2) & 0x3Fu) << 5) | (((b >> 3) & 0x1Fu) << 11));
                            }
                        }
                    }
                }
                ok = 1;
            }
        }
        sceIoClose(fd);
    }
#ifndef NEXUS_HOST_SIM
    pspSdkSetK1(k1);
#endif
    s_ready = ok;
}

static void worker_release_mem(void) {
#ifndef NEXUS_HOST_SIM
    ram_budget_release(&preview_uid);
    s_preview = NULL;
    s_pw = 0;
    s_ph = 0;
#endif
}

/* Called ONLY from worker_thread in main.c when !s_bg_paused - never from hooks!
 * Allocates preview strictly in Partition 2 (User RAM), ZERO bytes in Kernel RAM. */
void gallery_tick(void) {
    if (s_req_close) {
        s_req_close = 0;
        s_open = s_ready = s_empty = s_count = 0;
        s_req_scan = s_req_load = s_req_delete = 0;
        worker_release_mem();
        return;
    }
    if (!s_open) return;

#ifndef NEXUS_HOST_SIM
    if (!s_preview) {
        if (ram_budget_low()) { s_open = 0; return; }
        s_preview = ram_budget_alloc(2, "NexusGalFull", GAL_FULL_BYTES, &preview_uid);
        if (s_preview) {
            s_pw = GAL_FULL_W;
            s_ph = GAL_FULL_H;
        } else {
            s_preview = ram_budget_alloc(2, "NexusGalHalf", GAL_HALF_BYTES, &preview_uid);
            if (!s_preview) {
                worker_release_mem();
                s_open = 0;
                return;
            }
            s_pw = GAL_HALF_W;
            s_ph = GAL_HALF_H;
        }
    }
#endif

    if (s_req_delete) {
        s_req_delete = 0;
        int idx = s_index;
        int cnt = s_count;
        if (cnt > 0 && idx >= 0 && idx < cnt) {
            char path[80];
            snprintf(path, sizeof(path), "%s/%s", gallery_dir(), s_names[idx]);
#ifndef NEXUS_HOST_SIM
            u32 k1 = pspSdkSetK1(0);
#endif
            sceIoRemove(path);
#ifndef NEXUS_HOST_SIM
            pspSdkSetK1(k1);
#endif
        }
        s_ready = 0;
        s_req_scan = 1;
    }

    if (s_req_scan) {
        s_req_scan = 0;
        s_ready = 0;
        worker_scan();
        if (s_count > 0) s_req_load = 1;
    }

    if (s_req_load) {
        s_req_load = 0;
        s_ready = 0;
        worker_load_current();
    }
}

void gallery_open(void) {
#ifndef NEXUS_HOST_SIM
    if (ram_budget_low()) return;
#endif
    s_req_close = 0;
    s_index = 0;
    s_count = 0;
    s_ready = 0;
    s_empty = 0;
    s_open = 1;
    s_req_scan = 1;
}

void gallery_close(void) {
    s_open = 0;
    s_ready = 0;
    s_req_close = 1;
}

int gallery_is_open(void) { return s_open; }

void gallery_next(void) {
    if (!s_open || s_count <= 0) return;
    s_index = (s_index + 1) % s_count;
    s_ready = 0;
    s_req_load = 1;
}

void gallery_prev(void) {
    if (!s_open || s_count <= 0) return;
    s_index = (s_index + s_count - 1) % s_count;
    s_ready = 0;
    s_req_load = 1;
}

void gallery_delete_current(void) {
    if (!s_open || s_count <= 0) return;
    s_ready = 0;
    s_req_delete = 1;
}

/* Pure RAM->VRAM blit ONLY: zero disk I/O, zero allocations, zero syscalls. */
void gallery_render(void) {
    if (!s_open) return;
    const NexusTheme *th = renderer_get_theme(0);
    if (s_ready && s_preview) {
        if (s_pw == GAL_FULL_W && s_ph == GAL_FULL_H) {
            for (int y = 0; y < GAL_FULL_H; y++) {
                const u16 *src = s_preview + y * GAL_FULL_W;
                for (int x = 0; x < GAL_FULL_W; x++) {
                    u16 c = src[x];
                    u32 r = (u32)(c & 0x1Fu) << 3;
                    u32 g = (u32)((c >> 5) & 0x3Fu) << 2;
                    u32 b = (u32)((c >> 11) & 0x1Fu) << 3;
                    renderer_draw_pixel(x, y, 0xFF000000u | (b << 16) | (g << 8) | r);
                }
            }
        } else {
            for (int y = 0; y < s_ph; y++) {
                const u16 *src = s_preview + y * s_pw;
                int dy = y * 2;
                for (int x = 0; x < s_pw; x++) {
                    u16 c = src[x];
                    u32 r = (u32)(c & 0x1Fu) << 3;
                    u32 g = (u32)((c >> 5) & 0x3Fu) << 2;
                    u32 b = (u32)((c >> 11) & 0x1Fu) << 3;
                    u32 abgr = 0xFF000000u | (b << 16) | (g << 8) | r;
                    int dx = x * 2;
                    renderer_draw_pixel(dx,     dy,     abgr);
                    renderer_draw_pixel(dx + 1, dy,     abgr);
                    renderer_draw_pixel(dx,     dy + 1, abgr);
                    renderer_draw_pixel(dx + 1, dy + 1, abgr);
                }
            }
        }
    } else {
        renderer_fill_rect(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, COLOR_RGBA(12, 16, 24, 255));
        const char *msg = s_empty
            ? NX_TEXT(nexus_config_get()->lang, "No BMP files in PICTURE", "Нет BMP в папке PICTURE", "PICTUREにBMPなし")
            : NX_TEXT(nexus_config_get()->lang, "Loading screenshot...", "Загрузка скриншота...", "よみこみ中...");
        int mw = renderer_get_text_width_font(msg, NEXUS_FONT_BODY);
        renderer_draw_text_font((SCREEN_WIDTH - mw) / 2, SCREEN_HEIGHT / 2 - 6, msg, th->accent, NEXUS_FONT_BODY);
    }

    /* Top bar: file name + index */
    renderer_fill_rect(0, 0, SCREEN_WIDTH, BAR_H, COLOR_TOAST_BG);
    renderer_draw_line(0, BAR_H, SCREEN_WIDTH, BAR_H, th->accent);
    if (s_count > 0 && s_index >= 0 && s_index < s_count) {
        renderer_draw_text_font(6, 3, s_names[s_index], COLOR_WHITE, NEXUS_FONT_BODY);
        char idx[16];
        snprintf(idx, sizeof(idx), "%d/%d", s_index + 1, s_count);
        int iw = renderer_get_text_width_font(idx, NEXUS_FONT_BODY);
        renderer_draw_text_font(SCREEN_WIDTH - iw - 6, 3, idx, th->accent, NEXUS_FONT_BODY);
    } else {
        renderer_draw_text_font(6, 3, "GALLERY", COLOR_WHITE, NEXUS_FONT_BODY);
    }
    /* Bottom hint bar */
    renderer_fill_rect(0, SCREEN_HEIGHT - HINT_H, SCREEN_WIDTH, HINT_H, COLOR_TOAST_BG);
    renderer_draw_line(0, SCREEN_HEIGHT - HINT_H, SCREEN_WIDTH, SCREEN_HEIGHT - HINT_H, th->accent);
    renderer_draw_text_font(6, SCREEN_HEIGHT - HINT_H + 2,
        NX_TEXT(nexus_config_get()->lang,
                "[L/R] Prev/Next  [O] Back  [TRI] Delete",
                "[L/R] Назад/Вперёд  [O] Выход  [TRI] Удалить",
                "[L/R] まえ/つぎ  [O] もどる  [TRI] けす"),
        COLOR_GRAY, NEXUS_FONT_MICRO);
}
