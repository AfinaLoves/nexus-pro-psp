#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <pspiofilemgr.h>
#include "bridge_internal.h"
#include "config.h"
#include "renderer.h"
#include "menu.h"
#include "hud.h"
#include "i18n/i18n.h"
#include "mod_loader.h"
#include "hot_reload.h"
#include "ram_budget.h"

static char disk[512],tmp[512],bak[512];
static int rename_fail;
static char *device_file(const char *p) {
    const char *path="ef0:/seplugins/nexus_mods.ini";
    assert(!strncmp(p,path,strlen(path)));
    if (!strcmp(p,path)) return disk;
    if (!strcmp(p+strlen(path),".tmp")) return tmp;
    assert(!strcmp(p+strlen(path),".bak"));
    return bak;
}
int sceIoRemove(const char *p) { *device_file(p)=0;return 0; }
int sceIoRename(const char *a,const char *b) {
    if (rename_fail && device_file(a)==tmp) return -1;
    assert(!*device_file(b));
    strcpy(device_file(b),device_file(a));
    return sceIoRemove(a);
}
static int write_fail,full,vsh=1,model=5;
int nexus_ext_is_vsh(void) {return vsh;}
unsigned nexus_toast_count(void) {return 0;}
int sceIoOpen(const char *p,int f,int mode) {
    (void)mode;
    char *file=device_file(p);
    if ((f&PSP_O_WRONLY) && write_fail) return -1;
    if (f&PSP_O_WRONLY) {assert(file==tmp);return 8;}
    return !file[0] ? -1 : file==disk ? 7 : 9;
}
int sceIoRead(int fd,void *out,unsigned n) {
    assert((fd==7 || fd==9) && n>=512); strcpy(out,fd==7 ? disk : bak); return (int)strlen(out);
}
int sceIoWrite(int fd,const void *in,unsigned n) {
    assert(fd==8 && n<sizeof(tmp)); memcpy(tmp,in,n); tmp[n]=0; return n;
}
int sceIoClose(int fd) {assert(fd>=7 && fd<=9);return 0;}
static int refs, closed, irq, uid, seq, low, fail_stop, actions;
static unsigned k1=1, largest=200*1024;
static SceModule module={42};
int sceKernelCpuSuspendIntr(void) { assert(!irq); irq=1; return 0; }
void sceKernelCpuResumeIntr(int state) { assert(irq && !state); irq=0; }
int hot_reload_enter(void) { if (closed) return 0; ++refs; return 1; }
void hot_reload_leave(void) { assert(refs>0); --refs; }
int hot_reload_begin(void) { assert(!closed && !refs); closed=1; return 0; }
void hot_reload_end(void) { assert(closed); closed=0; }
unsigned pspSdkSetK1(unsigned x) { unsigned old=k1;k1=x;return old; }
const char *nexus_storage(void) { return "ef0:"; }
int ram_budget_model(void) {return model;}
int ram_budget_low(void) {return low;}
void ram_budget_fail(int part) {assert(part==1);low=1;}
unsigned sceKernelPartitionMaxFreeMemSize(int part) {assert(part==1); return largest;}
SceModule *sceKernelFindModuleByName(const char *n) {
    return uid && !strcmp(n,"NexusAmbientFX") ? &module : NULL;
}
SceModule *sceKernelFindModuleByUID(int id) {return id==uid ? &module : NULL;}
int sceIoDopen(const char *path) {seq=0; return *path=='e'?1:2;}
int sceIoDclose(int fd) { (void)fd;return 0; }
int sceIoGetstat(const char *path,SceIoStat *st) {
    (void)st; if (strstr(path,".ini")) return *device_file(path)?0:-1;
    return !strcmp(path,"ef0:/seplugins/nexus_mods/ambient_fx.prx")?0:-1;
}
int sceIoDread(int fd,SceIoDirent *d) {
    if (full) {
        static const char *const names[]={"ambient_fx.prx","nexus_bgm.prx","nexus_cloud.prx",
            "nexus_xmb.prx","nexus_fastio.prx","nexus_tex.prx","nexus_net.prx","nexus_joy.prx",
            "nexus_state.prx","nexus_compat.prx","nexus_dev.prx"};
        if (seq>=11) return 0;
        strcpy(d->d_name,names[seq++]);return 1;
    }
    const char *names[]={"ambient_fx.PRX","test.txt","an_extremely_long_module_name_here.prx","other.prx"};
    if (seq>=(fd==1?3:4)) return 0;
    strcpy(d->d_name,names[seq++]);return 1;
}
static int reads, last_row, last_action;
static int command(int row,int action,int lang,char *label,unsigned n,char *value,unsigned m) {
    assert(!irq && refs && !closed && row>=0 && row<3 && lang==2);
    if (!action) ++reads;
    else { last_row=row; last_action=action; }
    if (action) ++actions;
    snprintf(label,n,"こうか");
    snprintf(value,m,"%d",action);
    return 0;
}
static NexusPanel panel={sizeof(NexusPanel),"Example",3,command};
int hot_reload_start(const char *path,int *id,int *stopped) {
    assert(closed && !refs && *id<0 && !*stopped && !uid);
    assert(strstr(path,full ? "ef0:/seplugins/nexus_mods/nexus_cloud.prx" :
                             "ef0:/seplugins/nexus_mods/ambient_fx.PRX"));
    uid=*id=42;
    return nexus_panel_set(uid,&panel);
}
int hot_reload_stop(int *id,int *stopped) {
    assert(closed && !refs && !*stopped && *id==uid);
    if (fail_stop) return -1;
    assert(!nexus_panel_set(*id,NULL)); *id=-1; uid=0;return 0;
}
static void press(unsigned button) { nexus_menu_handle_input(button,button); }
static void test_menu(void) {
    static uint32_t fb[512*272];
    renderer_set_framebuffer(fb,512,PSP_DISPLAY_PIXEL_FORMAT_8888);
    NexusConfig *cfg=nexus_config_get();
    nexus_config_init_defaults(cfg);
    hud_init();
    nexus_menu_init();
    press(0x100); /* L from PERF to SYS */
    assert(nexus_menu_get_tab()==NEXUS_TAB_MISC);
    for (int i=1;i<=3;i++) {
        press(0x20);
        assert(cfg->lang==i%3 && (int)i18n_get_language()==i%3);
        dashboard_prepare(0); dashboard_render(0);
    }
    press(0x80);
    assert(cfg->lang==2);
    press(0x100); /* enter MODS through the real shoulder-button path */
    assert(nexus_menu_get_tab()==NEXUS_TAB_MODULES && mod_loader_count()==2);
    for (int i=0;i<NEXUS_MOD_COUNT;i++) press(0x40);
    dashboard_prepare(0); dashboard_render(0);
    int before=reads;
    press(0x8000); /* SQUARE */
    dashboard_prepare(0); dashboard_render(0);
    assert(reads==before+3);
    press(0x40); press(0x20);
    assert(last_action==NX_PANEL_NEXT && last_row==1);
    press(0x4000);
    assert(last_action==NX_PANEL_APPLY && last_row==1);
    press(0x2000); /* O */
    dashboard_prepare(0); dashboard_render(0);
    assert(reads==before+3);
    for (int i=0;i<NEXUS_TAB_COUNT;i++) {
        press(0x200);
        dashboard_prepare(0); dashboard_render(0);
    }
    hud_shutdown();
}

int main(void) {
    _Static_assert(sizeof(NexusHwInfo)==32,"NexusBridge layout");
    mod_loader_autoload();
    mod_loader_scan();mod_loader_scan();
    assert(k1==1 && mod_loader_count()==2 && mod_loader_uid(0)==42);
    assert(!strcmp(mod_loader_path(1),"ms0:/seplugins/nexus_mods/other.prx"));
    char title[48],label[64],value[64];
    assert(nexus_panel_rows(42,title,sizeof(title))==3 && !strcmp(title,"Example"));
    for (int action=-1;action<=2;++action) {
        assert(!nexus_panel_call(42,1,action,2,label,value));
        assert(!strcmp(label,"こうか") && !refs);
    }
    assert(actions==3 && !strcmp(value,"2"));
    assert(nexus_panel_call(42,3,0,2,label,value)<0);
    hot_reload_begin();
    assert(nexus_panel_call(42,1,2,2,label,value)<0);
    hot_reload_end();
    test_menu();
    fail_stop=1;
    assert(!mod_loader_toggle(0) && mod_loader_loaded(0));
    fail_stop=0;
    assert(mod_loader_toggle(0) && !mod_loader_loaded(0));
    assert(!nexus_panel_rows(42,NULL,0));
    assert(strstr(disk,"ambient_fx=0") && strstr(disk,"nexus_bgm=0"));
    full=1;
    mod_loader_autoload();
    assert(mod_loader_count()==11 && !uid);
    assert(!mod_loader_toggle(5) && !strcmp(mod_loader_restriction(5),"GAME only"));
    assert(mod_loader_toggle(2)==1 && uid && strstr(disk,"nexus_cloud=1"));
    mod_loader_trim(1);
    assert(!uid && strstr(disk,"nexus_cloud=1"));
    vsh=0; model=1;
    mod_loader_autoload();
    assert(!uid && !mod_loader_toggle(2) && !mod_loader_toggle(4) && !mod_loader_toggle(8));
    assert(!strcmp(mod_loader_restriction(4),"64 MB required"));
    model=5;
    assert(!mod_loader_restriction(4));
    vsh=1;
    mod_loader_autoload();
    assert(mod_loader_uid(2)==42);
    rename_fail=1;
    assert(mod_loader_toggle(2)==2 && !uid && strstr(disk,"nexus_cloud=1") && !*tmp);
    rename_fail=0;
    mod_loader_autoload();
    assert(mod_loader_uid(2)==42);
    write_fail=1;
    assert(mod_loader_toggle(2)==2 && !uid);
    largest=100;
    assert(!mod_loader_toggle(0) && low && !closed);
    panel.rows=NX_PANEL_ROWS+1;
    assert(nexus_panel_set(3,&panel)<0);
    panel.rows=2;
    for (int i=0;i<MODLOADER_MAX;++i) assert(!nexus_panel_set(i+1,&panel));
    assert(nexus_panel_set(77,&panel)<0);
    assert(!nexus_panel_set(2,NULL) && !nexus_panel_set(77,&panel));
    assert(!refs && !irq);
    puts("NexusBridge, L/R, JP dashboard, SQUARE and X/O, Go scan, unload and allocation refusal PASS");
}
