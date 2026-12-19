#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/plugins/fps_unlock/frame_pace_guard.h"
#include "../src/plugins/fps_unlock/fps_db_patch.h"

static void warm(FramePaceGuard *p, uint32_t period) {
    *p = (FramePaceGuard){0};
    frame_pace_guard(p, UINT32_MAX - 10000u, 0);
    for (int i = 0; i < 32; ++i)
        frame_pace_guard(p, p->previous + period, 0);
    assert(!p->tripped && p->native_us == period);
}

int main(void) {
    FramePaceGuard p;
    warm(&p, 33333);
    assert(pace_wait(&p, -1) == -1 && pace_wait(&p, 1) == 1);
    for (int i = 0; i < 240; ++i) {
        assert(pace_wait(&p, 2) == 1);
        frame_pace_guard(&p, p.previous + ((i % 2) ? 18333u : 15000u), 1);
    }
    assert(!p.tripped);
    assert(pace_wait(&p, 3) == 3 && p.tripped && p.notify);
    assert(pace_wait(&p, 2) == 2);

    warm(&p, 50000);
    for (int i = 0; i < 6; ++i) {
        assert(pace_wait(&p, 2) == 1);
        frame_pace_guard(&p, p.previous + 16667u, 1);
    }
    assert(p.tripped && p.notify && pace_wait(&p, 2) == 2);

    warm(&p, 33333);
    for (int i = 0; i < 12; ++i)
        frame_pace_guard(&p, p.previous + 3000u, 1);
    assert(!p.tripped); /* no intervention */
    for (int i = 0; i < 5; ++i) {
        pace_wait(&p, 2);
        frame_pace_guard(&p, p.previous + 1000u, 1);
    }
    frame_pace_guard(&p, p.previous + 500000u, 1);
    assert(!p.tripped && !p.window_n);

    warm(&p, 16667);
    assert(pace_vcount(&p, UINT32_MAX, 1) == UINT32_MAX);
    assert(pace_vcount(&p, 0u, 1) == 1u);
    assert(pace_vcount(&p, 0u, 1) == 1u);
    assert(pace_vcount(&p, 1u, 1) == 3u);
    assert(pace_vcount(&p, 2u, 0) == 4u); /* reload: native delta */
    assert(pace_vcount(&p, 3u, 1) == 5u);
    assert(pace_wait(&p, 2) == 1);
    assert(pace_vcount(&p, 4u, 1) == 6u); /* don't compound boosts */
    assert(pace_wait(&p, 3) == 3);
    assert(pace_vcount(&p, 5u, 1) == 7u); /* no backwards jump */

    /* Single WaitVblankStart per-frame token bucket */
    warm(&p, 33333);
    for (int i = 0; i < 60; ++i) {
        assert(pace_wait_single(&p) == 1); /* 1st wait kept */
        assert(pace_wait_single(&p) == 0); /* 2nd wait skipped -> 60 FPS */
        frame_pace_guard(&p, p.previous + 16667u, 1);
    }
    assert(!p.tripped);
    /* 3rd wait in same frame = <=20Hz cutscene -> trip guard */
    assert(pace_wait_single(&p) == 1);
    assert(pace_wait_single(&p) == 0);
    assert(pace_wait_single(&p) == 1 && p.tripped && p.notify);

    /* 30 FPS DelayThread pacer: cuts ~33.3ms once per frame, leaves others untouched */
    warm(&p, 33333);
    assert(pace_delay_us(&p, 10000u, 1) == 10000u);
    assert(pace_delay_us(&p, 50000u, 1) == 50000u);
    assert(pace_delay_us(&p, 33333u, 1) == 16666u);
    assert(pace_delay_us(&p, 33333u, 1) == 33333u); /* once per frame */
    frame_pace_guard(&p, p.previous + 16667u, 1);
    assert(pace_delay_us(&p, 33333u, 1) == 16666u); /* reset on present */
    assert(pace_delay_us(&p, 33333u, 0) == 33333u); /* disabled */

    /* Safe reversible CWCheat _L patch engine (Project DIVA + bounds + restore) */
    {
        static uint8_t fake_ram[4096];
        memset(fake_ram, 0, sizeof(fake_ram));
        /* Project DIVA style 0xE0 16-bit conditional + 0x20 32-bit write */
        *(uint32_t *)(fake_ram + 0x100) = 0x14200002u;
        FpsDbPatchSet ps;
        memset(&ps, 0, sizeof(ps));
        assert(fps_db_add_line(&ps, "0xE0011420 0x00000102"));
        assert(fps_db_add_line(&ps, "0x20000100 0x10000003"));
        /* Out-of-bounds and unaligned writes must be silently ignored (zero crash) */
        assert(fps_db_add_line(&ps, "0x20000101 0xDEADBEEF"));
        assert(fps_db_add_line(&ps, "0x20FFFFFF 0xDEADBEEF"));
        /* 0xD0 mismatch must skip following write */
        assert(fps_db_add_line(&ps, "0xD0000200 0x00005480"));
        assert(fps_db_add_line(&ps, "0x20000200 0x10840004"));
        /* 0xE1 8-bit conditional match */
        fake_ram[0x300] = 0x02u;
        assert(fps_db_add_line(&ps, "0xE1010002 0x00000300"));
        assert(fps_db_add_line(&ps, "0x00000300 0x00000001"));

        assert(fps_db_apply(&ps, fake_ram, sizeof(fake_ram), NULL) == 2);
        assert(*(uint32_t *)(fake_ram + 0x100) == 0x10000003u);
        assert(*(uint32_t *)(fake_ram + 0x200) == 0u);
        assert(fake_ram[0x300] == 0x01u);
        assert(ps.applied_any == 1 && ps.saved_count == 2);

        /* Clean restore must revert every modified address */
        fps_db_restore(&ps, fake_ram, sizeof(fake_ram), NULL);
        assert(*(uint32_t *)(fake_ram + 0x100) == 0x14200002u);
        assert(fake_ram[0x300] == 0x02u);
        assert(ps.applied_any == 0 && ps.saved_count == 0);
    }

    /* Soft-trip (loading screen / 3rd VBlank) recovers after 180 stable frames;
     * Hard-trip (real 2x speedup in fixed-step game like Undertale) never auto-recovers. */
    warm(&p, 33333);
    assert(pace_wait_single(&p) == 1);
    assert(pace_wait_single(&p) == 0);
    assert(pace_wait_single(&p) == 1 && p.tripped && !p.hard_tripped);
    for (int i = 0; i < 180; ++i)
        frame_pace_guard(&p, p.previous + 33333u, 1);
    assert(!p.tripped); /* recovered after cutscene/loading */

    warm(&p, 50000);
    for (int i = 0; i < 6; ++i) {
        assert(pace_wait(&p, 2) == 1);
        frame_pace_guard(&p, p.previous + 16667u, 1);
    }
    assert(p.tripped && p.hard_tripped);
    for (int i = 0; i < 300; ++i)
        frame_pace_guard(&p, p.previous + 33333u, 1);
    assert(p.tripped && p.hard_tripped); /* fixed-step stays protected */

    /* GTA VCS (ULUS10160) 60 FPS E0-guarded patch + clean restore */
    {
        static uint8_t gta_ram[0x400];
        memset(gta_ram, 0, sizeof(gta_ram));
        *(uint32_t *)(gta_ram + 0x100) = 0x1000FFF7u;
        FpsDbPatchSet ps;
        memset(&ps, 0, sizeof(ps));
        assert(fps_db_add_line(&ps, "0xE001FFF7 0x00000100"));
        assert(fps_db_add_line(&ps, "0x20000100 0x00000000"));
        assert(fps_db_apply(&ps, gta_ram, sizeof(gta_ram), NULL) == 1);
        assert(*(uint32_t *)(gta_ram + 0x100) == 0x00000000u);
        fps_db_restore(&ps, gta_ram, sizeof(gta_ram), NULL);
        assert(*(uint32_t *)(gta_ram + 0x100) == 0x1000FFF7u);
    }

    puts("Pace guard PASS");
    return 0;
}
