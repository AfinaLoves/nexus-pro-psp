#ifndef NEXUS_AUDIO_HOOKS_H
#define NEXUS_AUDIO_HOOKS_H
#include "audio_dsp.h"
typedef struct { unsigned me_jobs,cpu_jobs,bypassed; int installed,last_me; } AudioHookStatus;
int audio_hooks_init(void);
int audio_hooks_shutdown(void);
void audio_hooks_configure(const AudioDspParams *params);
void audio_hooks_get_status(AudioHookStatus *status);
#endif
