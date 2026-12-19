#ifndef NEXUS_AUDIO3D_H
#define NEXUS_AUDIO3D_H

#include <stdint.h>

typedef enum {
    AUDIO3D_OFF = 0,
    AUDIO3D_HEADPHONES = 1,
    AUDIO3D_SPEAKERS = 2,
    AUDIO3D_CONCERT = 3,
    AUDIO3D_NIGHT_BOOST = 4,
    AUDIO3D_COUNT = 5
} Audio3dPreset;

void audio3d_init(int enabled_in_game);
void audio3d_shutdown(void);
void audio3d_force_off(void);
void audio3d_set_preset(int preset);
int  audio3d_get_preset(void);
uint32_t audio3d_get_hits(void);
const char *audio3d_preset_name(int preset);

#endif
