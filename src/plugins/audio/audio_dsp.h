#ifndef NEXUS_AUDIO_DSP_H
#define NEXUS_AUDIO_DSP_H
#include <stdint.h>
#define AUDIO_MAX_FRAMES 1024U
#define AUDIO_STREAMS 9U /* 8 normal channels, shared Output2/SRC hardware channel */
typedef struct { int32_t preset, gain, depth, bass, drc; } AudioDspParams;
typedef struct {
    int16_t haas[18][2];
    int16_t comb_a[43][2], comb_b[61][2], allpass[17][2];
    int32_t shadow[2], low[2], envelope;
    uint32_t haas_pos, comb_a_pos, comb_b_pos, allpass_pos;
    int32_t preset;
} AudioDspStream;
typedef struct { AudioDspStream stream[AUDIO_STREAMS]; } AudioDspState;
typedef struct __attribute__((aligned(64))) {
    uint32_t pcm, state_in, state_out, frames, channels, stream;
    AudioDspParams params;
    uint32_t padding[5];
} AudioMeJob;
void audio_dsp_reset(AudioDspState *state);
void audio_dsp_reset_stream(AudioDspState *state, unsigned stream);
void audio_dsp_preset(AudioDspParams *params, int preset);
void audio_dsp_sanitize(AudioDspParams *params);
int audio_dsp_bypass(const AudioDspParams *params);
int16_t audio_dsp_limit(int32_t sample);
void audio_dsp_process(AudioDspState *state, int16_t *pcm, unsigned frames,
                       unsigned channels, unsigned stream, const AudioDspParams *params);
void audio_dsp_process_stereo(AudioDspState *state,int16_t *pcm,unsigned frames,
                              unsigned stream,const AudioDspParams *params);
const char *audio_dsp_preset_name(int preset);
#endif
