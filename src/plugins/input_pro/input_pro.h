#ifndef NEXUS_INPUT_PRO_H
#define NEXUS_INPUT_PRO_H

#include <stdint.h>
#ifndef NEXUS_HOST_SIM
#include <pspctrl.h>
#endif

typedef enum {
    STICK_DZ_OFF   = 0,
    STICK_DZ_10    = 1,
    STICK_DZ_20    = 2,
    STICK_DZ_30    = 3,
    STICK_DZ_WIDE  = 4,
    STICK_DZ_COUNT = 5
} InputStickMode;

/* Flexible button remap presets (rescue for broken L/R shifts on old PSPs) */
typedef enum {
    REMAP_OFF     = 0,  /* passthrough */
    REMAP_SWAP_LR = 1,  /* SWAP L <-> R */
    REMAP_NOTE_LR = 2,  /* SELECT -> L, START -> R (reserve for broken triggers) */
    REMAP_SHOOTER = 3,  /* R -> CROSS, L -> SQUARE */
    REMAP_L2R     = 4,  /* L -> R mirror (one hand / broken L) */
    REMAP_COUNT   = 5
} InputRemapMode;

typedef struct {
    uint8_t raw_x, raw_y;
    uint8_t out_x, out_y;
} InputLiveState;

/* Stick wear / drift diagnostics (static, no malloc, no float) */
typedef struct {
    uint8_t  rest_drift;   /* max |raw-128| seen while stick was near center (rest) */
    uint8_t  min_x, max_x; /* observed travel range on X axis (0..255) */
    uint8_t  min_y, max_y; /* observed travel range on Y axis (0..255) */
    uint8_t  reach_pct;    /* best axis reach in % of full 0..255 travel */
    uint8_t  status;       /* 0=OK, 1=DRIFT, 2=WORN */
    uint8_t  rec_dz;       /* recommended deadzone: 10, 20 or 30 */
    uint8_t  samples;      /* number of valid samples accumulated */
} InputDiag;

void input_pro_init(void);
void input_pro_set_stick_mode(int mode);
int  input_pro_get_stick_mode(void);
const char* input_pro_stick_mode_name(int mode);

void input_pro_set_swap_xo(int enable);
int  input_pro_get_swap_xo(void);

void input_pro_set_swap_dpad(int enable);
int  input_pro_get_swap_dpad(void);

/* Flexible button remap (0..4, see InputRemapMode) */
void input_pro_set_remap(int mode);
int  input_pro_get_remap(void);
const char* input_pro_remap_name(int mode, int ru);

/* XMB analog stick: analog deflection -> D-Pad emulation in VSH only */
void input_pro_set_xmb_stick(int enable);
int  input_pro_get_xmb_stick(void);
void input_pro_set_vsh(int vsh);

/* Stick health / wear diagnostics */
void input_pro_reset_diag(void);
void input_pro_get_diag(InputDiag *out);

/* Hot-path input processor called from ctrl hooks (zero syscalls, zero float) */
void input_pro_process_raw(unsigned int *buttons, uint8_t *lx, uint8_t *ly, int negative);
void input_pro_sample_menu_stick(uint8_t lx, uint8_t ly);
void input_pro_get_live(InputLiveState *out);

#endif /* NEXUS_INPUT_PRO_H */
