#pragma once
#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#include <pspge.h>
#endif
#include "shaders.h"
#include "ge_uv.h"

enum GeCommand {
    GE_VADDR = 0x01, GE_PRIM = 0x04, GE_END = 0x0c, GE_FINISH = 0x0f,
    GE_BASE = 0x10, GE_VTYPE = 0x12, GE_OFFSET_ADDR = 0x13, GE_REGION1 = 0x15, GE_REGION2 = 0x16,
    GE_LIGHTING = 0x17, GE_CULL = 0x1d, GE_TEXTURE = 0x1e, GE_FOG = 0x1f,
    GE_DITHER = 0x20, GE_BLEND_ENABLE = 0x21, GE_ALPHA_TEST = 0x22,
    GE_DEPTH_TEST = 0x23, GE_STENCIL = 0x24, GE_ANTIALIAS = 0x25, GE_PATCH_CULL = 0x26,
    GE_COLOR_TEST = 0x27, GE_LOGIC = 0x28,
    GE_TEX_SCALE_U = 0x48, GE_TEX_SCALE_V = 0x49, GE_TEX_OFFSET_U = 0x4a, GE_TEX_OFFSET_V = 0x4b,
    GE_OFFSET_X = 0x4c, GE_OFFSET_Y = 0x4d, GE_SHADE_MODE = 0x50,
    GE_FBP = 0x9c, GE_FBW = 0x9d, GE_TBP0 = 0xa0, GE_TBW0 = 0xa8,
    GE_TRXSBP = 0xb2, GE_TRXSBW = 0xb3, GE_TRXDBP = 0xb4, GE_TRXDBW = 0xb5,
    GE_TSIZE0 = 0xb8, GE_TMAP = 0xc0, GE_TMODE = 0xc2, GE_TPF = 0xc3,
    GE_TFILTER = 0xc6, GE_TWRAP = 0xc7, GE_TLEVEL = 0xc8, GE_TFUNC = 0xc9, GE_TFLUSH = 0xcb,
    GE_TSYNC = 0xcc, GE_FPF = 0xd2, GE_CLEAR = 0xd3, GE_SCISSOR1 = 0xd4,
    GE_SCISSOR2 = 0xd5, GE_BLEND = 0xdf, GE_FIXA = 0xe0, GE_FIXB = 0xe1,
    GE_DITH0 = 0xe2, GE_DITH1 = 0xe3, GE_DITH2 = 0xe4, GE_DITH3 = 0xe5,
    GE_DEPTH_MASK = 0xe7, GE_RGB_MASK = 0xe8, GE_ALPHA_MASK = 0xe9,
    GE_TRXKICK = 0xea, GE_TRXSPOS = 0xeb, GE_TRXDPOS = 0xec, GE_TRXSIZE = 0xee
};

enum {
    SH_SNAPSHOT_BYTES = 512 * 272 * 4,
    SH_STRIPS         = 15,                 /* 32 px wide strips: texture-cache friendly */
    SH_STRIP_VERTS    = SH_STRIPS * 2,
    SH_MAX_VERTS      = SH_STRIP_VERTS * 2 + 2, /* up to 2-tap AA + color quad */
    SH_LIST_WORDS     = 256
};

typedef struct {
    u32 u, v; /* raw GE texture coordinates */
    u32   color;
    short x, y, z, pad;
} ShVertexF;

typedef struct {
    u32          list[SH_LIST_WORDS];                 /* 512 B */
    /* Game GE state is saved here before our list and restored after it (see shaders.c). */
    PspGeContext ctx __attribute__((aligned(64)));
    ShVertexF    vertices[SH_MAX_VERTS];
    u32          scan_tex[8] __attribute__((aligned(64)));
    u32         *snapshot;                            /* GE transfer target, CPU never touches */
#ifndef NEXUS_HOST_SIM
    PspGeListArgs list_args __attribute__((aligned(64)));
#endif
} ShaderBuffers;

u32 *build_shader_list(ShaderBuffers *b, u32 fb_phys, int stride, int format, ShaderMode mode, AaMode aa);
void shader_buffers_init(ShaderBuffers *b);
