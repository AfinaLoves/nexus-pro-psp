#ifndef WAIFU_PARTICLES_FX_H
#define WAIFU_PARTICLES_FX_H

/* WaifuFX v4.0 integer particle overlay engine (designed with Astra 6.3).
 * Pure C99, zero float (COP1=0), zero allocations, static masks + LUTs.
 * Target: writable uncached PSP VRAM framebuffer (480x272), formats 0..3. */
#include <stdint.h>
#include <stddef.h>

#define WF_W 480
#define WF_H 272
#define WF_N 36
#define WF_RGB(r,g,b) ((uint32_t)(r)|((uint32_t)(g)<<8)|((uint32_t)(b)<<16))

enum { WF_OFF = 0, WF_SAKURA = 1, WF_SNOW = 2, WF_CYBER = 3, WF_FIREFLY = 4, WF_PRISM = 5, WF_FX_COUNT = 6 };
enum { WF_LITE = 0, WF_MEDIUM = 1, WF_ULTRA = 2, WF_TIER_COUNT = 3 };
/* PSP_DISPLAY_PIXEL_FORMAT_* values: 0=565, 1=5551, 2=4444, 3=8888 */
enum { WF_565 = 0, WF_5551 = 1, WF_4444 = 2, WF_8888 = 3 };

typedef struct {
    int32_t x, y;                  /* Q8 signed screen coordinates */
    uint8_t phase, rate, variant, depth;
} WfParticle;

static WfParticle wf_p[WF_N];
static uint8_t wf_fx, wf_tier;
static uint32_t wf_rng;

static const int8_t wf_sin[64] = {
      0,  12,  25,  37,  49,  60,  71,  81,
     90,  98, 106, 112, 117, 122, 125, 126,
    127, 126, 125, 122, 117, 112, 106,  98,
     90,  81,  71,  60,  49,  37,  25,  12,
      0, -12, -25, -37, -49, -60, -71, -81,
    -90, -98,-106,-112,-117,-122,-125,-126,
   -127,-126,-125,-122,-117,-112,-106, -98,
    -90, -81, -71, -60, -49, -37, -25, -12
};

/* 0 transparent; 1 halo; 2 edge; 3 body; 4 core. */
static const char wf_m5[5][26] = {
    "00100" "02310" "23430" "13420" "01200", /* sakura */
    "10201" "02320" "23432" "02320" "10201", /* ice */
    "00100" "00100" "00200" "00310" "01420", /* cyber */
    "01110" "12321" "13431" "12321" "01110", /* bokeh */
    "00100" "01210" "12421" "01210" "00100"  /* prism */
};

static const char wf_m7[5][50] = {
    "0001000" "0013200" "0134320" "1344300" "1234320" "0123200" "0011000",
    "2102012" "1302031" "0034300" "2344432" "0034300" "1302031" "2102012",
    "0001000" "0001000" "0002000" "0012100" "0013100" "0024200" "0012100",
    "0011100" "0122210" "1233321" "1234321" "1233321" "0122210" "0011100",
    "0002000" "1003001" "0123210" "2344432" "0123210" "1003001" "0002000"
};

static const char wf_m9[5][82] = {
    "000010000" "000132000" "001343200" "013444310" "134444200"
    "123444310" "012333200" "001221000" "000110000", /* sakura, notched */
    "210020012" "130020031" "003040300" "000343000" "224444422"
    "000343000" "003040300" "130020031" "210020012", /* ice crystal */
    "000010000" "000010000" "000020000" "000020000" "000131000"
    "000232000" "001343100" "012444210" "001232100", /* neon tail */
    "000111000" "001222100" "012333210" "123333321" "123343321"
    "123333321" "012333210" "001222100" "000111000", /* bokeh */
    "000020000" "100030001" "010131010" "001232100" "234444432"
    "001232100" "010131010" "100030001" "000020000"  /* prism */
};

/* Three more sakura poses (pose 0 is wf_m9[0]). */
static const char wf_sakura9[3][82] = {
    "000000000" "000001100" "000123200" "001344310" "013444200"
    "134443100" "123321000" "011100000" "000000000",
    "000010000" "000121000" "000343000" "001443100" "001443000"
    "001343100" "000232000" "000121000" "000010000",
    "000000000" "001100000" "002321000" "013443100" "002444310"
    "001344431" "000123321" "000001110" "000000000"
};

/* Theme, variant, {halo/edge RGB, core RGB}. */
static const uint32_t wf_pal[5][3][2] = {
    {{WF_RGB(255,73,137),WF_RGB(255,205,225)},
     {WF_RGB(211,77,166),WF_RGB(255,166,211)},
     {WF_RGB(255,130,157),WF_RGB(255,237,240)}},
    {{WF_RGB(74,164,255),WF_RGB(235,249,255)},
     {WF_RGB(67,219,239),WF_RGB(191,244,255)},
     {WF_RGB(130,131,255),WF_RGB(223,225,255)}},
    {{WF_RGB(0,164,77),WF_RGB(177,255,194)},
     {WF_RGB(0,178,203),WF_RGB(179,255,255)},
     {WF_RGB(153,45,228),WF_RGB(241,201,255)}},
    {{WF_RGB(255,135,31),WF_RGB(255,246,177)},
     {WF_RGB(23,197,173),WF_RGB(183,255,232)},
     {WF_RGB(255,199,61),WF_RGB(255,255,218)}},
    {{WF_RGB(113,131,255),WF_RGB(238,247,255)},
     {WF_RGB(255,92,198),WF_RGB(255,225,251)},
     {WF_RGB(70,219,244),WF_RGB(205,255,255)}}
};

static const int16_t wf_vel[5][2] = {
    {-49,70}, {10,52}, {0,178}, {23,-20}, {12,25}
};
static const uint8_t wf_count[3] = {16,24,36};
static const uint8_t wf_alpha[5] = {0,40,96,176,255};

static uint32_t wf_rand(void)
{
    uint32_t x = wf_rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return wf_rng = x;
}

static inline uint32_t wf_pack(uint32_t c, int fmt)
{
    uint32_t r = c & 255u, g = (c >> 8) & 255u, b = (c >> 16) & 255u;
    switch (fmt) {
    case WF_565:  return (r>>3) | ((g>>2)<<5) | ((b>>3)<<11);
    case WF_5551: return (r>>3) | ((g>>3)<<5) | ((b>>3)<<10) | 0x8000u;
    case WF_4444: return (r>>4) | ((g>>4)<<4) | ((b>>4)<<8) | 0xf000u;
    default:      return c | 0xff000000u;
    }
}

static inline uint32_t wf_div255(uint32_t x)
{
    x += 128u;
    return (x + (x >> 8)) >> 8;
}

static inline uint32_t wf_mix(uint32_t d, uint32_t s, unsigned a)
{
    return wf_div255(d * (255u-a) + s*a);
}

static inline void wf_put_px(volatile void *p, int fmt, uint32_t c)
{
    if (fmt == WF_8888) *(volatile uint32_t *)p = c;
    else                *(volatile uint16_t *)p = (uint16_t)c;
}

static inline void blend_px(volatile void *p, int fmt, uint32_t c, unsigned a)
{
    uint32_t d, out;
    if (!a) return;
    if (a == 255u) { wf_put_px(p,fmt,c); return; }
    if (fmt == WF_8888) {
        d = *(volatile uint32_t *)p;
        out = (d & 0xff000000u)
            | wf_mix(d&255u,c&255u,a)
            | (wf_mix((d>>8)&255u,(c>>8)&255u,a)<<8)
            | (wf_mix((d>>16)&255u,(c>>16)&255u,a)<<16);
        *(volatile uint32_t *)p = out;
        return;
    }
    d = *(volatile uint16_t *)p;
    switch (fmt) {
    case WF_565:
        out = wf_mix(d&31u,c&31u,a)
            | (wf_mix((d>>5)&63u,(c>>5)&63u,a)<<5)
            | (wf_mix((d>>11)&31u,(c>>11)&31u,a)<<11);
        break;
    case WF_5551:
        out = (d&0x8000u) | wf_mix(d&31u,c&31u,a)
            | (wf_mix((d>>5)&31u,(c>>5)&31u,a)<<5)
            | (wf_mix((d>>10)&31u,(c>>10)&31u,a)<<10);
        break;
    default:
        out = (d&0xf000u) | wf_mix(d&15u,c&15u,a)
            | (wf_mix((d>>4)&15u,(c>>4)&15u,a)<<4)
            | (wf_mix((d>>8)&15u,(c>>8)&15u,a)<<8);
        break;
    }
    *(volatile uint16_t *)p = (uint16_t)out;
}

static void init_particles(int fx, int tier)
{
    unsigned i;
    wf_fx = WF_OFF;
    if (fx < WF_SAKURA || fx > WF_PRISM || tier < WF_LITE || tier > WF_ULTRA) return;
    wf_rng = 0x9e3779b9u ^ ((uint32_t)fx << 16) ^ (uint32_t)tier;
    for (i=0; i<wf_count[tier]; ++i) {
        WfParticle *p = &wf_p[i];
        p->x = (int32_t)(wf_rand() % (WF_W*256u));
        p->y = (int32_t)(wf_rand() % (WF_H*256u));
        p->phase = (uint8_t)wf_rand();
        p->rate = (uint8_t)(1u + (wf_rand() & 3u));
        p->variant = (uint8_t)(wf_rand() % 3u);
        p->depth = (uint8_t)(tier == WF_ULTRA ? i/12u : 1u);
    }
    wf_tier = (uint8_t)tier;
    wf_fx = (uint8_t)fx;
}

static inline void wf_step(WfParticle *p, int theme, int tier)
{
    int z = p->depth + 1;
    int dx = wf_vel[theme][0] * z;
    int dy = wf_vel[theme][1] * z;
    if (tier != WF_LITE) {
        int s = wf_sin[p->phase >> 2];
        if (theme == WF_SAKURA-1) dx += s*z;
        else if (theme == WF_SNOW-1) dx += s*z/2;
        else if (theme == WF_FIREFLY-1 || theme == WF_PRISM-1) {
            int q = wf_sin[(((unsigned)p->phase + 64u) & 255u) >> 2];
            dx += s*z/2; dy += q*z/3;
        }
    }
    p->x += dx; p->y += dy;
    p->phase = (uint8_t)(p->phase + p->rate);
    if (p->x < -8*256) p->x += (WF_W+16)*256;
    else if (p->x >= (WF_W+8)*256) p->x -= (WF_W+16)*256;
    if (p->y < -8*256) p->y += (WF_H+16)*256;
    else if (p->y >= (WF_H+8)*256) p->y -= (WF_H+16)*256;
}

static inline void wf_dot(volatile uint8_t *fb, int stride, int fmt,
                          int x, int y, uint32_t c)
{
    if ((unsigned)x < WF_W && (unsigned)y < WF_H) {
        size_t off = (size_t)y*(unsigned)stride + (unsigned)x;
        wf_put_px(fb + (off << (fmt == WF_8888 ? 2 : 1)),fmt,c);
    }
}

static void wf_sprite(volatile uint8_t *fb, int stride, int fmt,
                      int x, int y, const char *mask, int n,
                      uint32_t edge, uint32_t core, uint32_t ladder,
                      unsigned flip)
{
    int l=x-n/2, t=y-n/2, sx0=0, sy0=0, sx1=n, sy1=n, sy, sx;
    unsigned shift = fmt == WF_8888 ? 2u : 1u;
    if (l < 0) sx0=-l;
    if (t < 0) sy0=-t;
    if (l+n > WF_W) sx1=WF_W-l;
    if (t+n > WF_H) sy1=WF_H-t;
    if (sx0>=sx1 || sy0>=sy1) return;
    for (sy=sy0; sy<sy1; ++sy) {
        const char *row = mask + sy*n;
        volatile uint8_t *dst = fb + (((size_t)(t+sy)*(unsigned)stride + (unsigned)(l+sx0))<<shift);
        for (sx=sx0; sx<sx1; ++sx) {
            unsigned v = (unsigned)(row[flip ? n-1-sx : sx]-'0');
            if (v) {
                unsigned a = (ladder >> ((v-1u)*8u)) & 255u;
                blend_px(dst,fmt,v>=3u ? core : edge,a);
            }
            if (sx+1 < sx1) dst += 1u<<shift;
        }
    }
}

static inline uint32_t wf_ladder(unsigned gain)
{
    return wf_div255(wf_alpha[1]*gain)
        | (wf_div255(wf_alpha[2]*gain)<<8)
        | (wf_div255(wf_alpha[3]*gain)<<16)
        | (wf_div255(wf_alpha[4]*gain)<<24);
}

static void step_and_draw_particles(void *fb, int stride, int fmt, int fx, int tier)
{
    unsigned i, theme;
    volatile uint8_t *vram = (volatile uint8_t *)fb;
    if (fx == WF_OFF) { wf_fx=WF_OFF; return; }
    if (!fb || stride<WF_W || stride>2048 || (unsigned)fmt>WF_8888 ||
        fx<WF_SAKURA || fx>WF_PRISM || (unsigned)tier>WF_ULTRA ||
        ((uintptr_t)fb & (fmt==WF_8888 ? 3u : 1u))) return;
    if (wf_fx!=fx || wf_tier!=tier) init_particles(fx,tier);
    theme=(unsigned)(fx-1);
    for (i=0; i<wf_count[tier]; ++i) {
        WfParticle *p=&wf_p[i];
        unsigned variant=p->variant;
        uint32_t edge, core, ladder;
        int x,y,n;
        const char *mask;
        unsigned flip=0;
        wf_step(p,(int)theme,tier);
        x=p->x/256; y=p->y/256;
        if (fx==WF_PRISM && tier==WF_ULTRA)
            variant=(variant+(p->phase>>6))%3u;
        core=wf_pack(wf_pal[theme][variant][1],fmt);
        if (tier==WF_LITE) {
            wf_dot(vram,stride,fmt,x,y,core);
            if (fx==WF_CYBER || fx==WF_SAKURA) {
                edge=wf_pack(wf_pal[theme][variant][0],fmt);
                wf_dot(vram,stride,fmt,x+(fx==WF_SAKURA),y-1,edge);
            }
            continue;
        }
        edge=wf_pack(wf_pal[theme][variant][0],fmt);
        if (tier==WF_MEDIUM) {
            n=5; mask=wf_m5[theme];
            ladder=0xffff8080u;
            flip=fx==WF_SAKURA && (p->phase&128u);
        } else {
            unsigned z=p->depth, gain= z==0 ? 136u : z==1 ? 204u : 255u;
            n=5+2*(int)z;
            mask=z==0 ? wf_m5[theme] : z==1 ? wf_m7[theme] : wf_m9[theme];
            if (fx==WF_SAKURA) {
                unsigned pose=p->phase>>6;
                if (z==2 && pose) mask=wf_sakura9[pose-1u];
                else if (z!=2) flip=pose&1u;
            }
            if (fx==WF_FIREFLY || fx==WF_PRISM) {
                unsigned pulse=160u+(unsigned)(wf_sin[p->phase>>2]+127)*95u/254u;
                gain=wf_div255(gain*pulse);
            }
            ladder=wf_ladder(gain);
        }
        wf_sprite(vram,stride,fmt,x,y,mask,n,edge,core,ladder,flip);
    }
}

#endif
