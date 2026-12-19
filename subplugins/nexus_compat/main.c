#include "../client.h"
#include "compat.h"
#include <pspiofilemgr.h>
#include <stdio.h>
static int result;
static char game[10];

static int read_at(int fd, unsigned off, void *buf, unsigned n) {
    if (sceIoLseek32(fd,(int)off,PSP_SEEK_SET)!=(int)off) return -1;
    return sceIoRead(fd,buf,n);
}
static void lookup(void) {
    if (normalize_game(game,nx_game_id())<0) {
        game[0]=0;
        result=-2;
        return;
    }
    char path[80];
    snprintf(path,sizeof path,"%s/seplugins/nexus_mods/nexus_compat.db",nx_hw.storage);
    int fd=sceIoOpen(path,PSP_O_RDONLY,0);
    result=-1;
    if (fd>=0) {
        SceOff n=sceIoLseek(fd,0,PSP_SEEK_END);
        if (n>=8 && n<=655358) result=compat_lookup(fd,(unsigned)n,game,read_at);
        sceIoClose(fd);
    }
}
static const char *tip(int lang) {
    switch(result) {
        case 1:return NX_TEXT(lang,"Try native FPS","Штатный FPS","FPSをもとにもどす");
        case 2:return NX_TEXT(lang,"Try shaders OFF","Без шейдеров","シェーダーをオフ");
        case 3:return NX_TEXT(lang,"Try ISO over CSO","ISO вместо CSO","CSO より ISO");
        case -2:return "No GAME_ID";
        case -1:return "DB error";
        default:return NX_TEXT(lang,"No advice","Нет подсказки","ヒントなし");
    }
}
static int plugin_start(void) {
    lookup();
    if (result>0) nx_toast(game,tip(nx_hw.lang),0xffffdc50u);
    return 0;
}
static int plugin_stop(void) { return 0; }

static int panel_action(int row,int action,int lang,char *label,unsigned label_size,char *value,unsigned value_size) {
    if ((unsigned)row>=3) return -1;
    if (row==2 && action==NX_PANEL_APPLY) {
        nx_refresh();
        lookup();
        nx_toast(game[0]?game:"COMPAT",tip(lang),0xffffdc50u);
    }
    const char *name=row==0 ? "GAME_ID" : row==1 ? NX_TEXT(lang,"Suggestion","Совет","ヒント") :
                         NX_TEXT(lang,"Reload DB","Перечитать БД","DBよみこみ");
    snprintf(label,label_size,"%s",name);
    snprintf(value,value_size,"%s",row==0 ? (game[0]?game:"-") : row==1 ? tip(lang) : "[X]");
    return 0;
}
NX_PLUGIN("NexusCompat","Compat",3,NX_GAME)
