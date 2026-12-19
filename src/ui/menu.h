#ifndef NEXUS_MENU_H
#define NEXUS_MENU_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NEXUS_TAB_MAIN = 0,   /* PERF: OC/Power, FPS Unlock/Cap, Guard */
    NEXUS_TAB_FPS,        /* DISPLAY: Brightness 11, Shaders, HUD, OSD, Theme */
    NEXUS_TAB_GFX,        /* AUDIO: Audio 3D DSP, Volume 30 */
    NEXUS_TAB_AUDIO,      /* INPUT: Anti-Drift, Swap X/O, Swap D-Pad */
    NEXUS_TAB_GRAPHS,     /* GRAPHS: Live & Daily Persistent Analytics */
    NEXUS_TAB_MODULES,    /* MODULES: Toggleable Sub-Plugins (9 modules) */
    NEXUS_TAB_MISC,       /* SYSTEM: Language, Save, Screenshot, Hot Reload, Reset */
    NEXUS_TAB_COUNT
} NexusTab;

typedef struct {
    NexusTab current_tab;
    bool     is_open;
} NexusMenuState;

void nexus_menu_init(void);
void nexus_menu_cleanup(void);

void nexus_menu_open(void);
void nexus_menu_close(void);
void nexus_menu_toggle(void);
bool nexus_menu_is_open(void);

void     nexus_menu_set_tab(NexusTab tab);
NexusTab nexus_menu_get_tab(void);
int      nexus_menu_open_panel(const char *mod_name);

void nexus_menu_handle_input(uint32_t pressed, uint32_t held);
void nexus_menu_mark_dirty(void);
int  nexus_menu_consume_dirty(void);
void dashboard_prepare(int slot);
void dashboard_render(int slot);

NexusMenuState* nexus_menu_get_state(void);

#ifdef __cplusplus
}
#endif

#endif /* NEXUS_MENU_H */
