#include "input_pro.h"
#include <string.h>

#ifndef NEXUS_HOST_SIM
#include <pspctrl.h>
#else
#define PSP_CTRL_UP       0x000010
#define PSP_CTRL_RIGHT    0x000020
#define PSP_CTRL_DOWN     0x000040
#define PSP_CTRL_LEFT     0x000080
#define PSP_CTRL_LTRIGGER 0x000100
#define PSP_CTRL_RTRIGGER 0x000200
#define PSP_CTRL_TRIANGLE 0x001000
#define PSP_CTRL_CIRCLE   0x002000
#define PSP_CTRL_CROSS    0x004000
#define PSP_CTRL_SQUARE   0x008000
#define PSP_CTRL_SELECT   0x000008
#define PSP_CTRL_START    0x000004
#endif

static int s_stick_mode = STICK_DZ_OFF;
static int s_swap_xo    = 0;
static int s_swap_dpad  = 0;
static int s_xmb_stick  = 1;
static int s_is_vsh     = 0;
static int s_remap      = REMAP_OFF;
static InputLiveState s_live;
static InputDiag s_diag;

/* XMB stick emulation: deflection threshold from center (units of 0..255) */
#define XMB_STICK_TH        48
#define DIAG_REST_LIMIT     24   /* |raw-128| <= this counts as "at rest" */
#define DIAG_WORN_REACH     88   /* reach_pct below this => worn pot */
#define DIAG_DRIFT_REST     10   /* rest_drift above this => drift */

static void diag_update(uint8_t rx, uint8_t ry) {
    int dx = (int)rx - 128;
    int dy = (int)ry - 128;
    int adx = (dx < 0) ? -dx : dx;
    int ady = (dy < 0) ? -dy : dy;

    /* travel range per axis */
    if (rx < s_diag.min_x) s_diag.min_x = rx;
    if (rx > s_diag.max_x) s_diag.max_x = rx;
    if (ry < s_diag.min_y) s_diag.min_y = ry;
    if (ry > s_diag.max_y) s_diag.max_y = ry;

    /* best reach in % of full 0..255 travel (per axis, worst side wins) */
    int reach_x = s_diag.max_x - s_diag.min_x;
    int reach_y = s_diag.max_y - s_diag.min_y;
    if (reach_x < 0) reach_x = 0;
    if (reach_y < 0) reach_y = 0;
    int reach = (reach_x > reach_y) ? reach_x : reach_y;
    int pct = (reach * 100) / 255;
    if (pct > 100) pct = 100;
    if (pct > s_diag.reach_pct) s_diag.reach_pct = (uint8_t)pct;

    /* rest drift: max |raw-128| while stick was near center */
    if (adx <= DIAG_REST_LIMIT && ady <= DIAG_REST_LIMIT) {
        if (adx > s_diag.rest_drift) s_diag.rest_drift = (uint8_t)adx;
        if (ady > s_diag.rest_drift) s_diag.rest_drift = (uint8_t)ady;
    }

    if (s_diag.samples < 255) s_diag.samples++;

    /* health status + recommended deadzone.
       Do NOT flag WORN until the stick has actually moved (reach_pct >= 20):
       a fresh stick with few samples must not be misreported as worn. */
    if (s_diag.samples >= 8 && s_diag.reach_pct >= 20 && s_diag.reach_pct < DIAG_WORN_REACH) {
        s_diag.status = 2; /* WORN */
        s_diag.rec_dz = 30;
    } else if (s_diag.samples >= 8 && s_diag.rest_drift > DIAG_DRIFT_REST) {
        s_diag.status = 1; /* DRIFT */
        s_diag.rec_dz = (s_diag.rest_drift > 18) ? 30 : 20;
    } else {
        s_diag.status = 0; /* OK */
        s_diag.rec_dz = 10;
    }
}

void input_pro_init(void) {
    memset(&s_live, 0, sizeof(s_live));
    s_live.raw_x = 128; s_live.raw_y = 128;
    s_live.out_x = 128; s_live.out_y = 128;
    input_pro_reset_diag();
}

void input_pro_reset_diag(void) {
    memset(&s_diag, 0, sizeof(s_diag));
    s_diag.min_x = 128; s_diag.max_x = 128;
    s_diag.min_y = 128; s_diag.max_y = 128;
    s_diag.rec_dz = 10;
}

void input_pro_get_diag(InputDiag *out) {
    if (out) *out = s_diag;
}

void input_pro_set_xmb_stick(int enable) { s_xmb_stick = enable ? 1 : 0; }
int  input_pro_get_xmb_stick(void)       { return s_xmb_stick; }
void input_pro_set_vsh(int vsh)          { s_is_vsh = vsh ? 1 : 0; }

void input_pro_set_stick_mode(int mode) {
    if (mode >= 0 && mode < STICK_DZ_COUNT) s_stick_mode = mode;
}
int input_pro_get_stick_mode(void) { return s_stick_mode; }

const char* input_pro_stick_mode_name(int mode) {
    switch (mode) {
        case STICK_DZ_10:   return "DEADZONE 10%";
        case STICK_DZ_20:   return "DEADZONE 20%";
        case STICK_DZ_30:   return "DEADZONE 30%";
        case STICK_DZ_WIDE: return "WIDE REACH";
        default:            return "OFF (RAW)";
    }
}

void input_pro_set_remap(int mode) {
    if (mode >= 0 && mode < REMAP_COUNT) s_remap = mode;
}
int input_pro_get_remap(void) { return s_remap; }

const char* input_pro_remap_name(int mode, int ru) {
    switch (mode) {
        case REMAP_SWAP_LR: return ru ? "SWAP L<->R" : "SWAP L<->R";
        case REMAP_NOTE_LR: return ru ? "SEL->L  START->R" : "SEL->L  START->R";
        case REMAP_SHOOTER: return ru ? "R->X  L->SQUARE" : "R->X  L->SQUARE";
        case REMAP_L2R:     return ru ? "L->R MIRROR" : "L->R MIRROR";
        default:            return ru ? "ВЫКЛ" : "OFF";
    }
}

void input_pro_set_swap_xo(int enable)   { s_swap_xo = enable ? 1 : 0; }
int  input_pro_get_swap_xo(void)         { return s_swap_xo; }
void input_pro_set_swap_dpad(int enable) { s_swap_dpad = enable ? 1 : 0; }
int  input_pro_get_swap_dpad(void)       { return s_swap_dpad; }

static uint8_t filter_axis(uint8_t raw, int mode) {
    int d = (int)raw - 128;
    int ad = (d < 0) ? -d : d;
    int dz = 0;
    if (mode == STICK_DZ_10)      dz = 13;
    else if (mode == STICK_DZ_20) dz = 26;
    else if (mode == STICK_DZ_30) dz = 38;
    else if (mode == STICK_DZ_WIDE) {
        if (ad < 12) return 128;
        int scaled = (d * 145) / 100;
        int res = 128 + scaled;
        if (res < 0) res = 0;
        if (res > 255) res = 255;
        return (uint8_t)res;
    } else {
        return raw;
    }

    if (ad <= dz) return 128;
    /* Smooth linear re-mapping from [dz..127] -> [1..127] */
    int sign = (d < 0) ? -1 : 1;
    int rem = ad - dz;
    int span = 127 - dz;
    int mapped = (rem * 127) / (span > 0 ? span : 1);
    int res = 128 + sign * mapped;
    if (res < 0) res = 0;
    if (res > 255) res = 255;
    return (uint8_t)res;
}

void input_pro_sample_menu_stick(uint8_t lx, uint8_t ly) {
    s_live.raw_x = lx;
    s_live.raw_y = ly;
    s_live.out_x = filter_axis(lx, s_stick_mode);
    s_live.out_y = filter_axis(ly, s_stick_mode);
    /* Live wear diagnostics: keep Покой % / Ход % ticking in real time
       while the INPUT tab (or PPSSPP harness) is feeding stick samples. */
    diag_update(lx, ly);
}

void input_pro_process_raw(unsigned int *buttons, uint8_t *lx, uint8_t *ly, int negative) {
    if (!buttons || !lx || !ly) return;
    uint32_t b = negative ? (~(*buttons)) : (*buttons);
    uint8_t rx = *lx;
    uint8_t ry = *ly;
    s_live.raw_x = rx;
    s_live.raw_y = ry;

    /* 0. Stick health / wear diagnostics (integer math only) */
    diag_update(rx, ry);

    /* 1. Analog deadzone / anti-drift */
    uint8_t ox = filter_axis(rx, s_stick_mode);
    uint8_t oy = filter_axis(ry, s_stick_mode);

    /* 1b. XMB analog stick emulation: only in VSH, never in games */
    if (s_xmb_stick && s_is_vsh) {
        int dx = (int)ox - 128;
        int dy = (int)oy - 128;
        if (dx <= -XMB_STICK_TH) b |= PSP_CTRL_LEFT;
        else if (dx >= XMB_STICK_TH) b |= PSP_CTRL_RIGHT;
        if (dy <= -XMB_STICK_TH) b |= PSP_CTRL_UP;
        else if (dy >= XMB_STICK_TH) b |= PSP_CTRL_DOWN;
    }

    /* 2. Swap D-Pad <-> Analog */
    if (s_swap_dpad) {
        uint32_t dpad_in = b & (PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
        b &= ~(PSP_CTRL_UP | PSP_CTRL_DOWN | PSP_CTRL_LEFT | PSP_CTRL_RIGHT);
        if (ox < 84)       b |= PSP_CTRL_LEFT;
        else if (ox > 172) b |= PSP_CTRL_RIGHT;
        if (oy < 84)       b |= PSP_CTRL_UP;
        else if (oy > 172) b |= PSP_CTRL_DOWN;

        ox = (dpad_in & PSP_CTRL_LEFT) ? 0 : ((dpad_in & PSP_CTRL_RIGHT) ? 255 : 128);
        oy = (dpad_in & PSP_CTRL_UP)   ? 0 : ((dpad_in & PSP_CTRL_DOWN)  ? 255 : 128);
    }

    /* 3. Swap X <-> O */
    if (s_swap_xo) {
        uint32_t has_x = (b & PSP_CTRL_CROSS)  ? 1u : 0u;
        uint32_t has_o = (b & PSP_CTRL_CIRCLE) ? 1u : 0u;
        b &= ~(PSP_CTRL_CROSS | PSP_CTRL_CIRCLE);
        if (has_x) b |= PSP_CTRL_CIRCLE;
        if (has_o) b |= PSP_CTRL_CROSS;
    }

    /* 3b. Flexible button remap (O(1) bitwise, no malloc, no float) */
    if (s_remap != REMAP_OFF) {
        uint32_t l   = b & PSP_CTRL_LTRIGGER;
        uint32_t r   = b & PSP_CTRL_RTRIGGER;
        uint32_t sel = b & PSP_CTRL_SELECT;
        uint32_t st  = b & PSP_CTRL_START;
        switch (s_remap) {
            case REMAP_SWAP_LR: /* swap L <-> R */
                b &= ~(PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER);
                if (l) b |= PSP_CTRL_RTRIGGER;
                if (r) b |= PSP_CTRL_LTRIGGER;
                break;
            case REMAP_NOTE_LR: /* SELECT -> L, START -> R (broken trigger reserve) */
                b &= ~(PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER);
                if (sel) b |= PSP_CTRL_LTRIGGER;
                if (st)  b |= PSP_CTRL_RTRIGGER;
                break;
            case REMAP_SHOOTER: /* R -> CROSS, L -> SQUARE */
                b &= ~(PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER);
                if (l) b |= PSP_CTRL_SQUARE;
                if (r) b |= PSP_CTRL_CROSS;
                break;
            case REMAP_L2R: /* L -> R mirror (one hand / broken L) */
                b &= ~PSP_CTRL_LTRIGGER;
                if (l) b |= PSP_CTRL_RTRIGGER;
                break;
            default:
                break;
        }
    }

    s_live.out_x = ox;
    s_live.out_y = oy;
    *lx = ox;
    *ly = oy;
    *buttons = negative ? (~b) : b;
}

void input_pro_get_live(InputLiveState *out) {
    if (out) *out = s_live;
}
