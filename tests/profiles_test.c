#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src/core/profiles.c"
#include "../src/core/config.c"

static unsigned char disk[2048];
static unsigned used;
static uint64_t received_mask;
static const char *device = "ms0:";
const char *nexus_storage(void) { return device; }
int sceIoOpen(const char *p,int f,int m) {
    (void)m;
    assert(!strncmp(p,device,4));
    if (strstr(p,"allinone")) return -1;
    if (f&PSP_O_TRUNC) used=0;
    return 1;
}
int sceIoRead(int fd,void *out,unsigned size) {
    assert(fd==1);
    if(size>used) size=used;
    memcpy(out,disk,size);
    return (int)size;
}
int sceIoWrite(int fd,const void *in,unsigned size) {
    assert(fd==1 && size<sizeof(disk));
    memcpy(disk,in,size);
    used=size;
    return (int)size;
}
int sceIoClose(int fd) { assert(fd==1);return 0; }
int sceKernelCpuSuspendIntr(void) { return 0; }
void sceKernelCpuResumeIntr(int state) { assert(!state); }
int oc_driver_is_hw_supported(void) {return 0;}
void oc_driver_set_eco_undervolt(int on) {(void)on;}
OcStatus oc_driver_set_vcore(int v) {(void)v; return OC_OK;}
void oc_driver_set_skip_mask(uint64_t mask) { received_mask=mask; }
OcStatus oc_driver_set_grid(unsigned n) { (void)n;return OC_OK; }
OcStatus oc_driver_restore_stock(void) {return OC_OK;}
OcStatus oc_driver_set_clocks(uint32_t a,uint32_t b,uint32_t c) {(void)a;(void)b;(void)c;return OC_OK;}
OcStatus oc_driver_get_status(OcDriverStatus *s) {s->psp_model=8;return OC_OK;}
int main(void) {
    /* Current loader consumes a v2 binary passport rather than a TSV grid. */
    CalPassportV2Disk cal={.magic=PASSPORT_V2_MAGIC,.version=2,.bad_mask=1ULL<<11};
    cal.checksum=cal.magic^(uint32_t)cal.bad_mask;
    sceIoWrite(1,&cal,sizeof(cal));
    profiles_load();
    assert(profiles_table_ready() && received_mask==(1ULL<<11));
    received_mask=0;
    used--;
    profiles_load();
    assert(!received_mask);
    used++; disk[0]^=1;
    profiles_load();
    assert(!received_mask);

    NexusConfig *cfg=nexus_config_get();
    for (int d=0; d<2; ++d) {
        device=d ? "ef0:" : "ms0:";
        for (int lang=0; lang<3; lang++) {
            nexus_config_init_defaults(cfg);
            cfg->lang=lang;
            assert(nexus_config_save(cfg)==0);
            cfg->lang=99;
            assert(!nexus_config_load(cfg) && cfg->lang==lang);
        }
        const char *bad="lang = 99999999999999999999999\r\n";
        sceIoWrite(1,bad,(unsigned)strlen(bad));
        assert(!nexus_config_load(cfg) && !cfg->lang);
        used=0;
        cfg->fps_mode=3; cfg->fps_cap=FPS_CAP_45; cfg->swap_xo=1;
        assert(game_profiles_save("ULJM05681"));
        nexus_config_init_defaults(cfg);
        assert(game_profiles_apply("ULJM05681"));
        assert(cfg->fps_mode==3 && cfg->fps_cap==FPS_CAP_45 && cfg->swap_xo);
        assert(!game_profiles_apply("ULJM09999"));
    }
    for(unsigned current=55;current<=92;current++) {
        assert(oc_next_pll_num(current,92,55,~0ULL)==92);
        assert(oc_next_pll_num(current,55,55,~0ULL)==55);
    }
    assert(oc_next_pll_num(65,70,55,1ULL<<11)==67);
    assert(oc_next_pll_num(67,60,55,1ULL<<11)==65);
    assert(oc_next_pll_num(65,66,55,~0ULL)==66);
    assert(oc_next_pll_num(56,54,55,~0ULL)==55);
    return 0;
}
