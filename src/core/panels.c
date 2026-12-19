#include "bridge_internal.h"
#include "hot_reload.h"
#include "mod_loader.h"
#include <pspkernel.h>
#include <string.h>

/* No retained descriptor/string pointer into an external module. The writer
 * closes the hook gate and drains all panel calls before unloading its text. */
typedef struct {
    int owner;
    unsigned rows;
    NexusPanelFn fn;
    char title[48];
} PanelEntry;
static PanelEntry panels[MODLOADER_MAX];

static PanelEntry *lookup(int owner) {
    for (unsigned i=0; i<MODLOADER_MAX; i++)
        if (panels[i].fn && panels[i].owner == owner) return &panels[i];
    return NULL;
}

int nexus_panel_set(int owner, const NexusPanel *panel) {
    if (owner < 0) return -1;
    PanelEntry entry = {0};
    if (panel) {
        if (panel->size < sizeof(*panel) || !panel->callback || !panel->title ||
            !*panel->title || !panel->rows || panel->rows > NX_PANEL_ROWS) return -1;
        entry.owner = owner;
        entry.rows = panel->rows;
        entry.fn = panel->callback;
        unsigned n=0;
        while (panel->title[n]) {
            if (n >= sizeof(entry.title)-1) return -1;
            entry.title[n] = panel->title[n];
            ++n;
        }
    }
    int irq = sceKernelCpuSuspendIntr();
    PanelEntry *slot = lookup(owner);
    if (panel && !slot) {
        for (unsigned i=0; i<MODLOADER_MAX; i++)
            if (!panels[i].fn) { slot = &panels[i]; break; }
    }
    if (slot) *slot = entry;
    sceKernelCpuResumeIntr(irq);
    return slot || !panel ? 0 : -2;
}

int nexus_panel_rows(int owner, char *title, unsigned capacity) {
    if (!hot_reload_enter()) return 0;
    int irq = sceKernelCpuSuspendIntr();
    PanelEntry *slot = lookup(owner);
    int rows = slot ? (int)slot->rows : 0;
    if (title && capacity) {
        unsigned n=0;
        while (slot && n+1<capacity && slot->title[n]) {
            title[n]=slot->title[n];
            ++n;
        }
        title[n]=0;
    }
    sceKernelCpuResumeIntr(irq);
    hot_reload_leave();
    return rows;
}

int nexus_panel_call(int owner, int row, int action, int lang, char label[64], char value[64]) {
    if (!label || !value) return -1;
    label[0]=value[0]=0;
    if (row < 0 || row >= NX_PANEL_ROWS) return -1;
    if (action < NX_PANEL_PREV || action > NX_PANEL_APPLY || !hot_reload_enter()) return -1;
    int irq = sceKernelCpuSuspendIntr();
    PanelEntry *slot = lookup(owner);
    NexusPanelFn fn = slot && (unsigned)row < slot->rows ? slot->fn : NULL;
    sceKernelCpuResumeIntr(irq);
    int rc = fn ? fn(row,action,lang,label,64,value,64) : -1;
    label[63]=value[63]=0;
    hot_reload_leave();
    return rc;
}
