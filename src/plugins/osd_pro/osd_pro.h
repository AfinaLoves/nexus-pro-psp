#ifndef NEXUS_OSD_PRO_H
#define NEXUS_OSD_PRO_H

#include <stdint.h>

#define OSD_VOL_MAX 30

void osd_pro_init(void);
void osd_pro_shutdown(void);
void osd_pro_set_mode(int osd_mode);
int  osd_pro_get_mode(void);

/* 30-step native hardware volume (0..30) */
int  osd_pro_get_volume30(void);
void osd_pro_set_volume30(int step30, int show_osd);
void osd_pro_step_volume30(int delta);

/* Legacy aliases */
int  osd_pro_get_volume20(void);
void osd_pro_set_volume20(int step, int show_osd);
void osd_pro_step_volume20(int delta);

/* Called at 60Hz from nexus_poll_input(). Returns 1 if stick should be masked from game. */
int  osd_pro_poll_input(uint32_t cur, uint32_t pressed, uint32_t released, uint8_t lx, uint8_t ly);
int  osd_pro_should_mask_stick(void);
int  osd_pro_is_suppressing_sony(void);

#endif
