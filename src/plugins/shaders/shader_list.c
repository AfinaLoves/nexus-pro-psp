#include "shader_list.h"
#include "../../ui/renderer.h"
#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#include <pspgu.h>
#endif
#include <stddef.h>
#include <string.h>

_Static_assert(sizeof(ShVertexF) == 20 && offsetof(ShVertexF, x) == 12, "vertex layout");
_Static_assert(offsetof(ShaderBuffers, ctx) % 64 == 0, "ctx alignment");
_Static_assert(offsetof(ShaderBuffers, scan_tex) % 64 == 0, "texture alignment");
#ifndef NEXUS_HOST_SIM
_Static_assert(offsetof(ShaderBuffers, list_args) % 64 == 0, "list_args alignment");
#endif

/* ---- tunables (ABGR vertex colours) ------------------------------------------------------
 * Blend-only presets use:  out = Cd*(2*As) - Cs*FIXA(=1)   (GU_REVERSE_SUBTRACT, dst factor 6)
 *   => out = gain*Cd - pivot_term,  gain = 2*As/255,  pivot_term = rgb/255
 *   => contrast around  m = pivot_term / (gain-1)
 */
#define NW_TINT      0xFFA8DCFFu /* R=FF G=DC B=A8 : multiply, warm night light            */
#define VIVID_ALPHA  0xACu       /* stronger vivid contrast gain */
#define VIVID_PIVOT  0x24u
#define CONT_ALPHA   0xA6u       /* gain 1.30                                              */
#define CONT_PIVOT   0x21u       /* m ~ 0.43 (deeper blacks)                               */
#define SHARP_ALPHA  0xA6u       /* dst factor 2*As = 1.30  (= 1 + k/2)                    */
#define SHARP_K2     0x4D4D4Du   /* FIXA = 0.30 (= k/2, k = 0.6)                           */
#define GB_TINT      0xFF80C498u /* R=98 G=C4 B=80 : muted olive GameBoy multiply          */
#define CC_TINT      0xFFD0A8FFu /* R=FF G=A8 B=D0 : cool cinematic multiply                 */
#define CC_LIFT      0x08u       /* +8/255 black lift (gamma ~1.06)                          */

/* blend factor codes (hardware, not the pspgu.h subset) */
#define BF_DST_COLOR      0   /* src factor 0 = Cd           */
#define BF_SRC_ALPHA      2
#define BF_INV_SRC_ALPHA  3
#define BF_DBL_SRC_ALPHA  6   /* dst factor 6 = 2*As         */
#define BF_FIX            10  /* FIXA for src, FIXB for dst  */
#define OP_ADD            0
#define OP_RSUB           2   /* Cd*Bd - Cs*Bs               */
#define BLEND(src, dst, op) (((u32)(op) << 8) | ((u32)(dst) << 4) | (u32)(src))

static inline u32 ge_cmd(enum GeCommand c, u32 v) {
    return ((u32)c << 24) | (v & 0x00ffffffu);
}

void shader_buffers_init(ShaderBuffers *b) {
    /* 4x2 RGBA texture, ABGR: even rows lift 6 % (white a=0x10), odd rows darken 44 % (black a=0x70) */
    for (int i = 0; i < 4; ++i) b->scan_tex[i]     = 0x10FFFFFFu;
    for (int i = 0; i < 4; ++i) b->scan_tex[4 + i] = 0x70000000u;
#ifndef NEXUS_HOST_SIM
    memset(&b->list_args, 0, sizeof(b->list_args));
    b->list_args.size = sizeof(b->list_args);
    b->list_args.context = &b->ctx;
#endif
    sceKernelDcacheWritebackInvalidateRange(b, sizeof(*b));
}

static void quad(ShVertexF *v, int u0, int v0, int u1, int v1, u32 col,
                 short x0, short y0, short x1, short y1) {
    v[0] = (ShVertexF){ ge_uv_q1(u0), ge_uv_q1(v0), col, x0, y0, 0, 0 };
    v[1] = (ShVertexF){ ge_uv_q1(u1), ge_uv_q1(v1), col, x1, y1, 0, 0 };
}

/* 15 strips, texel(u,v) = pixel + offset  => 1:1 mapping shifted by (uoff,voff) */
static void strips(ShVertexF *v, int uoff, int voff, u32 col) {
    for (int s = 0; s < SH_STRIPS; ++s) {
        short l = (short)(s * SCREEN_WIDTH / SH_STRIPS);
        short r = (short)((s + 1) * SCREEN_WIDTH / SH_STRIPS);
        quad(&v[s * 2], l * 2 + uoff, voff, r * 2 + uoff, SCREEN_HEIGHT * 2 + voff, col,
             l, 0, r, SCREEN_HEIGHT);
    }
}

u32 *build_shader_list(ShaderBuffers *b, u32 fb_phys, int stride, int format, ShaderMode mode, AaMode aa) {
    u32 *out = b->list;
    u32 *end_limit = b->list + SH_LIST_WORDS - 2;
    if (aa != AA_OFF && !b->snapshot) aa = AA_OFF;
    if (mode == SHADER_SHARP && !b->snapshot) mode = SHADER_OFF;
    if (mode == SHADER_OFF && aa == AA_OFF) {
        *out++ = ge_cmd(GE_FINISH, 0);
        *out++ = ge_cmd(GE_END, 0);
        return out;
    }
    const u32 region  = ((SCREEN_HEIGHT - 1) << 10) | (SCREEN_WIDTH - 1);
    const u32 fb_off  = fb_phys & 0x001fffffu;                 /* offset inside 2 MB eDRAM */
    const u32 fbw_dst = ((fb_off >> 8) & 0x0f0000u) | (u32)stride;
    int nverts = 2, runs = 1;
    ShVertexF *vcur = b->vertices;

#define EMIT(c, v) do { if (out < end_limit) *out++ = ge_cmd((c), (v)); } while (0)
    /* ---- full state reset (the game's state is restored by sceGeRestoreContext afterwards) ---- */
    EMIT(GE_REGION1, 0);          EMIT(GE_REGION2, region);
    EMIT(GE_SCISSOR1, 0);         EMIT(GE_SCISSOR2, region);
    EMIT(GE_OFFSET_ADDR, 0);      EMIT(GE_PATCH_CULL, 0);
    EMIT(GE_TLEVEL, 0);           EMIT(GE_FIXA, 0);            EMIT(GE_FIXB, 0);
    EMIT(GE_TEX_SCALE_U, 0x3f8000u); EMIT(GE_TEX_SCALE_V, 0x3f8000u);
    EMIT(GE_TEX_OFFSET_U, 0);     EMIT(GE_TEX_OFFSET_V, 0);
    EMIT(GE_OFFSET_X, 0);         EMIT(GE_OFFSET_Y, 0);        EMIT(GE_SHADE_MODE, 0);
    EMIT(GE_FPF, (u32)format);    EMIT(GE_FBP, fb_off);        EMIT(GE_FBW, fbw_dst);
    EMIT(GE_LIGHTING, 0);         EMIT(GE_CULL, 0);            EMIT(GE_FOG, 0);
    EMIT(GE_ANTIALIAS, 0);        EMIT(GE_ALPHA_TEST, 0);      EMIT(GE_DEPTH_TEST, 0);
    EMIT(GE_STENCIL, 0);          EMIT(GE_COLOR_TEST, 0);      EMIT(GE_LOGIC, 0);
    EMIT(GE_CLEAR, 0);
    EMIT(GE_DEPTH_MASK, 1);       EMIT(GE_RGB_MASK, 0);        EMIT(GE_ALPHA_MASK, 0xff);
    EMIT(GE_BLEND_ENABLE, 1);
    EMIT(GE_DITHER, format != PSP_DISPLAY_PIXEL_FORMAT_8888);
    EMIT(GE_DITH0, 0x1d0c); EMIT(GE_DITH1, 0xf3e2); EMIT(GE_DITH2, 0x0c1d); EMIT(GE_DITH3, 0xe2f3);

    /* ---- Optional AA / Smooth pass (uses Partition 2 snapshot) ---- */
    if (aa != AA_OFF && b->snapshot != NULL) {
        const u32 snap    = (u32)(uintptr_t)b->snapshot & 0x1fffffffu;
        const u32 fbw_src = ((fb_phys >> 8) & 0x0f0000u) | (u32)stride;
        EMIT(GE_SCISSOR1, (1 << 10) | 1);
        EMIT(GE_SCISSOR2, ((SCREEN_HEIGHT - 2) << 10) | (SCREEN_WIDTH - 2));

        EMIT(GE_TRXSBP, fb_phys);          EMIT(GE_TRXSBW, fbw_src);
        EMIT(GE_TRXDBP, snap);             EMIT(GE_TRXDBW, ((snap >> 8) & 0x0f0000u) | 512u);
        EMIT(GE_TRXSPOS, 0);               EMIT(GE_TRXDPOS, 0);
        EMIT(GE_TRXSIZE, ((SCREEN_HEIGHT - 1) << 10) | (SCREEN_WIDTH - 1));
        EMIT(GE_TRXKICK, format == PSP_DISPLAY_PIXEL_FORMAT_8888);
        EMIT(GE_TSYNC, 0);

        EMIT(GE_TEXTURE, 1);   EMIT(GE_TMAP, 0);    EMIT(GE_TMODE, 0);
        EMIT(GE_TPF, (u32)format);
        EMIT(GE_TFILTER, (aa == AA_CRISP_PIXEL) ? 0u : ((1u << 8) | 1u));
        EMIT(GE_TWRAP, 0x101);
        EMIT(GE_TFUNC, 0);
        EMIT(GE_TBP0, snap);   EMIT(GE_TBW0, ((snap >> 8) & 0x0f0000u) | 512u);
        EMIT(GE_TSIZE0, (9 << 8) | 9);
        EMIT(GE_TFLUSH, 0);    EMIT(GE_TSYNC, 0);

        int aa_runs = 0;
        if (aa == AA_SOFT_1TAP) {
            const u32 col = 0x48FFFFFFu;
            strips(&vcur[0], 1, 1, col);
            EMIT(GE_BLEND, BLEND(BF_SRC_ALPHA, BF_INV_SRC_ALPHA, OP_ADD));
            aa_runs = 1;
        } else if (aa == AA_SHARP_MASK) {
            const u32 col = (SHARP_ALPHA << 24) | 0x00FFFFFFu;
            strips(&vcur[0], 1, 1, col);
            strips(&vcur[SH_STRIP_VERTS], -1, -1, col);
            EMIT(GE_FIXA, SHARP_K2);
            EMIT(GE_BLEND, BLEND(BF_FIX, BF_DBL_SRC_ALPHA, OP_RSUB));
            aa_runs = 2;
        } else if (aa == AA_CRISP_PIXEL) {
            /* 1-pass unsharp (1.35*Cd - 0.35*blur(+0.5, +0.5)): fast crisp detail */
            const u32 col = 0xACFFFFFFu;
            strips(&vcur[0], 1, 1, col);
            EMIT(GE_FIXA, 0x595959u);
            EMIT(GE_BLEND, BLEND(BF_FIX, BF_DBL_SRC_ALPHA, OP_RSUB));
            aa_runs = 1;
        }
        EMIT(GE_VTYPE, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D);
        for (int r = 0; r < aa_runs; ++r) {
            const u32 va = (u32)(uintptr_t)&vcur[r * SH_STRIP_VERTS] & 0x1fffffffu;
            EMIT(GE_BASE, (va >> 8) & 0x0f0000u);
            EMIT(GE_VADDR, va);
            EMIT(GE_PRIM, (6u << 16) | (u32)SH_STRIP_VERTS);
        }
        EMIT(GE_SCISSOR1, 0);
        EMIT(GE_SCISSOR2, region);
        EMIT(GE_FIXA, 0);
        EMIT(GE_FIXB, 0);
        if (mode == SHADER_OFF) {
            EMIT(GE_FINISH, 0);
            EMIT(GE_END, 0);
            return out;
        }
        vcur = &b->vertices[aa_runs * SH_STRIP_VERTS];
    }

    switch (mode) {
    case SHADER_NIGHT_WARM:
        /* out = tint * Cd + Cd * 0 */
        quad(vcur, 0, 0, 0, 0, NW_TINT, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        EMIT(GE_TEXTURE, 0);
        EMIT(GE_FIXB, 0);
        EMIT(GE_BLEND, BLEND(BF_DST_COLOR, BF_FIX, OP_ADD));
        break;

    case SHADER_VIVID_POP:
    case SHADER_CONTRAST: {
        const u32 a = (mode == SHADER_VIVID_POP) ? VIVID_ALPHA : CONT_ALPHA;
        const u32 p = (mode == SHADER_VIVID_POP) ? VIVID_PIVOT : CONT_PIVOT;
        const u32 col = (a << 24) | (p << 16) | (p << 8) | p;
        quad(vcur, 0, 0, 0, 0, col, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        EMIT(GE_TEXTURE, 0);
        EMIT(GE_FIXA, 0xFFFFFFu);
        EMIT(GE_BLEND, BLEND(BF_FIX, BF_DBL_SRC_ALPHA, OP_RSUB));
        break;
    }

    case SHADER_RETRO_SCAN: {
        const u32 ta = (u32)(uintptr_t)b->scan_tex & 0x1fffffffu;
        quad(vcur, 0, 0, SCREEN_WIDTH * 2, SCREEN_HEIGHT * 2, 0xFFFFFFFFu,
             0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        EMIT(GE_TEXTURE, 1);   EMIT(GE_TMAP, 0);    EMIT(GE_TMODE, 0);
        EMIT(GE_TPF, PSP_DISPLAY_PIXEL_FORMAT_8888);
        EMIT(GE_TFILTER, 0);   EMIT(GE_TWRAP, 0x000);       /* repeat both */
        EMIT(GE_TFUNC, (1 << 8) | 0);                         /* modulate, use texture alpha */
        EMIT(GE_TBP0, ta);     EMIT(GE_TBW0, ((ta >> 8) & 0x0f0000u) | 4u);
        EMIT(GE_TSIZE0, (1 << 8) | 2);                        /* 4 x 2 */
        EMIT(GE_TFLUSH, 0);    EMIT(GE_TSYNC, 0);
        EMIT(GE_BLEND, BLEND(BF_SRC_ALPHA, BF_INV_SRC_ALPHA, OP_ADD));
        break;
    }

    case SHADER_SHARP: {
        /* Unsharp mask, mean-preserving, two symmetric half-pixel bilinear taps:
         *   pass A: Cd' = Cd*1.3 - 0.3*blur(+.5,+.5)    pass B: Cd'' = Cd'*1.3 - 0.3*blur(-.5,-.5)
         * Source is a GE-copied snapshot, so reading and writing the same VRAM never overlaps. */
        const u32 snap    = (u32)(uintptr_t)b->snapshot & 0x1fffffffu;
        const u32 fbw_src = ((fb_phys >> 8) & 0x0f0000u) | (u32)stride;
        const u32 col     = (SHARP_ALPHA << 24) | 0x00FFFFFFu;
        strips(&b->vertices[0],              1,  1, col);
        strips(&b->vertices[SH_STRIP_VERTS], -1, -1, col);
        nverts = SH_STRIP_VERTS; runs = 2;

        EMIT(GE_SCISSOR1, (1 << 10) | 1);                      /* keep a 1 px border: no OOB taps */
        EMIT(GE_SCISSOR2, ((SCREEN_HEIGHT - 2) << 10) | (SCREEN_WIDTH - 2));

        EMIT(GE_TRXSBP, fb_phys);          EMIT(GE_TRXSBW, fbw_src);
        EMIT(GE_TRXDBP, snap);             EMIT(GE_TRXDBW, ((snap >> 8) & 0x0f0000u) | 512u);
        EMIT(GE_TRXSPOS, 0);               EMIT(GE_TRXDPOS, 0);
        EMIT(GE_TRXSIZE, ((SCREEN_HEIGHT - 1) << 10) | (SCREEN_WIDTH - 1));
        EMIT(GE_TRXKICK, format == PSP_DISPLAY_PIXEL_FORMAT_8888);
        EMIT(GE_TSYNC, 0);

        EMIT(GE_TEXTURE, 1);   EMIT(GE_TMAP, 0);    EMIT(GE_TMODE, 0);
        EMIT(GE_TPF, (u32)format);
        EMIT(GE_TFILTER, (1 << 8) | 1);                         /* bilinear */
        EMIT(GE_TWRAP, 0x101);                                  /* clamp */
        EMIT(GE_TFUNC, 0);                                      /* modulate, alpha from vertex */
        EMIT(GE_TBP0, snap);   EMIT(GE_TBW0, ((snap >> 8) & 0x0f0000u) | 512u);
        EMIT(GE_TSIZE0, (9 << 8) | 9);
        EMIT(GE_TFLUSH, 0);    EMIT(GE_TSYNC, 0);
        EMIT(GE_FIXA, SHARP_K2);
        EMIT(GE_BLEND, BLEND(BF_FIX, BF_DBL_SRC_ALPHA, OP_RSUB));
        break;
    }
    case SHADER_GAMEBOY:
        /* out = green_tint * Cd : monochrome green phosphor look */
        quad(vcur, 0, 0, 0, 0, GB_TINT, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        EMIT(GE_TEXTURE, 0);
        EMIT(GE_FIXB, 0);
        EMIT(GE_BLEND, BLEND(BF_DST_COLOR, BF_FIX, OP_ADD));
        break;

    case SHADER_CINEMA_COOL:
        /* out = cool_tint * Cd + lift : cool cinematic tint with lifted blacks */
        quad(vcur, 0, 0, 0, 0, CC_TINT, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
        EMIT(GE_TEXTURE, 0);
        EMIT(GE_FIXB, (CC_LIFT << 16) | (CC_LIFT << 8) | CC_LIFT);
        EMIT(GE_BLEND, BLEND(BF_DST_COLOR, BF_FIX, OP_ADD));
        break;

    default:
        break;
    }

    EMIT(GE_VTYPE, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D);
    for (int r = 0; r < runs; ++r) {
        const u32 va = (u32)(uintptr_t)&vcur[r * nverts] & 0x1fffffffu;
        EMIT(GE_BASE, (va >> 8) & 0x0f0000u);
        EMIT(GE_VADDR, va);
        EMIT(GE_PRIM, (6u << 16) | (u32)nverts);               /* GU_SPRITES */
    }
    *out++ = ge_cmd(GE_FINISH, 0);
    *out++ = ge_cmd(GE_END, 0);
#undef EMIT
    return out;
}
