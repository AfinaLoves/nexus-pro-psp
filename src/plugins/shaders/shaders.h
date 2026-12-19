#ifndef NEXUS_SHADERS_H
#define NEXUS_SHADERS_H

#include <stdint.h>

/* Slot numbers are unchanged (config shader_mode 0..5 stays valid). */
typedef enum {
    SHADER_OFF         = 0,
    SHADER_SHARP       = 1, /* unsharp mask (needs 544 KB snapshot, lazy-allocated) */
    SHADER_VIVID_POP   = 2, /* gain 1.22 around mid-grey, blend only */
    SHADER_RETRO_SCAN  = 3, /* scanlines, blend only */
    SHADER_CONTRAST    = 4, /* deep contrast gain 1.30, blend only */
    SHADER_NIGHT_WARM  = 5, /* warm multiply tint, blend only */
    SHADER_GAMEBOY     = 6, /* luminance -> green phosphor ramp, blend only */
    SHADER_CINEMA_COOL = 7, /* cool cinematic tint + lift, blend only */
    SHADER_COUNT       = 8
} ShaderMode;

/* Legacy names so menu.c keeps compiling */
#define SHADER_DIVA_SMOOTH SHADER_SHARP
#define SHADER_CRISP_PIXEL SHADER_RETRO_SCAN
#define SHADER_GAMMA_DARK  SHADER_CONTRAST

typedef enum {
    AA_OFF         = 0,
    AA_SOFT_1TAP   = 1, /* 1-pass gentle subpixel AA (fast, keeps text readable) */
    AA_SHARP_MASK  = 2, /* 2-pass symmetric unsharp mask (high detail) */
    AA_CRISP_PIXEL = 3, /* 1-pass fast unsharp (half GPU cost of SHARP MASK) */
    AA_COUNT       = 4
} AaMode;

void        shaders_init(int game);
int         shaders_shutdown(void);          /* 0 = freed, -1 = GE still busy, keep module resident */
void        shaders_set_mode(ShaderMode mode);
ShaderMode  shaders_get_mode(void);
const char *shaders_get_name(ShaderMode mode);
void        shaders_set_aa(AaMode aa);
AaMode      shaders_get_aa(void);
const char *shaders_get_aa_name(AaMode aa);

/* Call from the sceDisplaySetFrameBuf hook, under the display semaphore, only in GAME.
 * Returns 1 if the GE is still drawing our list -> caller must skip CPU overlay this frame. */
int         shaders_busy(void);
int         shaders_apply_postprocess(void *topaddr, int stride, int format, int draw);

void        shaders_get_diag(uint32_t *ok_cnt, int *last_rc);
int         shaders_format_debug(char *buf, int cap);
uint32_t    shaders_get_draw_cnt(void);

#endif
