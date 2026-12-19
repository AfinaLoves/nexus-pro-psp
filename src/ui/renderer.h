#ifndef NEXUS_RENDERER_H
#define NEXUS_RENDERER_H

#ifdef NEXUS_HOST_SIM
#include <stdint.h>
typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
#else
#include <psptypes.h>
#include <pspdisplay.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SCREEN_WIDTH    480
#define SCREEN_HEIGHT   272

#ifndef PSP_DISPLAY_PIXEL_FORMAT_565
#define PSP_DISPLAY_PIXEL_FORMAT_565    0
#endif
#ifndef PSP_DISPLAY_PIXEL_FORMAT_5551
#define PSP_DISPLAY_PIXEL_FORMAT_5551   1
#endif
#ifndef PSP_DISPLAY_PIXEL_FORMAT_4444
#define PSP_DISPLAY_PIXEL_FORMAT_4444   2
#endif
#ifndef PSP_DISPLAY_PIXEL_FORMAT_8888
#define PSP_DISPLAY_PIXEL_FORMAT_8888   3
#endif

#define COLOR_RGBA(r, g, b, a)  ((u32)((((u32)(a) & 0xFFu) << 24) | (((u32)(b) & 0xFFu) << 16) | (((u32)(g) & 0xFFu) << 8) | ((u32)(r) & 0xFFu)))
#define COLOR_RGB(r, g, b)      COLOR_RGBA(r, g, b, 255)

#define COLOR_GET_R(c)          ((u8)((c) & 0xFFu))
#define COLOR_GET_G(c)          ((u8)(((c) >> 8) & 0xFFu))
#define COLOR_GET_B(c)          ((u8)(((c) >> 16) & 0xFFu))
#define COLOR_GET_A(c)          ((u8)(((c) >> 24) & 0xFFu))

#define COLOR_WHITE             COLOR_RGBA(244, 248, 255, 255)
#define COLOR_BLACK             COLOR_RGBA(0, 0, 0, 255)
#define COLOR_RED               COLOR_RGBA(255, 76, 96, 255)
#define COLOR_GREEN             COLOR_RGBA(72, 238, 146, 255)
#define COLOR_YELLOW            COLOR_RGBA(255, 208, 72, 255)
#define COLOR_CYAN              COLOR_RGBA(0, 224, 255, 255)
#define COLOR_GRAY              COLOR_RGBA(146, 160, 182, 255)
#define COLOR_DARK_GRAY         COLOR_RGBA(44, 52, 68, 255)
#define COLOR_TOAST_BG          COLOR_RGBA(14, 18, 28, 240)
#define COLOR_PANEL_BG          COLOR_RGBA(15, 20, 32, 248)
#define COLOR_TRANSPARENT       COLOR_RGBA(0, 0, 0, 0)

typedef enum {
    NEXUS_FONT_BODY  = 0,  /* 11px Segoe UI AA proportional */
    NEXUS_FONT_TITLE = 1,  /* 13px Segoe UI Bold AA proportional */
    NEXUS_FONT_MICRO = 2   /* 9px  Segoe UI Bold AA compact */
} NexusFontId;

typedef struct {
    const char *name;
    u32 bg_top;
    u32 bg_bot;
    u32 card_bg;
    u32 card_sel_top;
    u32 card_sel_bot;
    u32 border;
    u32 border_hi;
    u32 accent;
    u32 accent_soft;
    u32 text_main;
    u32 text_dim;
    u32 ok;
    u32 warn;
    u32 err;
} NexusTheme;

#define NEXUS_THEME_COUNT 12
const NexusTheme* renderer_get_theme(int theme_id);

/* Offscreen / VRAM draw target (lock-free reentrancy for worker-thread compositing) */
typedef struct {
    void *vram;
    int   stride;
    int   width;
    int   height;
    int   format;
    int   is_sprite; /* 1 = cached ARGB8888 Porter-Duff sprite, 0 = direct framebuffer */
} NexusDrawTarget;

/* Framebuffer context */
void  renderer_set_framebuffer(void *vram, int bufferwidth, int pixelformat);
void* renderer_get_framebuffer(void);
const NexusDrawTarget* renderer_vram_target(void);
void  renderer_set_stipple_mode(int enabled);
int   renderer_get_stipple_mode(void);
void  renderer_blit_sprite(int dst_x, int dst_y, int w, int h, const u32 *spr, int spr_stride);

/* Explicit-target drawing primitives (thread-safe for offscreen sprite composition) */
void renderer_t_draw_pixel(const NexusDrawTarget *t, int x, int y, u32 color);
void renderer_t_draw_line(const NexusDrawTarget *t, int x0, int y0, int x1, int y1, u32 color);
void renderer_t_draw_rect(const NexusDrawTarget *t, int x, int y, int w, int h, u32 color);
void renderer_t_fill_rect(const NexusDrawTarget *t, int x, int y, int w, int h, u32 color);
void renderer_t_fill_round_rect(const NexusDrawTarget *t, int x, int y, int w, int h, int r, u32 color);
void renderer_t_fill_round_rect_grad_v(const NexusDrawTarget *t, int x, int y, int w, int h, int r, u32 col_top, u32 col_bot);
void renderer_t_draw_round_rect(const NexusDrawTarget *t, int x, int y, int w, int h, int r, u32 color);
void renderer_t_fill_circle(const NexusDrawTarget *t, int cx, int cy, int r, u32 color);
void renderer_t_draw_text_font(const NexusDrawTarget *t, int x, int y, const char *str, u32 color, NexusFontId font_id);
void renderer_t_draw_pill(const NexusDrawTarget *t, int x, int y, int w, int h, u32 bg, u32 border, const char *text, u32 text_col, NexusFontId font_id);
void renderer_t_draw_slider(const NexusDrawTarget *t, int x, int y, int w, int h, int val, int max_val, u32 accent_col, u32 track_col);
void renderer_t_draw_battery_icon(const NexusDrawTarget *t, int x, int y, int pct, u32 col);
void renderer_t_draw_battery_charging_bolt(const NexusDrawTarget *t, int x, int y);
void renderer_draw_battery_charging_bolt(int x, int y);
void renderer_t_draw_sparkline(const NexusDrawTarget *t, int x, int y, int w, int h, const u16 *ft_ms10, int count, int head, u32 accent_col);

/* Core primitives */
void renderer_draw_pixel(int x, int y, u32 color);
void renderer_draw_line(int x0, int y0, int x1, int y1, u32 color);
void renderer_draw_rect(int x, int y, int w, int h, u32 color);
void renderer_fill_rect(int x, int y, int w, int h, u32 color);
void renderer_fill_rect_grad_v(int x, int y, int w, int h, u32 col_top, u32 col_bot);

/* Anti-aliased rounded primitives & shadows */
void renderer_fill_round_rect(int x, int y, int w, int h, int r, u32 color);
void renderer_fill_round_rect_grad_v(int x, int y, int w, int h, int r, u32 col_top, u32 col_bot);
void renderer_draw_round_rect(int x, int y, int w, int h, int r, u32 color);
void renderer_draw_shadow_round_rect(int x, int y, int w, int h, int r, int spread, u8 max_alpha);
void renderer_fill_circle(int cx, int cy, int r, u32 color);
void renderer_draw_circle(int cx, int cy, int r, u32 color);
void renderer_dim_screen(u8 alpha);

/* 4-bit Anti-Aliased proportional text */
void renderer_draw_text_font(int x, int y, const char *str, u32 color, NexusFontId font_id);
void renderer_draw_text_shadow_font(int x, int y, const char *str, u32 color, u32 shadow_color, NexusFontId font_id);
int  renderer_get_text_width_font(const char *str, NexusFontId font_id);
int  renderer_get_font_height(NexusFontId font_id);

/* Legacy-compatible helpers (now backed by 4-bit AA Body font) */
void renderer_draw_char(int x, int y, u16 unicode_char, u32 color);
void renderer_draw_text(int x, int y, const char *str, u32 color);
void renderer_draw_text_shadow(int x, int y, const char *str, u32 color, u32 shadow_color);
void renderer_draw_text_format(int x, int y, u32 color, const char *fmt, ...);
int  renderer_get_text_width(const char *str);

/* Commercial UI widgets */
void renderer_draw_pill(int x, int y, int w, int h, u32 bg, u32 border, const char *text, u32 text_col, NexusFontId font_id);
void renderer_draw_toggle(int x, int y, int on, u32 accent_col);
void renderer_draw_slider(int x, int y, int w, int h, int val, int max_val, u32 accent_col, u32 track_col);
void renderer_draw_battery_icon(int x, int y, int pct, u32 col);
void renderer_draw_sparkline(int x, int y, int w, int h, const u16 *ft_ms10, int count, int head, u32 accent_col);

/* Fast zero-snprintf integer formatting helpers for hot paths */
char* nexus_fast_itoa(char *dst, int val);
char* nexus_fast_strcpy(char *dst, const char *src);

#ifdef __cplusplus
}
#endif

#endif /* NEXUS_RENDERER_H */
