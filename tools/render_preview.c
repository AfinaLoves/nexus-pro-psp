/* Host visual verification harness: renders real Nexus Pro v3.0 UI code to raw RGBA8888 frames */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "../src/ui/renderer.h"
#include "../src/ui/hud.h"
#include "../src/ui/menu.h"
#include "../src/core/config.h"
#include "../src/plugins/input_pro/input_pro.h"

static NexusConfig g_sim_cfg;
static u64 g_sim_us = 1000000ULL;

u64 nexus_sim_time_us(void) { return g_sim_us; }

void nexus_config_init_defaults(NexusConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->power_mode    = NEXUS_POWER_SMART;
    cfg->hud_mode      = HUD_MODE_GRAPH;
    cfg->hud_pos       = HUD_POS_TOP_RIGHT;
    cfg->ui_theme      = 0;
    cfg->thermal_guard = 1;
    cfg->volume_step   = 7;
    cfg->fps_mode      = 1;
    cfg->audio_preset  = 1;
    cfg->stick_mode    = STICK_DZ_20;
    cfg->swap_xo       = 1;
    cfg->swap_dpad     = 0;
    cfg->turbo_btn     = TURBO_BTN_CROSS;
    cfg->turbo_hz      = 2;
}
NexusConfig* nexus_config_get(void) { return &g_sim_cfg; }
const char* nexus_power_mode_name(int mode) {
    switch (mode) {
        case NEXUS_POWER_ECO:      return "ECO";
        case NEXUS_POWER_MEDIUM:   return "MED";
        case NEXUS_POWER_MAX:      return "HIGH";
        case NEXUS_POWER_FULL_MAX: return "SAFE+";
        case NEXUS_POWER_SMART:    return "SMART";
        default:                   return "333";
    }
}
const char* nexus_power_mode_desc(int mode) {
    switch (mode) {
        case NEXUS_POWER_ECO:      return "ECO 333/166 (Undervolt)";
        case NEXUS_POWER_MEDIUM:   return "MED 450/225 (Stock V)";
        case NEXUS_POWER_MAX:      return "HIGH 510/255 (Stock V)";
        case NEXUS_POWER_FULL_MAX: return "SAFE MAX 546/273 (Burn-In)";
        case NEXUS_POWER_SMART:    return "SMART AUTO (333-546 Dyn)";
        default:                   return "STOCK 333/166 (Default)";
    }
}

static u32 g_fb[512 * 272];

static void draw_fake_game_bg(void) {
    for (int y = 0; y < 272; y++) {
        for (int x = 0; x < 480; x++) {
            int r = 18 + (y * 28) / 272 + ((x ^ y) & 15);
            int g = 28 + (x * 40) / 480 + ((x + y) & 15);
            int b = 52 + ((272 - y) * 58) / 272;
            /* Subtle neon horizon grid */
            if (y > 160 && ((y % 18) == 0 || ((x + (y - 160) * 2) % 44) == 0)) {
                r += 24; g += 44; b += 64;
            }
            if (r > 255) r = 255;
            if (g > 255) g = 255;
            if (b > 255) b = 255;
            g_fb[y * 512 + x] = COLOR_RGBA(r, g, b, 255);
        }
    }
}

static void save_ppm(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n480 272\n255\n");
    for (int y = 0; y < 272; y++) {
        for (int x = 0; x < 480; x++) {
            u32 c = g_fb[y * 512 + x];
            u8 rgb[3] = { (u8)(c & 0xFF), (u8)((c >> 8) & 0xFF), (u8)((c >> 16) & 0xFF) };
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
}

int main(void) {
    nexus_config_init_defaults(&g_sim_cfg);
    hud_init();
    input_pro_init();
    input_pro_set_stick_mode(g_sim_cfg.stick_mode);
    input_pro_set_swap_xo(g_sim_cfg.swap_xo);
    input_pro_set_turbo_btn(g_sim_cfg.turbo_btn);
    input_pro_set_turbo_hz(g_sim_cfg.turbo_hz);
    nexus_menu_init();

    /* Simulate realistic 60 FPS with occasional dips for frametime sparkline */
    for (int i = 0; i < 64; i++) {
        u64 dt = 16666ULL;
        if (i == 22 || i == 23) dt = 26500ULL;
        if (i == 44) dt = 34000ULL;
        if (i == 52) dt = 21000ULL;
        g_sim_us += dt;
        hud_notify_vblank();
        hud_update();
    }
    input_pro_sample_menu_stick(192, 86);

    renderer_set_framebuffer(g_fb, 512, PSP_DISPLAY_PIXEL_FORMAT_8888);

    /* 1. Gameplay HUD (PRO + GRAPH) + Volume Toast */
    draw_fake_game_bg();
    hud_set_mode(HUD_MODE_GRAPH);
    hud_trigger_toast(HUD_TOAST_VOLUME, 7, 10);
    hud_prepare_frame(0);
    hud_render_frame(0);
    hud_render_toast(0, 0);
    save_ppm("tools/preview_hud_graph.ppm");

    /* 2. Tab 0: PERF (CYBER CYAN) */
    g_sim_cfg.ui_theme = 0;
    nexus_menu_set_tab(NEXUS_TAB_MAIN);
    draw_fake_game_bg();
    dashboard_prepare(0);
    dashboard_render(0);
    save_ppm("tools/preview_tab0_perf.ppm");

    /* 3. Tab 1: DISPLAY (PS5 MIDNIGHT) */
    g_sim_cfg.ui_theme = 1;
    nexus_menu_set_tab(NEXUS_TAB_FPS);
    draw_fake_game_bg();
    dashboard_prepare(0);
    dashboard_render(0);
    save_ppm("tools/preview_tab1_display.ppm");

    /* 4. Tab 2: AUDIO (CRIMSON PRO) */
    g_sim_cfg.ui_theme = 2;
    nexus_menu_set_tab(NEXUS_TAB_GFX);
    draw_fake_game_bg();
    dashboard_prepare(0);
    dashboard_render(0);
    save_ppm("tools/preview_tab2_audio.ppm");

    /* 5. Tab 3: INPUT + STICK RADAR (EMERALD) */
    g_sim_cfg.ui_theme = 3;
    nexus_menu_set_tab(NEXUS_TAB_AUDIO);
    draw_fake_game_bg();
    dashboard_prepare(0);
    dashboard_render(0);
    save_ppm("tools/preview_tab3_input.ppm");

    /* 6. Tab 4: SYSTEM in Russian (CYBER CYAN) */
    g_sim_cfg.ui_theme = 0;
    g_sim_cfg.lang = 1;
    nexus_menu_set_tab(NEXUS_TAB_MISC);
    draw_fake_game_bg();
    dashboard_prepare(0);
    dashboard_render(0);
    save_ppm("tools/preview_tab4_system.ppm");

    printf("Rendered all 6 previews successfully!\n");
    return 0;
}
