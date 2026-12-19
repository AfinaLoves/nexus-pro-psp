/* Project Nexus Pro v3.0 - Anti-Aliased Direct Framebuffer UI Engine */

#include "renderer.h"
#include "font_compact.h"
#include "font_jp.h"

#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#endif
#include <stdarg.h>
#include <string.h>

#ifndef abs
#define abs(x) ((x) < 0 ? -(x) : (x))
#endif

/* ============================================================================
 * Curated Commercial UI Themes
 * ============================================================================ */

static const NexusTheme s_themes[NEXUS_THEME_COUNT] = {
    /* 0: CYBER CYAN (Signature Nexus Pro) */
    {
        "CYBER CYAN",
        COLOR_RGBA(14, 20, 34, 255),
        COLOR_RGBA(8, 12, 22, 255),
        COLOR_RGBA(20, 29, 46, 255),
        COLOR_RGBA(16, 62, 88, 255),
        COLOR_RGBA(12, 42, 64, 255),
        COLOR_RGBA(44, 62, 88, 255),
        COLOR_RGBA(0, 224, 255, 255),
        COLOR_RGBA(0, 224, 255, 255),
        COLOR_RGBA(14, 52, 74, 255),
        COLOR_RGBA(240, 246, 255, 255),
        COLOR_RGBA(142, 160, 188, 255),
        COLOR_RGBA(72, 238, 148, 255),
        COLOR_RGBA(255, 206, 72, 255),
        COLOR_RGBA(255, 82, 102, 255)
    },
    /* 1: PS5 MIDNIGHT */
    {
        "PS5 MIDNIGHT",
        COLOR_RGBA(15, 19, 38, 255),
        COLOR_RGBA(9, 11, 24, 255),
        COLOR_RGBA(24, 30, 56, 255),
        COLOR_RGBA(38, 66, 148, 255),
        COLOR_RGBA(26, 46, 112, 255),
        COLOR_RGBA(54, 68, 112, 255),
        COLOR_RGBA(96, 168, 255, 255),
        COLOR_RGBA(88, 158, 255, 255),
        COLOR_RGBA(28, 42, 86, 255),
        COLOR_RGBA(246, 248, 255, 255),
        COLOR_RGBA(152, 166, 202, 255),
        COLOR_RGBA(84, 236, 168, 255),
        COLOR_RGBA(255, 212, 88, 255),
        COLOR_RGBA(255, 88, 116, 255)
    },
    /* 2: CRIMSON PRO */
    {
        "CRIMSON PRO",
        COLOR_RGBA(24, 15, 20, 255),
        COLOR_RGBA(14, 9, 13, 255),
        COLOR_RGBA(38, 23, 30, 255),
        COLOR_RGBA(126, 28, 46, 255),
        COLOR_RGBA(88, 18, 32, 255),
        COLOR_RGBA(78, 46, 56, 255),
        COLOR_RGBA(255, 76, 104, 255),
        COLOR_RGBA(255, 76, 104, 255),
        COLOR_RGBA(66, 22, 34, 255),
        COLOR_RGBA(252, 244, 246, 255),
        COLOR_RGBA(182, 150, 160, 255),
        COLOR_RGBA(92, 236, 146, 255),
        COLOR_RGBA(255, 196, 70, 255),
        COLOR_RGBA(255, 72, 82, 255)
    },
    /* 3: EMERALD MATRIX */
    {
        "EMERALD",
        COLOR_RGBA(12, 24, 20, 255),
        COLOR_RGBA(7, 15, 13, 255),
        COLOR_RGBA(18, 38, 32, 255),
        COLOR_RGBA(18, 86, 62, 255),
        COLOR_RGBA(12, 60, 44, 255),
        COLOR_RGBA(42, 80, 66, 255),
        COLOR_RGBA(64, 240, 168, 255),
        COLOR_RGBA(64, 240, 168, 255),
        COLOR_RGBA(16, 56, 42, 255),
        COLOR_RGBA(238, 255, 248, 255),
        COLOR_RGBA(140, 182, 166, 255),
        COLOR_RGBA(80, 248, 152, 255),
        COLOR_RGBA(255, 214, 78, 255),
        COLOR_RGBA(255, 92, 102, 255)
    },
    /* 4: OLED MONO (Crisp Minimal Graphite) */
    {
        "OLED MONO",
        COLOR_RGBA(14, 15, 18, 255),
        COLOR_RGBA(7, 8, 10, 255),
        COLOR_RGBA(24, 26, 30, 255),
        COLOR_RGBA(56, 60, 68, 255),
        COLOR_RGBA(38, 41, 48, 255),
        COLOR_RGBA(58, 62, 70, 255),
        COLOR_RGBA(236, 240, 248, 255),
        COLOR_RGBA(236, 240, 248, 255),
        COLOR_RGBA(44, 48, 56, 255),
        COLOR_RGBA(250, 252, 255, 255),
        COLOR_RGBA(154, 160, 172, 255),
        COLOR_RGBA(92, 238, 154, 255),
        COLOR_RGBA(255, 208, 82, 255),
        COLOR_RGBA(255, 86, 98, 255)
    },
    /* 5: AMBER RETRO (Warm Pip-Boy / Studio Gold) */
    {
        "AMBER RETRO",
        COLOR_RGBA(24, 18, 12, 255),
        COLOR_RGBA(14, 10, 7, 255),
        COLOR_RGBA(36, 28, 18, 255),
        COLOR_RGBA(104, 68, 20, 255),
        COLOR_RGBA(74, 46, 14, 255),
        COLOR_RGBA(78, 60, 38, 255),
        COLOR_RGBA(255, 188, 64, 255),
        COLOR_RGBA(255, 188, 64, 255),
        COLOR_RGBA(64, 44, 18, 255),
        COLOR_RGBA(255, 246, 230, 255),
        COLOR_RGBA(186, 162, 128, 255),
        COLOR_RGBA(126, 236, 132, 255),
        COLOR_RGBA(255, 210, 74, 255),
        COLOR_RGBA(255, 88, 78, 255)
    },
    /* 6: SYNTH VIOLET (Soft Neon Amethyst) */
    {
        "SYNTH VIOLET",
        COLOR_RGBA(20, 15, 34, 255),
        COLOR_RGBA(12, 8, 22, 255),
        COLOR_RGBA(32, 24, 52, 255),
        COLOR_RGBA(88, 44, 148, 255),
        COLOR_RGBA(62, 30, 108, 255),
        COLOR_RGBA(70, 52, 106, 255),
        COLOR_RGBA(188, 118, 255, 255),
        COLOR_RGBA(188, 118, 255, 255),
        COLOR_RGBA(56, 32, 92, 255),
        COLOR_RGBA(246, 240, 255, 255),
        COLOR_RGBA(168, 152, 198, 255),
        COLOR_RGBA(88, 242, 168, 255),
        COLOR_RGBA(255, 204, 86, 255),
        COLOR_RGBA(255, 84, 124, 255)
    },
    /* 7: FROST ICE (Clean Arctic Slate) */
    {
        "FROST ICE",
        COLOR_RGBA(14, 24, 34, 255),
        COLOR_RGBA(8, 15, 24, 255),
        COLOR_RGBA(22, 36, 52, 255),
        COLOR_RGBA(34, 84, 118, 255),
        COLOR_RGBA(22, 58, 86, 255),
        COLOR_RGBA(54, 82, 108, 255),
        COLOR_RGBA(140, 224, 255, 255),
        COLOR_RGBA(140, 224, 255, 255),
        COLOR_RGBA(26, 58, 82, 255),
        COLOR_RGBA(244, 250, 255, 255),
        COLOR_RGBA(154, 182, 204, 255),
        COLOR_RGBA(96, 242, 178, 255),
        COLOR_RGBA(255, 214, 96, 255),
        COLOR_RGBA(255, 96, 112, 255)
    },
    /* 8: OLED MATRIX (Deep Black + Matrix Green) */
    {
        "OLED MATRIX",
        COLOR_RGBA(2, 6, 3, 255),
        COLOR_RGBA(0, 2, 1, 255),
        COLOR_RGBA(6, 16, 9, 255),
        COLOR_RGBA(10, 64, 30, 255),
        COLOR_RGBA(6, 42, 20, 255),
        COLOR_RGBA(20, 52, 30, 255),
        COLOR_RGBA(56, 255, 120, 255),
        COLOR_RGBA(56, 255, 120, 255),
        COLOR_RGBA(8, 40, 20, 255),
        COLOR_RGBA(224, 255, 236, 255),
        COLOR_RGBA(110, 176, 132, 255),
        COLOR_RGBA(64, 255, 132, 255),
        COLOR_RGBA(255, 216, 74, 255),
        COLOR_RGBA(255, 84, 96, 255)
    },
    /* 9: SUNSET VAPOR (Dark Indigo + Rose Peach) */
    {
        "SUNSET VAPOR",
        COLOR_RGBA(22, 16, 40, 255),
        COLOR_RGBA(13, 9, 26, 255),
        COLOR_RGBA(36, 26, 60, 255),
        COLOR_RGBA(120, 52, 110, 255),
        COLOR_RGBA(84, 36, 80, 255),
        COLOR_RGBA(84, 56, 96, 255),
        COLOR_RGBA(255, 158, 176, 255),
        COLOR_RGBA(255, 178, 148, 255),
        COLOR_RGBA(70, 34, 74, 255),
        COLOR_RGBA(255, 244, 240, 255),
        COLOR_RGBA(178, 156, 196, 255),
        COLOR_RGBA(96, 240, 176, 255),
        COLOR_RGBA(255, 206, 96, 255),
        COLOR_RGBA(255, 92, 128, 255)
    },
    /* 10: PIP-BOY AMBER (Bunker Amber Phosphor) */
    {
        "PIP-BOY",
        COLOR_RGBA(16, 12, 4, 255),
        COLOR_RGBA(9, 7, 2, 255),
        COLOR_RGBA(28, 22, 8, 255),
        COLOR_RGBA(96, 70, 16, 255),
        COLOR_RGBA(66, 46, 10, 255),
        COLOR_RGBA(72, 56, 24, 255),
        COLOR_RGBA(255, 176, 48, 255),
        COLOR_RGBA(255, 176, 48, 255),
        COLOR_RGBA(52, 38, 12, 255),
        COLOR_RGBA(255, 240, 208, 255),
        COLOR_RGBA(176, 142, 84, 255),
        COLOR_RGBA(196, 255, 120, 255),
        COLOR_RGBA(255, 200, 64, 255),
        COLOR_RGBA(255, 96, 64, 255)
    },
    /* 11: PS5 ARCTIC (Cold Ice Blue / White) */
    {
        "PS5 ARCTIC",
        COLOR_RGBA(18, 26, 38, 255),
        COLOR_RGBA(11, 17, 27, 255),
        COLOR_RGBA(28, 40, 58, 255),
        COLOR_RGBA(52, 110, 160, 255),
        COLOR_RGBA(36, 78, 118, 255),
        COLOR_RGBA(62, 92, 124, 255),
        COLOR_RGBA(168, 224, 255, 255),
        COLOR_RGBA(196, 236, 255, 255),
        COLOR_RGBA(34, 66, 96, 255),
        COLOR_RGBA(248, 252, 255, 255),
        COLOR_RGBA(158, 184, 208, 255),
        COLOR_RGBA(110, 240, 190, 255),
        COLOR_RGBA(255, 216, 104, 255),
        COLOR_RGBA(255, 104, 128, 255)
    }
};

const NexusTheme* renderer_get_theme(int theme_id) {
    if (theme_id < 0 || theme_id >= NEXUS_THEME_COUNT) theme_id = 0;
    return &s_themes[theme_id];
}

/* Internal Framebuffer Context */
static NexusDrawTarget s_vram_target = { NULL, 512, SCREEN_WIDTH, SCREEN_HEIGHT, PSP_DISPLAY_PIXEL_FORMAT_8888, 0 };

void renderer_set_framebuffer(void *vram, int bufferwidth, int pixelformat) {
    s_vram_target.vram      = vram;
    s_vram_target.stride    = bufferwidth;
    s_vram_target.width     = SCREEN_WIDTH;
    s_vram_target.height    = SCREEN_HEIGHT;
    s_vram_target.format    = pixelformat;
    s_vram_target.is_sprite = 0;
}

void* renderer_get_framebuffer(void) {
    return s_vram_target.vram;
}

const NexusDrawTarget* renderer_vram_target(void) {
    return &s_vram_target;
}

/* ============================================================================
 * Fast Integer Color Math & Blending (Zero Float / Zero Division)
 * ============================================================================ */

static inline u32 lerp_color(u32 c0, u32 c1, int t, int tmax) {
    if (tmax <= 0 || t <= 0) return c0;
    if (t >= tmax) return c1;
    int r0 = (int)(c0 & 0xFFu),         r1 = (int)(c1 & 0xFFu);
    int g0 = (int)((c0 >> 8) & 0xFFu),  g1 = (int)((c1 >> 8) & 0xFFu);
    int b0 = (int)((c0 >> 16) & 0xFFu), b1 = (int)((c1 >> 16) & 0xFFu);
    int a0 = (int)((c0 >> 24) & 0xFFu), a1 = (int)((c1 >> 24) & 0xFFu);
    int r = r0 + ((r1 - r0) * t) / tmax;
    int g = g0 + ((g1 - g0) * t) / tmax;
    int b = b0 + ((b1 - b0) * t) / tmax;
    int a = a0 + ((a1 - a0) * t) / tmax;
    return COLOR_RGBA(r, g, b, a);
}

static inline u32 scale_alpha(u32 color, u32 cov255) {
    u32 a = (color >> 24) & 0xFFu;
    u32 na = (a * cov255 + 128u) >> 8;
    return (color & 0x00FFFFFFu) | (na << 24);
}

static inline u32 blend_rgba8888(u32 dst, u32 src) {
    u32 a = (src >> 24) & 0xFFu;
    if (a == 255u) return src;
    if (a == 0u) return dst;
    u32 inv_a = 255u - a;
    u32 rb = (((src & 0x00FF00FFu) * a + (dst & 0x00FF00FFu) * inv_a + 0x00800080u) >> 8) & 0x00FF00FFu;
    u32 g  = ((((src >> 8) & 0xFFu) * a + ((dst >> 8) & 0xFFu) * inv_a + 128u) >> 8) & 0xFFu;
    return rb | (g << 8) | 0xFF000000u;
}

static inline u32 premul_rgba(u32 src) {
    u32 sa = (src >> 24) & 0xFFu;
    if (sa == 255u) return src;
    if (sa == 0u) return 0u;
    u32 r = ((src & 0xFFu) * sa + 128u) >> 8;
    u32 g = (((src >> 8) & 0xFFu) * sa + 128u) >> 8;
    u32 b = (((src >> 16) & 0xFFu) * sa + 128u) >> 8;
    return (sa << 24) | (b << 16) | (g << 8) | r;
}

static inline u32 sprite_blend_over(u32 dst_pm, u32 src_straight) {
    u32 sa = (src_straight >> 24) & 0xFFu;
    if (sa == 0u) return dst_pm;
    u32 src_pm = premul_rgba(src_straight);
    u32 da = (dst_pm >> 24) & 0xFFu;
    if (sa == 255u || da == 0u) return src_pm;
    u32 inv = 255u - sa;
    u32 r = (src_pm & 0xFFu) + (((dst_pm & 0xFFu) * inv + 128u) >> 8);
    u32 g = ((src_pm >> 8) & 0xFFu) + ((((dst_pm >> 8) & 0xFFu) * inv + 128u) >> 8);
    u32 b = ((src_pm >> 16) & 0xFFu) + ((((dst_pm >> 16) & 0xFFu) * inv + 128u) >> 8);
    u32 oa = sa + ((da * inv + 128u) >> 8);
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    if (oa > 255u) oa = 255u;
    return (oa << 24) | (b << 16) | (g << 8) | r;
}

static inline u32 blend_premul_on_8888(u32 dst, u32 src_pm) {
    u32 a = (src_pm >> 24) & 0xFFu;
    if (a == 255u) return src_pm;
    if (a == 0u) return dst;
    u32 inv = 255u - a;
    u32 r = (src_pm & 0xFFu) + (((dst & 0xFFu) * inv + 128u) >> 8);
    u32 g = ((src_pm >> 8) & 0xFFu) + ((((dst >> 8) & 0xFFu) * inv + 128u) >> 8);
    u32 b = ((src_pm >> 16) & 0xFFu) + ((((dst >> 16) & 0xFFu) * inv + 128u) >> 8);
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    return 0xFF000000u | (b << 16) | (g << 8) | r;
}

static inline u16 pack_565(u32 c) {
    return (u16)(((c & 0xF8u) >> 3) | (((c >> 10) & 0x3Fu) << 5) | (((c >> 19) & 0x1Fu) << 11));
}
static inline u16 pack_5551(u32 c) {
    return (u16)(0x8000u | ((c & 0xF8u) >> 3) | (((c >> 11) & 0x1Fu) << 5) | (((c >> 19) & 0x1Fu) << 10));
}
static inline u16 pack_4444(u32 c) {
    return (u16)(0xF000u | ((c & 0xF0u) >> 4) | (((c >> 12) & 0x0Fu) << 4) | (((c >> 20) & 0x0Fu) << 8));
}

static inline u16 blend_rgba565(u16 dst, u32 src) {
    u32 a = (src >> 24) & 0xFFu;
    if (a == 0u) return dst;
    if (a == 255u) return pack_565(src);
    u32 inv_a = 255u - a;
    u32 sr = (src & 0xFFu) >> 3, sg = ((src >> 8) & 0xFFu) >> 2, sb = ((src >> 16) & 0xFFu) >> 3;
    u32 dr = dst & 0x1Fu, dg = (dst >> 5) & 0x3Fu, db = (dst >> 11) & 0x1Fu;
    u32 r = (sr * a + dr * inv_a + 128u) >> 8;
    u32 g = (sg * a + dg * inv_a + 128u) >> 8;
    u32 b = (sb * a + db * inv_a + 128u) >> 8;
    return (u16)((b << 11) | (g << 5) | r);
}

static inline u16 blend_rgba5551(u16 dst, u32 src) {
    u32 a = (src >> 24) & 0xFFu;
    if (a == 0u) return dst;
    if (a == 255u) return pack_5551(src);
    u32 inv_a = 255u - a;
    u32 sr = (src & 0xFFu) >> 3, sg = ((src >> 8) & 0xFFu) >> 3, sb = ((src >> 16) & 0xFFu) >> 3;
    u32 dr = dst & 0x1Fu, dg = (dst >> 5) & 0x1Fu, db = (dst >> 10) & 0x1Fu;
    u32 r = (sr * a + dr * inv_a + 128u) >> 8;
    u32 g = (sg * a + dg * inv_a + 128u) >> 8;
    u32 b = (sb * a + db * inv_a + 128u) >> 8;
    return (u16)(0x8000u | (b << 10) | (g << 5) | r);
}

static inline u16 blend_rgba4444(u16 dst, u32 src) {
    u32 a = (src >> 24) & 0xFFu;
    if (a == 0u) return dst;
    if (a == 255u) return pack_4444(src);
    u32 inv_a = 255u - a;
    u32 sr = (src & 0xFFu) >> 4, sg = ((src >> 8) & 0xFFu) >> 4, sb = ((src >> 16) & 0xFFu) >> 4;
    u32 dr = dst & 0x0Fu, dg = (dst >> 4) & 0x0Fu, db = (dst >> 8) & 0x0Fu;
    u32 r = (sr * a + dr * inv_a + 128u) >> 8;
    u32 g = (sg * a + dg * inv_a + 128u) >> 8;
    u32 b = (sb * a + db * inv_a + 128u) >> 8;
    return (u16)(0xF000u | (b << 8) | (g << 4) | r);
}

static volatile int s_stipple_active = 0;

void renderer_set_stipple_mode(int enabled) {
    s_stipple_active = enabled ? 1 : 0;
}

int renderer_get_stipple_mode(void) {
    return s_stipple_active;
}

#ifndef NEXUS_HOST_SIM
/* Zero-VRAM-read 4x4 Bayer stipple: only used in live games at <= 333 MHz
 * so translucent HUD never stalls eDRAM audio-DMA on stock clocks.
 * At > 333 MHz or when menu/VSH is open, smooth alpha-blend is used. */
static const u8 s_bayer4[4][4] = {
    {  8u, 136u,  40u, 168u },
    { 200u,  72u, 232u, 104u },
    {  56u, 184u,  24u, 152u },
    { 248u, 120u, 216u,  88u }
};
#endif

static inline void t_draw_hline_fast(const NexusDrawTarget *t, int x, int y, int w, u32 color) {
    if (!t || !t->vram || w <= 0 || (u32)y >= (u32)t->height) return;
    u32 a = (color >> 24) & 0xFFu;
    if (a == 0u) return;
    if (x < 0) { w += x; x = 0; }
    if (x + w > t->width) w = t->width - x;
    if (w <= 0) return;

    if (t->is_sprite) {
        u32 *p = ((u32 *)t->vram) + y * t->stride + x;
        if (a == 255u) {
            for (int c = 0; c < w; c++) p[c] = color;
        } else {
            u32 src_pm = premul_rgba(color);
            u32 inv = 255u - a;
            for (int c = 0; c < w; c++) {
                u32 dp = p[c];
                if ((dp >> 24) == 0u) { p[c] = src_pm; continue; }
                u32 da = dp >> 24;
                u32 r = (src_pm & 0xFFu) + (((dp & 0xFFu) * inv + 128u) >> 8);
                u32 g = ((src_pm >> 8) & 0xFFu) + ((((dp >> 8) & 0xFFu) * inv + 128u) >> 8);
                u32 b = ((src_pm >> 16) & 0xFFu) + ((((dp >> 16) & 0xFFu) * inv + 128u) >> 8);
                u32 oa = a + ((da * inv + 128u) >> 8);
                if (r > 255u) r = 255u;
                if (g > 255u) g = 255u;
                if (b > 255u) b = 255u;
                if (oa > 255u) oa = 255u;
                p[c] = (oa << 24) | (b << 16) | (g << 8) | r;
            }
        }
        return;
    }

    if (t->format == PSP_DISPLAY_PIXEL_FORMAT_8888) {
        u32 *p = ((u32 *)t->vram) + y * t->stride + x;
        if (a == 255u) {
            int c = 0;
            for (; c + 3 < w; c += 4) {
                p[c] = color; p[c + 1] = color; p[c + 2] = color; p[c + 3] = color;
            }
            for (; c < w; c++) p[c] = color;
        } else {
#ifndef NEXUS_HOST_SIM
            if (s_stipple_active) {
                u32 op = color | 0xFF000000u;
                const u8 *br = s_bayer4[y & 3];
                for (int c = 0; c < w; c++) { if (a > br[(x + c) & 3]) p[c] = op; }
            } else {
                for (int c = 0; c < w; c++) p[c] = blend_rgba8888(p[c], color);
            }
#else
            for (int c = 0; c < w; c++) p[c] = blend_rgba8888(p[c], color);
#endif
        }
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_565) {
        u16 *p = ((u16 *)t->vram) + y * t->stride + x;
        if (a == 255u) { u16 c16 = pack_565(color); for (int c = 0; c < w; c++) p[c] = c16; }
        else {
#ifndef NEXUS_HOST_SIM
            if (s_stipple_active) {
                u16 c16 = pack_565(color);
                const u8 *br = s_bayer4[y & 3];
                for (int c = 0; c < w; c++) { if (a > br[(x + c) & 3]) p[c] = c16; }
            } else {
                for (int c = 0; c < w; c++) p[c] = blend_rgba565(p[c], color);
            }
#else
            for (int c = 0; c < w; c++) p[c] = blend_rgba565(p[c], color);
#endif
        }
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_5551) {
        u16 *p = ((u16 *)t->vram) + y * t->stride + x;
        if (a == 255u) { u16 c16 = pack_5551(color); for (int c = 0; c < w; c++) p[c] = c16; }
        else {
#ifndef NEXUS_HOST_SIM
            if (s_stipple_active) {
                u16 c16 = pack_5551(color);
                const u8 *br = s_bayer4[y & 3];
                for (int c = 0; c < w; c++) { if (a > br[(x + c) & 3]) p[c] = c16; }
            } else {
                for (int c = 0; c < w; c++) p[c] = blend_rgba5551(p[c], color);
            }
#else
            for (int c = 0; c < w; c++) p[c] = blend_rgba5551(p[c], color);
#endif
        }
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_4444) {
        u16 *p = ((u16 *)t->vram) + y * t->stride + x;
        if (a == 255u) { u16 c16 = pack_4444(color); for (int c = 0; c < w; c++) p[c] = c16; }
        else {
#ifndef NEXUS_HOST_SIM
            if (s_stipple_active) {
                u16 c16 = pack_4444(color);
                const u8 *br = s_bayer4[y & 3];
                for (int c = 0; c < w; c++) { if (a > br[(x + c) & 3]) p[c] = c16; }
            } else {
                for (int c = 0; c < w; c++) p[c] = blend_rgba4444(p[c], color);
            }
#else
            for (int c = 0; c < w; c++) p[c] = blend_rgba4444(p[c], color);
#endif
        }
    }
}

void renderer_t_draw_pixel(const NexusDrawTarget *t, int x, int y, u32 color) {
    if (!t || !t->vram || (u32)x >= (u32)t->width || (u32)y >= (u32)t->height) return;
    u32 a = (color >> 24) & 0xFFu;
    if (a == 0u) return;

    if (t->is_sprite) {
        u32 *p = ((u32 *)t->vram) + y * t->stride + x;
        *p = sprite_blend_over(*p, color);
        return;
    }

#ifndef NEXUS_HOST_SIM
    if (s_stipple_active && a < 255u) {
        if (a <= s_bayer4[y & 3][x & 3]) return;
        a = 255u;
        color |= 0xFF000000u;
    }
#endif

    if (t->format == PSP_DISPLAY_PIXEL_FORMAT_8888) {
        u32 *p = ((u32 *)t->vram) + y * t->stride + x;
        *p = (a == 255u) ? color : blend_rgba8888(*p, color);
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_565) {
        u16 *p = ((u16 *)t->vram) + y * t->stride + x;
        *p = (a == 255u) ? pack_565(color) : blend_rgba565(*p, color);
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_5551) {
        u16 *p = ((u16 *)t->vram) + y * t->stride + x;
        *p = (a == 255u) ? pack_5551(color) : blend_rgba5551(*p, color);
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_4444) {
        u16 *p = ((u16 *)t->vram) + y * t->stride + x;
        *p = (a == 255u) ? pack_4444(color) : blend_rgba4444(*p, color);
    }
}

void renderer_draw_pixel(int x, int y, u32 color) {
    renderer_t_draw_pixel(&s_vram_target, x, y, color);
}

void renderer_t_fill_rect(const NexusDrawTarget *t, int x, int y, int w, int h, u32 color) {
    if (!t || !t->vram || w <= 0 || h <= 0) return;
    if ((color >> 24) == 0u) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > t->width)  w = t->width - x;
    if (y + h > t->height) h = t->height - y;
    if (w <= 0 || h <= 0) return;
    for (int r = 0; r < h; r++) {
        t_draw_hline_fast(t, x, y + r, w, color);
    }
}

void renderer_fill_rect(int x, int y, int w, int h, u32 color) {
    renderer_t_fill_rect(&s_vram_target, x, y, w, h, color);
}

void renderer_fill_rect_grad_v(int x, int y, int w, int h, u32 col_top, u32 col_bot) {
    if (!s_vram_target.vram || w <= 0 || h <= 0) return;
    int hm = (h > 1) ? (h - 1) : 1;
    for (int r = 0; r < h; r++) {
        t_draw_hline_fast(&s_vram_target, x, y + r, w, lerp_color(col_top, col_bot, r, hm));
    }
}

void renderer_t_draw_rect(const NexusDrawTarget *t, int x, int y, int w, int h, u32 color) {
    if (w <= 0 || h <= 0) return;
    t_draw_hline_fast(t, x, y, w, color);
    t_draw_hline_fast(t, x, y + h - 1, w, color);
    if (h > 2) {
        renderer_t_fill_rect(t, x, y + 1, 1, h - 2, color);
        renderer_t_fill_rect(t, x + w - 1, y + 1, 1, h - 2, color);
    }
}

void renderer_draw_rect(int x, int y, int w, int h, u32 color) {
    renderer_t_draw_rect(&s_vram_target, x, y, w, h, color);
}

/* ============================================================================
 * Smooth Anti-Aliased Rounded Rectangles (Precomputed O(1) LUT for r <= 12)
 * ============================================================================ */

/* 4x4 coverage computed by the fallback below, packed by radius
 * and lower triangle (x and y are interchangeable). No lazy writes in hooks. */
static const u16 corner_start[] = {0,0,1,4,10,20,35,56,84,120,165,220,286};
static const u8 corner_coverage[] = {
    207,96,239,255,16,143,255,255,255,255,0,48,239,175,255,255,
    255,255,255,255,0,0,159,80,255,255,207,255,255,255,255,255,
    255,255,255,0,0,16,16,207,255,112,255,255,255,207,255,255,
    255,255,255,255,255,255,255,255,0,0,0,0,96,255,32,239,
    255,255,143,255,255,255,255,207,255,255,255,255,255,255,255,255,
    255,255,255,255,0,0,0,0,16,207,0,143,255,255,48,255,
    255,255,255,159,255,255,255,255,255,223,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,0,0,0,0,0,48,0,48,
    239,255,0,191,255,255,255,80,255,255,255,255,255,159,255,255,
    255,255,255,255,223,255,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,0,0,0,0,0,0,0,0,159,255,0,
    80,255,255,255,0,223,255,255,255,255,96,255,255,255,255,255,
    255,175,255,255,255,255,255,255,255,223,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,0,0,0,0,
    0,0,0,0,48,239,0,16,207,255,255,0,128,255,255,255,
    255,16,239,255,255,255,255,255,112,255,255,255,255,255,255,255,
    175,255,255,255,255,255,255,255,255,239,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,255,255,0,0,
    0,0,0,0,0,0,0,96,0,0,96,255,255,0,32,239,
    255,255,255,0,159,255,255,255,255,255,32,255,255,255,255,255,
    255,255,112,255,255,255,255,255,255,255,255,191,255,255,255,255,
    255,255,255,255,255,239,255,255,255,255,255,255,255,255,255,255,
    255,255,255,255,255,255,255,255,255,255,255,255,
};

static u32 corner_cov255(int dx, int dy, int r) {
    if (r >= 1 && r <= 12 && (u32)dx < (u32)r && (u32)dy < (u32)r) {
        if (dx > dy) { int tmp=dy; dy=dx; dx=tmp; }
        return corner_coverage[corner_start[r] + dy*(dy+1)/2 + dx];
    }
    int r4 = r * 4;
    int r4_sq = r4 * r4;
    int bx = dx * 4;
    int by = dy * 4;
    int hits = 0;
    for (int sy = 0; sy < 4; sy++) {
        int cy = (r4 - (by + sy)) * 2 - 1;
        int cy2 = (cy * cy) >> 2;
        for (int sx = 0; sx < 4; sx++) {
            int cx = (r4 - (bx + sx)) * 2 - 1;
            int cx2 = (cx * cx) >> 2;
            if (cx2 + cy2 <= r4_sq) hits++;
        }
    }
    return (u32)((hits * 255 + 8) >> 4);
}

static void t_draw_round_row_aa(const NexusDrawTarget *t, int x, int y, int w, int r, int dy, u32 color) {
    int span_l = r;
    int span_r;
    for (int dx = 0; dx < r; dx++) {
        u32 cov = corner_cov255(dx, dy, r);
        if (cov == 255u) {
            if (dx < span_l) span_l = dx;
            break;
        } else if (cov > 0u) {
            u32 c = scale_alpha(color, cov);
            renderer_t_draw_pixel(t, x + dx, y, c);
            renderer_t_draw_pixel(t, x + w - 1 - dx, y, c);
        }
    }
    span_r = w - span_l;
    if (span_r > span_l) {
        t_draw_hline_fast(t, x + span_l, y, span_r - span_l, color);
    }
}

void renderer_t_fill_round_rect(const NexusDrawTarget *t, int x, int y, int w, int h, int r, u32 color) {
    if (!t || !t->vram || w <= 0 || h <= 0) return;
    if ((color >> 24) == 0u) return;
    if (r <= 0) { renderer_t_fill_rect(t, x, y, w, h, color); return; }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    if (h > 2 * r) {
        renderer_t_fill_rect(t, x, y + r, w, h - 2 * r, color);
    }
    for (int dy = 0; dy < r; dy++) {
        t_draw_round_row_aa(t, x, y + dy, w, r, dy, color);
        t_draw_round_row_aa(t, x, y + h - 1 - dy, w, r, dy, color);
    }
}

void renderer_fill_round_rect(int x, int y, int w, int h, int r, u32 color) {
    renderer_t_fill_round_rect(&s_vram_target, x, y, w, h, r, color);
}

void renderer_t_fill_round_rect_grad_v(const NexusDrawTarget *t, int x, int y, int w, int h, int r, u32 col_top, u32 col_bot) {
    if (!t || !t->vram || w <= 0 || h <= 0) return;
    if (r <= 0) {
        int hm = (h > 1) ? (h - 1) : 1;
        for (int row = 0; row < h; row++) {
            t_draw_hline_fast(t, x, y + row, w, lerp_color(col_top, col_bot, row, hm));
        }
        return;
    }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    int hm = (h > 1) ? (h - 1) : 1;

    for (int row = 0; row < h; row++) {
        u32 c = lerp_color(col_top, col_bot, row, hm);
        if (row < r) {
            t_draw_round_row_aa(t, x, y + row, w, r, row, c);
        } else if (row >= h - r) {
            t_draw_round_row_aa(t, x, y + row, w, r, h - 1 - row, c);
        } else {
            t_draw_hline_fast(t, x, y + row, w, c);
        }
    }
}

void renderer_fill_round_rect_grad_v(int x, int y, int w, int h, int r, u32 col_top, u32 col_bot) {
    renderer_t_fill_round_rect_grad_v(&s_vram_target, x, y, w, h, r, col_top, col_bot);
}

void renderer_t_draw_round_rect(const NexusDrawTarget *t, int x, int y, int w, int h, int r, u32 color) {
    if (!t || !t->vram || w <= 0 || h <= 0) return;
    if ((color >> 24) == 0u) return;
    if (r <= 0) { renderer_t_draw_rect(t, x, y, w, h, color); return; }
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;

    t_draw_hline_fast(t, x + r, y, w - 2 * r, color);
    t_draw_hline_fast(t, x + r, y + h - 1, w - 2 * r, color);
    if (h > 2 * r) {
        renderer_t_fill_rect(t, x, y + r, 1, h - 2 * r, color);
        renderer_t_fill_rect(t, x + w - 1, y + r, 1, h - 2 * r, color);
    }

    for (int dy = 0; dy < r; dy++) {
        for (int dx = 0; dx < r; dx++) {
            u32 outer = corner_cov255(dx, dy, r);
            u32 inner = (dx >= 1 && dy >= 1 && r > 1) ? corner_cov255(dx - 1, dy - 1, r - 1) : 0u;
            u32 ring = (outer > inner) ? (outer - inner) : 0u;
            if (ring > 0u) {
                u32 c = scale_alpha(color, ring);
                renderer_t_draw_pixel(t, x + dx, y + dy, c);
                renderer_t_draw_pixel(t, x + w - 1 - dx, y + dy, c);
                renderer_t_draw_pixel(t, x + dx, y + h - 1 - dy, c);
                renderer_t_draw_pixel(t, x + w - 1 - dx, y + h - 1 - dy, c);
            }
        }
    }
}

void renderer_draw_round_rect(int x, int y, int w, int h, int r, u32 color) {
    renderer_t_draw_round_rect(&s_vram_target, x, y, w, h, r, color);
}

void renderer_draw_shadow_round_rect(int x, int y, int w, int h, int r, int spread, u8 max_alpha) {
    if (spread <= 0 || max_alpha == 0) return;
    for (int s = spread; s >= 1; s--) {
        u8 a = (u8)((max_alpha * (spread + 1 - s)) / (spread * 2));
        if (a > 0) {
            renderer_t_draw_round_rect(&s_vram_target, x - s, y - s + 2, w + s * 2, h + s * 2, r + s, COLOR_RGBA(0, 0, 0, a));
        }
    }
}

void renderer_t_fill_circle(const NexusDrawTarget *t, int cx, int cy, int r, u32 color) {
    if (r <= 0) { renderer_t_draw_pixel(t, cx, cy, color); return; }
    renderer_t_fill_round_rect(t, cx - r, cy - r, r * 2, r * 2, r, color);
}

void renderer_fill_circle(int cx, int cy, int r, u32 color) {
    renderer_t_fill_circle(&s_vram_target, cx, cy, r, color);
}

void renderer_draw_circle(int cx, int cy, int r, u32 color) {
    if (r <= 0) { renderer_draw_pixel(cx, cy, color); return; }
    renderer_t_draw_round_rect(&s_vram_target, cx - r, cy - r, r * 2, r * 2, r, color);
}

void renderer_t_draw_line(const NexusDrawTarget *t, int x0, int y0, int x1, int y1, u32 color) {
    if (y0 == y1) {
        if (x0 > x1) { int tmp = x0; x0 = x1; x1 = tmp; }
        t_draw_hline_fast(t, x0, y0, x1 - x0 + 1, color);
        return;
    }
    int dx = abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    while (1) {
        renderer_t_draw_pixel(t, x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void renderer_draw_line(int x0, int y0, int x1, int y1, u32 color) {
    renderer_t_draw_line(&s_vram_target, x0, y0, x1, y1, color);
}

void renderer_dim_screen(u8 alpha) {
    if (alpha == 0) return;
    renderer_t_fill_rect(&s_vram_target, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, COLOR_RGBA(4, 6, 12, alpha));
}

/* ============================================================================
 * 4-bit Anti-Aliased Proportional Font Engine (Direct Stride Blit)
 * ============================================================================ */

static const ProFont* get_pro_font(NexusFontId id) {
    if (id == NEXUS_FONT_TITLE) return &g_font_body;
    if (id == NEXUS_FONT_MICRO) return &g_font_micro;
    return &g_font_body;
}

static const ProGlyph* find_pro_glyph(const ProFont *ft, u32 cp) {
    if (cp >= 32u && cp <= 126u) {
        return &ft->glyphs[cp - 32u];
    }
    if (cp >= 0x410 && cp <= 0x44f) return &ft->glyphs[99 + cp - 0x410];
    if (cp == 0xb0) return &ft->glyphs[95];
    if (cp == 0x2022) return &ft->glyphs[96];
    if (cp == 0x401 || cp == 0x451) return &ft->glyphs[97 + (cp == 0x451)];
    return &ft->glyphs['?' - 32];
}

/* JIS X 0201 kana and regular hiragana/katakana use direct indices.
 * The sparse UI kanji/symbol list is sorted by codepoint. */
enum {
    JP_HALF_COUNT = 0xff9f - 0xff61 + 1,
    JP_KANA_COUNT = 0x3096 - 0x3041 + 1,
    JP_EXTRA = JP_HALF_COUNT + 2 * JP_KANA_COUNT,
    JP_SYMBOL_COUNT = sizeof(jp_symbols) / sizeof(jp_symbols[0])
};
_Static_assert(sizeof(jp_bits) / sizeof(jp_bits[0]) == JP_EXTRA + JP_SYMBOL_COUNT,
               "Misaligned Japanese glyph table");

static int find_jp_glyph(u32 cp) {
    if (cp >= 0xff61 && cp <= 0xff9f) return cp - 0xff61;
    if (cp >= 0x3041 && cp <= 0x3096) return JP_HALF_COUNT + cp - 0x3041;
    if (cp >= 0x30a1 && cp <= 0x30f6) return JP_HALF_COUNT + JP_KANA_COUNT + cp - 0x30a1;
    int lo = 0, hi = JP_SYMBOL_COUNT;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (cp == jp_symbols[mid]) return JP_EXTRA + mid;
        if (cp < jp_symbols[mid]) hi = mid;
        else lo = mid + 1;
    }
    return -1;
}

static inline u32 utf8_decode_next(const char **pstr) {
    const u8 *s = (const u8 *)(*pstr);
    if (!s || !*s) return 0;
    if (s[0] < 0x80u) {
        (*pstr)++;
        return s[0];
    }
    if (s[0] >= 0xc2 && s[0] <= 0xdf && (s[1] & 0xC0u) == 0x80u) {
        u32 cp = ((u32)(s[0] & 0x1Fu) << 6) | (u32)(s[1] & 0x3Fu);
        *pstr += 2;
        return cp;
    }
    if ((s[0] & 0xF0u) == 0xE0u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) {
        u32 cp = ((u32)(s[0] & 0x0Fu) << 12) | ((u32)(s[1] & 0x3Fu) << 6) | (u32)(s[2] & 0x3Fu);
        *pstr += 3;
        return (cp < 0x800 || (cp >= 0xd800 && cp <= 0xdfff)) ? '?' : cp;
    }
    /* No non-BMP glyphs. Count one missing glyph per four-byte sequence. */
    if (s[0] >= 0xf0 && s[0] <= 0xf4 && (s[1] & 0xc0) == 0x80 &&
        (s[2] & 0xc0) == 0x80 && (s[3] & 0xc0) == 0x80) {
        *pstr += 4;
        return '?';
    }
    (*pstr)++;
    return '?';
}

static void t_blit_pro_glyph(const NexusDrawTarget *t, int gx, int gy, const ProFont *ft, const ProGlyph *g, u32 color) {
    if (!t || !t->vram || !g || g->w == 0 || g->h == 0) return;
    int x0 = gx + g->xoff;
    int y0 = gy + g->yoff;
    if (x0 + g->w <= 0 || x0 >= t->width || y0 + g->h <= 0 || y0 >= t->height) return;

    u32 col1 = scale_alpha(color, 85u);
    u32 col2 = scale_alpha(color, 170u);
    u32 cols[4] = { 0u, col1, col2, color };

    /* Fast unclipped path (99% of HUD & menu text) avoids per-pixel clip branches */
    int unclipped = (x0 >= 0 && y0 >= 0 && x0 + g->w <= t->width && y0 + g->h <= t->height);
    unsigned bit = g->bit;

    if (unclipped && (t->is_sprite || t->format == PSP_DISPLAY_PIXEL_FORMAT_8888)) {
        u32 *row = ((u32 *)t->vram) + y0 * t->stride + x0;
        u32 full_a = (color >> 24) & 0xFFu;
        if (t->is_sprite) {
            for (int y = 0; y < g->h; ++y, row += t->stride) {
                for (int x = 0; x < g->w; ++x, bit += 2) {
                    unsigned a = (ft->bitmap[bit >> 3] >> (bit & 7)) & 3u;
                    if (a) {
                        u32 sc = cols[a];
                        row[x] = (a == 3u && full_a == 255u) ? sc : sprite_blend_over(row[x], sc);
                    }
                }
            }
        } else {
            for (int y = 0; y < g->h; ++y, row += t->stride) {
                for (int x = 0; x < g->w; ++x, bit += 2) {
                    unsigned a = (ft->bitmap[bit >> 3] >> (bit & 7)) & 3u;
                    if (a) {
                        u32 sc = cols[a];
                        row[x] = (a == 3u && full_a == 255u) ? sc : blend_rgba8888(row[x], sc);
                    }
                }
            }
        }
        return;
    }

    for (int y = 0; y < g->h; ++y) {
        int py = y0 + y;
        if ((u32)py >= (u32)t->height) { bit += (unsigned)g->w * 2u; continue; }
        for (int x = 0; x < g->w; ++x, bit += 2) {
            unsigned a = (ft->bitmap[bit >> 3] >> (bit & 7)) & 3u;
            if (a) renderer_t_draw_pixel(t, x0 + x, py, cols[a]);
        }
    }
}

/* NULL target measures only. One advance function keeps UI alignment identical
 * for mixed alphabet strings, offscreen premultiplied sprites and VRAM. */
static int glyph_step(const NexusDrawTarget *t, int x, int y, u32 color,
                      const ProFont *ft, u32 cp) {
    if (cp >= 0x203b || cp == 0xd7) {
        if (cp == 0x3000) return 8;
        int idx = find_jp_glyph(cp);
        if (idx >= 0) {
            int advance = idx < JP_HALF_COUNT ? 4 : 8;
            if (t && x < t->width && x > -advance) {
                y += (ft->line_h - 7) / 2;
                for (int row = 0; row < 7; ++row) {
                    u8 bits = jp_bits[idx][row];
                    for (int col = 0; bits; ++col, bits <<= 1)
                        if (bits & 0x80) renderer_t_draw_pixel(t, x + col, y + row, color);
                }
            }
            return advance;
        }
    }
    const ProGlyph *g = find_pro_glyph(ft, cp);
    if (t && x < t->width && x > -g->xadv - 4)
        t_blit_pro_glyph(t, x, y, ft, g, color);
    return g->xadv;
}

void renderer_t_draw_text_font(const NexusDrawTarget *t, int x, int y, const char *str, u32 color, NexusFontId font_id) {
    if (!str || !t || !t->vram) return;
    const ProFont *ft = get_pro_font(font_id);
    const char *p = str;
    int cx = x;
    int cy = y;
    while (*p) {
        if (*p == '\n') {
            cx = x;
            cy += ft->line_h;
            p++;
            continue;
        }
        u32 cp = utf8_decode_next(&p);
        if (cp == 0u) break;
        cx += glyph_step(t, cx, cy, color, ft, cp);
    }
}

void renderer_draw_text_font(int x, int y, const char *str, u32 color, NexusFontId font_id) {
    renderer_t_draw_text_font(&s_vram_target, x, y, str, color, font_id);
}

void renderer_draw_text_shadow_font(int x, int y, const char *str, u32 color, u32 shadow_color, NexusFontId font_id) {
    renderer_t_draw_text_font(&s_vram_target, x + 1, y + 1, str, shadow_color, font_id);
    renderer_t_draw_text_font(&s_vram_target, x, y, str, color, font_id);
}

int renderer_get_text_width_font(const char *str, NexusFontId font_id) {
    if (!str) return 0;
    const ProFont *ft = get_pro_font(font_id);
    const char *p = str;
    int w = 0;
    while (*p && *p != '\n') {
        u32 cp = utf8_decode_next(&p);
        if (cp == 0u) break;
        w += glyph_step(NULL, 0, 0, 0, ft, cp);
    }
    return w;
}

int renderer_get_font_height(NexusFontId font_id) {
    return get_pro_font(font_id)->line_h;
}

void renderer_draw_char(int x, int y, u16 unicode_char, u32 color) {
    const ProFont *ft = get_pro_font(NEXUS_FONT_BODY);
    glyph_step(&s_vram_target, x, y, color, ft, unicode_char);
}

void renderer_draw_text(int x, int y, const char *str, u32 color) {
    renderer_t_draw_text_font(&s_vram_target, x, y, str, color, NEXUS_FONT_BODY);
}

void renderer_draw_text_shadow(int x, int y, const char *str, u32 color, u32 shadow_color) {
    renderer_draw_text_shadow_font(x, y, str, color, shadow_color, NEXUS_FONT_BODY);
}

int renderer_get_text_width(const char *str) {
    return renderer_get_text_width_font(str, NEXUS_FONT_BODY);
}

char* nexus_fast_itoa(char *dst, int val) {
    if (val < 0) { *dst++ = '-'; val = -val; }
    char tmp[16];
    int ti = 0;
    if (val == 0) tmp[ti++] = '0';
    else { while (val > 0) { tmp[ti++] = (char)('0' + (val % 10)); val /= 10; } }
    while (ti > 0) *dst++ = tmp[--ti];
    *dst = '\0';
    return dst;
}

char* nexus_fast_strcpy(char *dst, const char *src) {
    if (!src) { *dst = '\0'; return dst; }
    while (*src) *dst++ = *src++;
    *dst = '\0';
    return dst;
}

void renderer_draw_text_format(int x, int y, u32 color, const char *fmt, ...) {
    char buf[256];
    char *out = buf;
    const char *f = fmt;
    va_list args;
    va_start(args, fmt);
    while (*f && (out - buf < 246)) {
        if (*f == '%' && *(f + 1) == 's') {
            const char *s = va_arg(args, const char *);
            if (!s) s = "(null)";
            while (*s && (out - buf < 246)) *out++ = *s++;
            f += 2;
        } else if (*f == '%' && (*(f + 1) == 'd' || *(f + 1) == 'i')) {
            out = nexus_fast_itoa(out, va_arg(args, int));
            f += 2;
        } else if (*f == '%' && *(f + 1) == 'u') {
            unsigned int val = va_arg(args, unsigned int);
            char tmp[16]; int ti = 0;
            if (val == 0) tmp[ti++] = '0';
            else { while (val > 0) { tmp[ti++] = (char)('0' + (val % 10)); val /= 10; } }
            while (ti > 0 && (out - buf < 246)) *out++ = tmp[--ti];
            f += 2;
        } else if (*f == '%' && *(f + 1) == '%') {
            *out++ = '%';
            f += 2;
        } else {
            *out++ = *f++;
        }
    }
    *out = '\0';
    va_end(args);
    renderer_draw_text(x, y, buf, color);
}

/* ============================================================================
 * Commercial UI Widgets (Pills, Toggles, Sliders, Battery, Sparkline, Sprite)
 * ============================================================================ */

void renderer_t_draw_pill(const NexusDrawTarget *t, int x, int y, int w, int h, u32 bg, u32 border, const char *text, u32 text_col, NexusFontId font_id) {
    int r = h / 2;
    if (r > 7) r = 7;
    renderer_t_fill_round_rect(t, x, y, w, h, r, bg);
    if ((border >> 24) > 0u) {
        renderer_t_draw_round_rect(t, x, y, w, h, r, border);
    }
    if (text && *text) {
        int tw = renderer_get_text_width_font(text, font_id);
        int fh = renderer_get_font_height(font_id);
        int tx = x + (w - tw) / 2;
        int ty = y + (h - fh) / 2;
        renderer_t_draw_text_font(t, tx, ty, text, text_col, font_id);
    }
}

void renderer_draw_pill(int x, int y, int w, int h, u32 bg, u32 border, const char *text, u32 text_col, NexusFontId font_id) {
    renderer_t_draw_pill(&s_vram_target, x, y, w, h, bg, border, text, text_col, font_id);
}

void renderer_draw_toggle(int x, int y, int on, u32 accent_col) {
    const int w = 28, h = 14, r = 7;
    u32 track = on ? accent_col : COLOR_RGBA(52, 60, 76, 255);
    renderer_t_fill_round_rect(&s_vram_target, x, y, w, h, r, track);
    if (!on) {
        renderer_t_draw_round_rect(&s_vram_target, x, y, w, h, r, COLOR_RGBA(82, 94, 118, 255));
    }
    int kx = on ? (x + w - 7) : (x + 7);
    renderer_t_fill_circle(&s_vram_target, kx, y + 7, 5, COLOR_WHITE);
}

void renderer_t_draw_slider(const NexusDrawTarget *t, int x, int y, int w, int h, int val, int max_val, u32 accent_col, u32 track_col) {
    if (max_val <= 0) max_val = 1;
    if (val < 0) val = 0;
    if (val > max_val) val = max_val;
    int r = h / 2;
    renderer_t_fill_round_rect(t, x, y, w, h, r, track_col);
    int fw = (w * val) / max_val;
    if (fw >= h) {
        renderer_t_fill_round_rect(t, x, y, fw, h, r, accent_col);
    } else if (fw > 0) {
        renderer_t_fill_round_rect(t, x, y, h, h, r, accent_col);
    }
    int kx = x + fw;
    if (kx < x + r) kx = x + r;
    if (kx > x + w - r) kx = x + w - r;
    renderer_t_fill_circle(t, kx, y + h / 2, r + 2, COLOR_WHITE);
}

void renderer_draw_slider(int x, int y, int w, int h, int val, int max_val, u32 accent_col, u32 track_col) {
    renderer_t_draw_slider(&s_vram_target, x, y, w, h, val, max_val, accent_col, track_col);
}

void renderer_t_draw_battery_icon(const NexusDrawTarget *t, int x, int y, int pct, u32 col) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    renderer_t_draw_round_rect(t, x, y, 16, 9, 2, col);
    renderer_t_fill_rect(t, x + 16, y + 2, 2, 5, col);
    int fw = (12 * pct + 50) / 100;
    if (fw > 0) {
        u32 fill_c = (pct <= 15) ? COLOR_RED : (pct <= 35 ? COLOR_YELLOW : COLOR_GREEN);
        renderer_t_fill_rect(t, x + 2, y + 2, fw, 5, fill_c);
    }
}

void renderer_draw_battery_icon(int x, int y, int pct, u32 col) {
    renderer_t_draw_battery_icon(&s_vram_target, x, y, pct, col);
}

void renderer_t_draw_battery_charging_bolt(const NexusDrawTarget *t, int x, int y) {
    u32 shadow = COLOR_RGBA(10, 14, 20, 255);
    u32 bolt   = COLOR_RGBA(60, 255, 110, 255);
    renderer_t_fill_rect(t, x + 7, y + 0, 4, 2, shadow);
    renderer_t_fill_rect(t, x + 6, y + 2, 4, 2, shadow);
    renderer_t_fill_rect(t, x + 5, y + 4, 7, 2, shadow);
    renderer_t_fill_rect(t, x + 7, y + 6, 4, 2, shadow);
    renderer_t_fill_rect(t, x + 6, y + 8, 3, 2, shadow);
    renderer_t_fill_rect(t, x + 8, y + 0, 2, 2, bolt);
    renderer_t_fill_rect(t, x + 7, y + 2, 2, 2, bolt);
    renderer_t_fill_rect(t, x + 6, y + 4, 5, 1, bolt);
    renderer_t_fill_rect(t, x + 8, y + 5, 2, 2, bolt);
    renderer_t_fill_rect(t, x + 7, y + 7, 2, 2, bolt);
}

void renderer_draw_battery_charging_bolt(int x, int y) {
    renderer_t_draw_battery_charging_bolt(&s_vram_target, x, y);
}

/* Rewritten row-major sparkline: zero per-column renderer_fill_rect() calls & zero empty-sky VRAM reads */
void renderer_t_draw_sparkline(const NexusDrawTarget *t, int x, int y, int w, int h, const u16 *ft_ms10, int count, int head, u32 accent_col) {
    (void)accent_col;
    if (!t || !t->vram || !ft_ms10 || count <= 0 || w <= 4 || h <= 6) return;
    if (w > 240) w = 240;

    u8  col_top[240];
    u32 col_c[240];
    for (int i = 0; i < w; i++) {
        int s_off = (i * count) / w;
        int idx = (head - count + 1 + s_off + count * 2) % count;
        u32 ms10 = ft_ms10[idx];
        if (ms10 > 500u) ms10 = 500u;
        int bh = (int)((ms10 * (u32)(h - 2)) / 500u);
        if (bh < 1) bh = 1;
        if (bh > h - 1) bh = h - 1;
        col_top[i] = (u8)(h - 1 - bh);
        col_c[i]   = (ms10 <= 190u) ? COLOR_GREEN : (ms10 <= 360u ? COLOR_YELLOW : COLOR_RED);
    }

    int y60 = h - 1 - ((166 * (h - 2)) / 500);
    int y30 = h - 1 - ((333 * (h - 2)) / 500);

    for (int ry = 0; ry < h; ry++) {
        int py = y + ry;
        if ((u32)py >= (u32)t->height) continue;

        /* Subtle dashed 60/30 FPS ticks (only sparse dots -> minimal bus traffic) */
        if (ry == y60 || ry == y30) {
            u32 rc_tick = (ry == y60) ? COLOR_RGBA(72, 238, 146, 90) : COLOR_RGBA(255, 208, 72, 90);
            for (int i = 0; i < w; i += 4) {
                if ((int)col_top[i] > ry && (u32)(x + i) < (u32)t->width) {
                    renderer_t_draw_pixel(t, x + i, py, rc_tick);
                }
            }
        }

        if (t->is_sprite && x >= 0 && x + w <= t->width) {
            u32 *row = ((u32 *)t->vram) + py * t->stride + x;
            for (int i = 0; i < w; i++) {
                if (ry >= (int)col_top[i]) row[i] = col_c[i];
            }
        } else if (!t->is_sprite && t->format == PSP_DISPLAY_PIXEL_FORMAT_8888 && x >= 0 && x + w <= t->width) {
            u32 *row = ((u32 *)t->vram) + py * t->stride + x;
            for (int i = 0; i < w; i++) {
                if (ry >= (int)col_top[i]) row[i] = col_c[i];
            }
        } else {
            for (int i = 0; i < w; i++) {
                if (ry >= (int)col_top[i]) renderer_t_draw_pixel(t, x + i, py, col_c[i]);
            }
        }
    }
}

void renderer_draw_sparkline(int x, int y, int w, int h, const u16 *ft_ms10, int count, int head, u32 accent_col) {
    renderer_t_draw_sparkline(&s_vram_target, x, y, w, h, ft_ms10, count, head, accent_col);
}

void renderer_blit_sprite(int dst_x, int dst_y, int w, int h, const u32 *spr, int spr_stride) {
    const NexusDrawTarget *t = &s_vram_target;
    if (!t->vram || !spr || w <= 0 || h <= 0) return;

    int sx = 0, sy = 0;
    if (dst_x < 0) { sx = -dst_x; w += dst_x; dst_x = 0; }
    if (dst_y < 0) { sy = -dst_y; h += dst_y; dst_y = 0; }
    if (dst_x + w > t->width)  w = t->width - dst_x;
    if (dst_y + h > t->height) h = t->height - dst_y;
    if (w <= 0 || h <= 0) return;

    if (t->format == PSP_DISPLAY_PIXEL_FORMAT_8888) {
        for (int ry = 0; ry < h; ry++) {
            const u32 *s = spr + (sy + ry) * spr_stride + sx;
            u32 *d = ((u32 *)t->vram) + (dst_y + ry) * t->stride + dst_x;
            for (int cx = 0; cx < w; cx++) {
                u32 px = s[cx];
                u32 a = px >> 24;
                if (a == 0u) continue;
                d[cx] = (a == 255u) ? px : blend_premul_on_8888(d[cx], px);
            }
        }
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_565) {
        for (int ry = 0; ry < h; ry++) {
            const u32 *s = spr + (sy + ry) * spr_stride + sx;
            u16 *d = ((u16 *)t->vram) + (dst_y + ry) * t->stride + dst_x;
            for (int cx = 0; cx < w; cx++) {
                u32 px = s[cx];
                u32 a = px >> 24;
                if (a == 0u) continue;
                if (a == 255u) { d[cx] = pack_565(px); continue; }
                u32 inv = 255u - a;
                u16 dv = d[cx];
                u32 r = (px & 0xFFu) + (((((dv & 0x1Fu) << 3) * inv) + 128u) >> 8);
                u32 g = ((px >> 8) & 0xFFu) + ((((((dv >> 5) & 0x3Fu) << 2) * inv) + 128u) >> 8);
                u32 b = ((px >> 16) & 0xFFu) + ((((((dv >> 11) & 0x1Fu) << 3) * inv) + 128u) >> 8);
                d[cx] = pack_565(COLOR_RGBA(r > 255u ? 255u : r, g > 255u ? 255u : g, b > 255u ? 255u : b, 255u));
            }
        }
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_5551) {
        for (int ry = 0; ry < h; ry++) {
            const u32 *s = spr + (sy + ry) * spr_stride + sx;
            u16 *d = ((u16 *)t->vram) + (dst_y + ry) * t->stride + dst_x;
            for (int cx = 0; cx < w; cx++) {
                u32 px = s[cx];
                u32 a = px >> 24;
                if (a == 0u) continue;
                if (a == 255u) { d[cx] = pack_5551(px); continue; }
                u32 inv = 255u - a;
                u16 dv = d[cx];
                u32 r = (px & 0xFFu) + (((((dv & 0x1Fu) << 3) * inv) + 128u) >> 8);
                u32 g = ((px >> 8) & 0xFFu) + ((((((dv >> 5) & 0x1Fu) << 3) * inv) + 128u) >> 8);
                u32 b = ((px >> 16) & 0xFFu) + ((((((dv >> 10) & 0x1Fu) << 3) * inv) + 128u) >> 8);
                d[cx] = pack_5551(COLOR_RGBA(r > 255u ? 255u : r, g > 255u ? 255u : g, b > 255u ? 255u : b, 255u));
            }
        }
    } else if (t->format == PSP_DISPLAY_PIXEL_FORMAT_4444) {
        for (int ry = 0; ry < h; ry++) {
            const u32 *s = spr + (sy + ry) * spr_stride + sx;
            u16 *d = ((u16 *)t->vram) + (dst_y + ry) * t->stride + dst_x;
            for (int cx = 0; cx < w; cx++) {
                u32 px = s[cx];
                u32 a = px >> 24;
                if (a == 0u) continue;
                if (a == 255u) { d[cx] = pack_4444(px); continue; }
                u32 inv = 255u - a;
                u16 dv = d[cx];
                u32 r = (px & 0xFFu) + (((((dv & 0x0Fu) << 4) * inv) + 128u) >> 8);
                u32 g = ((px >> 8) & 0xFFu) + ((((((dv >> 4) & 0x0Fu) << 4) * inv) + 128u) >> 8);
                u32 b = ((px >> 16) & 0xFFu) + ((((((dv >> 8) & 0x0Fu) << 4) * inv) + 128u) >> 8);
                d[cx] = pack_4444(COLOR_RGBA(r > 255u ? 255u : r, g > 255u ? 255u : g, b > 255u ? 255u : b, 255u));
            }
        }
    }
}
