#include "../client.h"
#include <pspctrl.h>
#include "particles_fx.h"

static volatile int g_running   = 0;
static SceUID g_worker_thid     = -1;
static volatile int g_fx_mode   = WF_OFF;
static volatile int g_fx_prev   = WF_SAKURA;
static volatile int g_tier      = WF_LITE;

static void ambient_render_cb(void *topaddr, int bufferwidth, int pixelformat, int is_vsh, int overlay_open) {
    (void)is_vsh;
    if (!g_running || !topaddr || overlay_open) return;
    if (bufferwidth < 480 || bufferwidth > 1024 || (bufferwidth & (bufferwidth - 1)) != 0 ||
        (unsigned)pixelformat > 3u) return;
    int fx = g_fx_mode;
    int tier = g_tier;
    if (fx == WF_OFF) return;
    step_and_draw_particles(topaddr, bufferwidth, pixelformat, fx, tier);
}

static const char *fx_name(int fx, int ru, int jp) {
    switch (fx) {
        case WF_SAKURA:  return jp ? "さくら" : ru ? "Сакура" : "Sakura Wind";
        case WF_SNOW:    return jp ? "ゆきのけっしょう" : ru ? "Снежинки" : "Ice Crystals";
        case WF_CYBER:   return jp ? "サイバーあめ" : ru ? "Кибер-дождь" : "Cyber Neon";
        case WF_FIREFLY: return jp ? "ほたる" : ru ? "Светлячки" : "Firefly Bokeh";
        case WF_PRISM:   return jp ? "ほしぞら" : ru ? "Звезды/Блики" : "Starlight Prism";
        default:         return ru ? "Выкл" : "OFF";
    }
}

static const char *tier_name(int t, int ru) {
    switch (t) {
        case WF_LITE:   return ru ? "LITE (Эко)" : "LITE (Eco)";
        case WF_MEDIUM: return "MEDIUM";
        default:        return ru ? "ULTRA (Топ)" : "ULTRA";
    }
}

static void show_toast(void) {
    (void)nx_refresh();
    int ru = (nx_hw.lang == 1), jp = (nx_hw.lang == 2);
    char sub[48];
    if (g_fx_mode == WF_OFF) {
        snprintf(sub, sizeof(sub), "%s", ru ? "Эффекты выключены" : "Effects OFF");
    } else {
        snprintf(sub, sizeof(sub), "%s [%s]", fx_name(g_fx_mode, ru, jp), tier_name(g_tier, ru));
    }
    nx_toast("AMBIENT FX", sub, 0xFFFF88FFu);
}

static int panel_action(int row, int action, int lang, char *label, unsigned label_size,
                        char *value, unsigned value_size) {
    if (!g_running || !label || !value || !label_size || !value_size) return -1;
    int delta = action == NX_PANEL_PREV ? -1 : 1;
    int ru = lang == 1, jp = lang == 2;
    const char *name;

    if (row == 0) {
        name = jp ? "うごき・もよう" : ru ? "Эффект экрана" : "Screen FX";
        if (action != NX_PANEL_READ) {
            int next = (g_fx_mode + WF_FX_COUNT + delta) % WF_FX_COUNT;
            g_fx_mode = next;
            if (next != WF_OFF) g_fx_prev = next;
        }
        snprintf(value, value_size, "%s", fx_name(g_fx_mode, ru, jp));
    } else if (row == 1) {
        name = jp ? "ひんしつ" : ru ? "Детализация" : "Quality Tier";
        if (action != NX_PANEL_READ) {
            g_tier = (g_tier + WF_TIER_COUNT + delta) % WF_TIER_COUNT;
        }
        snprintf(value, value_size, "%s", tier_name(g_tier, ru));
    } else if (row == 2) {
        name = jp ? "かべがみ" : ru ? "Обои XMB" : "XMB Walls";
        if (action == NX_PANEL_APPLY) {
            nx_toast("XMB WALLPAPERS",
                     ru ? "Фото > Nexus_Walls -> [Треуг] Обои" : "Photo > Nexus_Walls -> [Triangle]",
                     0xFF00E0FFu);
        }
        snprintf(value, value_size, "%s",
                 jp ? "Photo>Nexus_Walls" : ru ? "Фото>Nexus_Walls [TRI]" : "Photo>Nexus_Walls");
    } else {
        return -1;
    }

    snprintf(label, label_size, "%s", name);
    return 0;
}

static int ambient_worker(SceSize args, void *argp) {
    (void)args; (void)argp;
    u32 prev_btn = 0;
    while (g_running) {
        SceCtrlData pad;
        memset(&pad, 0, sizeof(pad));
        u32 k1 = pspSdkSetK1(0);
        int rc = sceCtrlPeekBufferPositive(&pad, 1);
        pspSdkSetK1(k1);

        if (rc > 0 && !nx_paused()) {
            u32 cur = pad.Buttons;
            u32 pressed = cur & ~prev_btn;
            prev_btn = cur;

            if ((cur & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) == (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER)) {
                if (pressed & PSP_CTRL_LEFT) {
                    int next = (g_fx_mode + 1) % WF_FX_COUNT;
                    g_fx_mode = next;
                    if (next != WF_OFF) g_fx_prev = next;
                    show_toast();
                } else if (pressed & PSP_CTRL_RIGHT) {
                    g_tier = (g_tier + 1) % WF_TIER_COUNT;
                    if (g_fx_mode == WF_OFF) g_fx_mode = g_fx_prev ? g_fx_prev : WF_SAKURA;
                    show_toast();
                } else if (pressed & PSP_CTRL_DOWN) {
                    g_fx_mode = (g_fx_mode == WF_OFF) ? (g_fx_prev ? g_fx_prev : WF_SAKURA) : WF_OFF;
                    show_toast();
                }
            }
        }
        sceKernelDelayThread(33333);
    }
    return 0;
}

static int plugin_start(void) {
    g_running = 1;
    if (nx_set_render(ambient_render_cb) < 0) {
        g_running = 0;
        return -1;
    }
    g_worker_thid = sceKernelCreateThread("ambientfx_th", ambient_worker, 0x34, 0x2000, 0, NULL);
    if (g_worker_thid < 0) {
        g_running = 0;
        nx_set_render(NULL);
        return g_worker_thid;
    }
    int rc = sceKernelStartThread(g_worker_thid, 0, NULL);
    if (rc < 0) {
        sceKernelDeleteThread(g_worker_thid);
        g_worker_thid = -1;
        g_running = 0;
        nx_set_render(NULL);
        return rc;
    }
    if (nx_is_vsh()) show_toast();
    return 0;
}

static int plugin_stop(void) {
    g_running = 0;
    if (nx_set_render(NULL) < 0 && !nx_rebooting) return -1;
    if (nx_stop_thread(&g_worker_thid) < 0 && !nx_rebooting) return -1;
    return 0;
}

NX_PLUGIN("NexusAmbientFX", "AmbientFX", 3, NX_BOTH)
