#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "macro.h"

int main(void) {
    static MacroEngine m;
    memset(&m, 0, sizeof(m));
    mf_start_record(&m, 0);
    assert(m.state == MF_STATE_RECORDING);
    mf_tick_sample(&m, 0x4000u, 200, 128);
    mf_tick_sample(&m, 0x4000u, 200, 128);
    mf_tick_sample(&m, 0x8000u, 128, 128);
    mf_stop(&m);
    assert(m.active.count == 2 && m.active.events[0].frame_delta == 2);

    mf_start_play(&m, 0);
    assert(m.state == MF_STATE_PLAYING);
    mf_tick_sample(&m, 0, 128, 128);
    assert(m.injecting && (m.playback & 0xFFFFu) == 0x4000u);
    mf_tick_sample(&m, 0, 128, 128);
    assert(m.injecting && (m.playback & 0xFFFFu) == 0x4000u);
    mf_tick_sample(&m, 0, 128, 128);
    assert(m.injecting && (m.playback & 0xFFFFu) == 0x8000u);
    /* Manual button cancels playback */
    mf_tick_sample(&m, 0x0010u, 128, 128);
    assert(!m.injecting && m.state == MF_STATE_IDLE);
    puts("nexus_macro OK");
    return 0;
}
