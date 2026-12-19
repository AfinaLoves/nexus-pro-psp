/* Comprehensive ASan + UBSan Unit Test Suite for Project Nexus Pro v4.0 */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "../src/ui/renderer.h"
#include "../src/ui/hud.h"
#include "../src/ui/menu.h"
#include "../src/core/config.h"
#include "../src/plugins/input_pro/input_pro.h"

#define PSP_CTRL_UP       0x000010
#define PSP_CTRL_RIGHT    0x000020
#define PSP_CTRL_DOWN     0x000040
#define PSP_CTRL_LEFT     0x000080
#define PSP_CTRL_CIRCLE   0x002000
#define PSP_CTRL_CROSS    0x004000

static NexusConfig g_cfg;
static u64 g_time_us = 1000000ULL;

u64 nexus_sim_time_us(void) { return g_time_us; }
void nexus_config_init_defaults(NexusConfig *cfg) { memset(cfg, 0, sizeof(*cfg)); cfg->hud_mode = HUD_MODE_PRO; }
NexusConfig* nexus_config_get(void) { return &g_cfg; }
const char* nexus_power_mode_name(int m) { (void)m; return "SMART"; }
const char* nexus_power_mode_desc(int m) { (void)m; return "SMART"; }
const char* nexus_fps_cap_name(int c) { (void)c; return "40 FPS"; }
uint32_t    nexus_fps_cap_us(int c) { (void)c; return 25000u; }
const char* nexus_hud_opacity_name(int o) { (void)o; return "70%"; }
uint8_t     nexus_hud_opacity_alpha(int o) { (void)o; return 178u; }
int         nexus_module_enabled(uint32_t m) { (void)m; return 1; }

static void test_input_pro(void) {
    input_pro_init();
    input_pro_set_stick_mode(STICK_DZ_20);
    input_pro_set_swap_xo(0);
    input_pro_set_swap_dpad(0);

    /* Deadzone 20% = 26 -> drift of +20 should snap to 128 */
    unsigned int btn = 0;
    uint8_t lx = 148, ly = 110;
    input_pro_process_raw(&btn, &lx, &ly, 0);
    assert(lx == 128 && ly == 128);

    /* Beyond deadzone should map smoothly > 128 and <= 255 */
    lx = 255; ly = 0;
    input_pro_process_raw(&btn, &lx, &ly, 0);
    assert(lx == 255 && ly <= 2);

    /* Swap X/O in positive and negative modes */
    input_pro_set_swap_xo(1);
    btn = PSP_CTRL_CROSS;
    input_pro_process_raw(&btn, &lx, &ly, 0);
    assert(btn == PSP_CTRL_CIRCLE);

    btn = ~PSP_CTRL_CROSS;
    input_pro_process_raw(&btn, &lx, &ly, 1);
    assert((~btn) == PSP_CTRL_CIRCLE);
    input_pro_set_swap_xo(0);

    /* Swap D-Pad <-> Stick */
    input_pro_set_swap_dpad(1);
    input_pro_set_stick_mode(STICK_DZ_OFF);
    btn = PSP_CTRL_RIGHT;
    lx = 128; ly = 20; /* Stick UP -> should become D-Pad UP; D-Pad RIGHT -> lx=255 */
    input_pro_process_raw(&btn, &lx, &ly, 0);
    assert((btn & PSP_CTRL_UP) != 0);
    assert((btn & PSP_CTRL_RIGHT) == 0);
    assert(lx == 255);
    input_pro_set_swap_dpad(0);
    printf("[PASS] test_input_pro (deadzone, swap X/O, swap D-pad; turbo removed)\n");
}

static void test_renderer_all_formats_and_clipping(void) {
    static u32 fb32[512 * 272];
    static u16 fb16[512 * 272];
    int fmts[4] = {
        PSP_DISPLAY_PIXEL_FORMAT_8888,
        PSP_DISPLAY_PIXEL_FORMAT_565,
        PSP_DISPLAY_PIXEL_FORMAT_5551,
        PSP_DISPLAY_PIXEL_FORMAT_4444
    };
    u16 hist[64];
    for (int i = 0; i < 64; i++) hist[i] = (u16)(150 + (i % 10) * 15);

    for (int f = 0; f < 4; f++) {
        void *buf = (fmts[f] == PSP_DISPLAY_PIXEL_FORMAT_8888) ? (void *)fb32 : (void *)fb16;
        memset(buf, 0, (fmts[f] == PSP_DISPLAY_PIXEL_FORMAT_8888) ? sizeof(fb32) : sizeof(fb16));
        renderer_set_framebuffer(buf, 512, fmts[f]);

        /* Out-of-bounds clipping stress test (ASan catches any OOB!) */
        renderer_fill_round_rect(-20, -10, 80, 40, 8, COLOR_CYAN);
        renderer_fill_round_rect_grad_v(440, 240, 90, 60, 10, COLOR_RED, COLOR_YELLOW);
        renderer_draw_round_rect(-5, 260, 500, 30, 6, COLOR_WHITE);
        renderer_draw_shadow_round_rect(10, 10, 100, 50, 8, 3, 120);
        renderer_draw_text_font(-12, 5, "NEXUS PRO \xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 24\xC2\xB0" "C \xE2\x80\xA2", COLOR_WHITE, NEXUS_FONT_BODY);
        renderer_draw_text_font(450, 265, "EDGE CLIP", COLOR_GREEN, NEXUS_FONT_TITLE);
        renderer_draw_toggle(20, 40, 1, COLOR_CYAN);
        renderer_draw_slider(20, 60, 100, 6, 7, 10, COLOR_CYAN, COLOR_DARK_GRAY);
        renderer_draw_battery_icon(20, 80, 85, COLOR_WHITE);
        renderer_draw_sparkline(20, 100, 120, 24, hist, 64, 30, COLOR_CYAN);
    }

    char ibuf[32];
    nexus_fast_itoa(ibuf, 0);      assert(strcmp(ibuf, "0") == 0);
    nexus_fast_itoa(ibuf, -12345); assert(strcmp(ibuf, "-12345") == 0);
    nexus_fast_itoa(ibuf, 546);    assert(strcmp(ibuf, "546") == 0);
    printf("[PASS] test_renderer_all_formats_and_clipping (8888/565/5551/4444 + ASan)\n");
}

static void test_hud_and_frametime(void) {
    nexus_config_init_defaults(&g_cfg);
    hud_init();
    hud_trigger_custom_toast("TEST", "OK", 1000, COLOR_GREEN);
    assert(hud_is_toast_active() == 1);

    for (int i = 0; i < 120; i++) {
        g_time_us += (i == 50) ? 40000ULL : 16666ULL;
        hud_notify_vblank();
        hud_update();
    }
    HudStats st;
    hud_get_stats(&st);
    assert(st.fps_x10 >= 500 && st.fps_x10 <= 620);
    assert(st.fps_low_int >= 20 && st.fps_low_int <= 60);
    assert(hud_is_toast_active() == 0); /* Expired after > 1000ms */
    printf("[PASS] test_hud_and_frametime (fps_x10=%d, 1%%low=%d)\n", st.fps_x10, st.fps_low_int);
}

static void test_low_ram_hud(void) {
    static u32 fb[512 * 272];
    renderer_set_framebuffer(fb, 512, PSP_DISPLAY_PIXEL_FORMAT_8888);
    hud_init();
    hud_set_mode(HUD_MODE_FPS_ONLY);
    g_cfg.osd_mode = OSD_MODE_NEXUS_ISLAND;
    g_cfg.hud_pos = HUD_POS_TOP_CENTER;
    hud_trigger_custom_toast("1234567890123456789012345678901",
                             "12345678901234567890123456789012345678901234567",
                             1000, COLOR_GREEN);
    g_time_us += 260000;
    hud_update();
    hud_prepare_frame(0);
    hud_render_frame(0);
    hud_set_visible(0);
    hud_trigger_panic("メモリぶそく", "エフェクトをていし");
    for (int i = 0; i < 6; ++i)
        hud_trigger_custom_toast("ordinary","event",800,COLOR_GREEN);
    for (int overlay = 0; overlay < 2; ++overlay) {
        memset(fb, 0, sizeof(fb));
        hud_prepare_frame(overlay);
        hud_render_toast(overlay, overlay);
        assert(fb[18 * 512 + 240] != 0 && fb[250 * 512 + 240] == 0);
    }
    g_time_us += 4001000;
    hud_update();
    assert(!hud_is_toast_active());
    hud_shutdown();
    puts("[PASS] Long Island text and priority low RAM banner");
}

int main(void) {
    test_input_pro();
    test_renderer_all_formats_and_clipping();
    test_hud_and_frametime();
    test_low_ram_hud();
    printf("Input, renderer and HUD PASS\n");
    return 0;
}
