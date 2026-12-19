/* Host UI test. A call to an unrelated device is a test failure. */
#include <stdlib.h>
#include <pspkernel.h>
#include "oc_driver.h"
#include "plugins/shaders/shaders.h"
#include "plugins/gallery/gallery_pro.h"
#include "plugins/save_manager/save_manager.h"
#include "plugins/osd_pro/osd_pro.h"
#include "plugins/screenshot/screenshot_pro.h"

uint64_t nexus_sim_time_us(void) { return 1000000; }
int gallery_is_open(void) { return 0; }
void gallery_open(void) { abort(); }
void gallery_render(void) { abort(); }
void gallery_close(void) { abort(); }
void gallery_next(void) { abort(); }
void gallery_prev(void) { abort(); }
void gallery_delete_current(void) { abort(); }
int save_manager_backup_count(void) { return 0; }
int save_manager_restore_last(void) { abort(); }
void save_manager_set_enabled(int on) { (void)on; abort(); }
void osd_pro_set_mode(int mode) { (void)mode; abort(); }
void osd_pro_step_volume30(int delta) { (void)delta; abort(); }
void screenshot_pro_request(void) { abort(); }
const char *shaders_get_aa_name(AaMode aa) { if (aa!=AA_OFF) abort(); return "OFF"; }
int oc_driver_is_hw_supported(void) {abort();}
void oc_driver_set_eco_undervolt(int on) {(void)on;abort();}
OcStatus oc_driver_set_vcore(int v) {(void)v;abort();}
OcStatus oc_driver_get_status(OcDriverStatus *s) {(void)s;abort();}
OcStatus oc_driver_restore_stock(void) {abort();}
OcStatus oc_driver_set_clocks(uint32_t a,uint32_t b,uint32_t c) {(void)a;(void)b;(void)c;abort();}
