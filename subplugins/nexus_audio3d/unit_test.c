#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "dsp.h"

int main(void) {
    static Audio3DEngine eng;
    int16_t pcm[512 * 2];
    a3d_reset_all(&eng);

    for (int preset = 1; preset < AUDIO3D_COUNT; preset++) {
        eng.preset = preset;
        int32_t peak = 0;
        int64_t dc_sum = 0;
        for (int blk = 0; blk < 12; blk++) {
            for (int i = 0; i < 512; i++) {
                double t = (double)(blk * 512 + i) / 44100.0;
                pcm[i * 2 + 0] = (int16_t)(18000.0 * sin(2.0 * 3.14159265 * 440.0 * t));
                pcm[i * 2 + 1] = (int16_t)(18000.0 * sin(2.0 * 3.14159265 * 660.0 * t));
            }
            a3d_process_block(&eng, 8, pcm, 512, 1, 1);
            for (int i = 0; i < 512 * 2; i++) {
                int32_t a = pcm[i] < 0 ? -pcm[i] : pcm[i];
                if (a > peak) peak = a;
                dc_sum += pcm[i];
            }
        }
        int32_t dc_avg = (int32_t)(dc_sum / (12 * 512 * 2));
        assert(peak > 5000 && peak <= 32767);
        assert(dc_avg > -800 && dc_avg < 800);
        printf("  preset %d (%s): peak=%d, dc_avg=%d OK\n",
               preset, a3d_preset_name(preset), peak, dc_avg);
    }
    assert(eng.hits == 4 * 12);
    /* Reconfigure sequence resets stream cleanly */
    for (int i = 0; i < 256 * 2; i++) pcm[i] = 1000;
    a3d_process_block(&eng, 1, pcm, 256, 1, 2);
    assert(eng.streams[1].known && eng.streams[1].frames == 256 && eng.streams[1].seq == 2);
    puts("nexus_audio3d OK");
    return 0;
}
