#ifndef NEXUS_GRAPHS_H
#define NEXUS_GRAPHS_H

#include <stdint.h>
#include "../../ui/renderer.h"

#define GRAPH_POINTS     32
#define GRAPH_DAY_SLOTS  72  /* 72 x 20 min = 24 hours (00:00..23:59) */
#define NEXUS_GRAPHS_BIN "ms0:/seplugins/nexus_graphs.bin"

typedef enum {
    GRAPH_SCALE_1MIN  = 0, /* 1 sample/sec -> 1 minute */
    GRAPH_SCALE_1HOUR = 1, /* 1 sample/min -> 1 hour */
    GRAPH_SCALE_DAY   = 2, /* 24h persistent timeline (20m/slot, survives reboot) */
    GRAPH_SCALE_COUNT = 3
} GraphScale;

typedef struct {
    uint8_t  fps;        /* 0..65 */
    uint8_t  ft_ms;      /* 0..60 ms */
    uint16_t drain_ma;   /* absolute mA (0..1500) */
    uint16_t batt_mv;    /* 3200..4300 mV (0 = PSP was OFF in this slot) */
    uint8_t  temp_c;     /* 0..99 C */
    uint8_t  cpu_10mhz;  /* cpu_mhz / 10 */
} GraphSample;

void        graphs_init(void);
void        graphs_set_enabled(int enabled);
int         graphs_is_enabled(void);
void        graphs_push_1s(int fps, int ft_ms, int drain_ma, int batt_mv, int temp_c, int cpu_mhz);
int         graphs_load_day(void);
int         graphs_save_day(void);
const char *graphs_scale_name(int scale, int ru);
void        graphs_render_tab(int x, int y, int w, int h, int scale, int lang,
                              int cur_ma, int cur_mw, int rem_mah, int full_mah, int health_pct, int charging,
                              const NexusTheme *th);

#endif
