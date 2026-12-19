#ifndef NEXUS_BRIDGE_INTERNAL_H
#define NEXUS_BRIDGE_INTERNAL_H
#include "nexus_bridge.h"
unsigned nexus_toast_count(void);
void nexus_ext_forget_module(int modid);
int nexus_panel_set(int owner, const NexusPanel *panel);
int nexus_panel_rows(int modid, char *title, unsigned capacity);
int nexus_panel_call(int modid, int row, int action, int lang,
                     char label[64], char value[64]);
const char *nexus_storage(void);
#endif


