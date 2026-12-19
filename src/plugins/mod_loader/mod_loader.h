#pragma once
#define MODLOADER_MAX 24
#define MODLOADER_NAME_LEN 28
#define MODLOADER_DIR "ms0:/seplugins/nexus_mods"

/* Worker only. Scans preserve live module UIDs, including removed files. */
void mod_loader_autoload(void);
void mod_loader_scan(void);
int mod_loader_count(void);
const char *mod_loader_name(int i);
const char *mod_loader_path(int i);
int mod_loader_loaded(int i);
int mod_loader_uid(int i);
void mod_loader_trim(int leaving_vsh);
const char *mod_loader_restriction(int i);
const char *mod_loader_desc(int i, int lang);
const char *mod_loader_title(int i, int lang);
int mod_loader_toggle(int i);
int mod_loader_toggle_live(int i);
int mod_loader_autoload_enabled(int i);
int mod_loader_toggle_autoload(int i);
int mod_loader_unload_all(void);
void mod_loader_request_scan(void);
int mod_loader_request_toggle(int i);
int mod_loader_consume_toggle(int *out_idx);
int mod_loader_request_autoload_toggle(int i);
int mod_loader_consume_autoload_toggle(int *out_idx);
int mod_loader_consume_scan(void);
