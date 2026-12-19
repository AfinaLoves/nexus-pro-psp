#include "../client.h"
#include "browser.h"
#include <pspiofilemgr.h>
#include <stdio.h>
/* One entry and a four-line reader, including on 01g. No directory cache. */
static struct {
    char dir[256], name[256], lines[4][61];
    int device, category, index, folder, reading, armed;
    unsigned stamp, offset, next, history[8], depth, name_offset;
    SceOff size;
    ScePspDateTime modified;
} b;
static const char *const roots[]={"/","/PSP/GAME","/ISO"};

static void info(const char *s) { nx_toast("XMB",s,0xff50ccffu); }
static void browse(int target) {
    b.name[0]=0;
    b.armed=b.reading=b.name_offset=0;
    b.index=-1;
    int fd=sceIoDopen(b.dir);
    if (fd<0) { info("Cannot open folder"); return; }
    int index=0;
    for (;;) {
        SceIoDirent e;
        memset(&e,0,sizeof e);
        if (sceIoDread(fd,&e)<=0) break;
        e.d_name[sizeof(e.d_name)-1]=0;
        if (!valid_component(e.d_name)) continue;
        int dir=FIO_S_ISDIR(e.d_stat.st_mode);
        if (!dir && !FIO_S_ISREG(e.d_stat.st_mode)) continue;
        if (index==0 || target<0 || index==target) {
            snprintf(b.name,sizeof b.name,"%s",e.d_name);
            b.folder=dir;
            b.index=index;
            b.size=e.d_stat.st_size;
            b.modified=e.d_stat.sce_st_mtime;
        }
        if (index++==target) break;
    }
    sceIoDclose(fd);
}
static void category(void) {
    snprintf(b.dir,sizeof b.dir,"%s%s",b.device?"ef0:":"ms0:",roots[b.category]);
    browse(0);
}
static void up(void) {
    unsigned len=strlen(b.dir);
    while (len>5 && b.dir[--len]!='/') {}
    b.dir[len]=0;
    browse(0);
}
static int selected(char path[256]) {
    if (!*b.name || !valid_component(b.name)) return 0;
    int n=snprintf(path,256,"%s%s%s",b.dir,b.dir[5]?"/":"",b.name);
    if (n<0 || n>=256) { info("Path too long"); return 0; }
    SceIoStat st;
    if (sceIoGetstat(path,&st)<0 || (b.folder ? !FIO_S_ISDIR(st.st_mode) :
        (!FIO_S_ISREG(st.st_mode) || st.st_size!=b.size ||
         memcmp(&st.sce_st_mtime,&b.modified,sizeof b.modified)))) {
        info("File changed");
        browse(0);
        return 0;
    }
    return 1;
}

static void page(unsigned pos) {
    char path[256],chunk[256];
    if (!selected(path) || b.folder || !is_ini(b.name) || pos>=0x7fffff00u) return;
    int fd=sceIoOpen(path,PSP_O_RDONLY,0);
    if (fd<0) { info("Open failed"); return; }
    int count=sceIoLseek32(fd,(int)pos,PSP_SEEK_SET)==(int)pos ? sceIoRead(fd,chunk,sizeof chunk) : -1;
    sceIoClose(fd);
    if (count<=0) { info(count?"Read failed":"Empty INI"); return; }
    b.reading=1;
    b.offset=pos;
    unsigned n=0;
    for (int i=0;i<4;i++) n+=text_row(b.lines[i],chunk+n,(unsigned)count-n);
    b.next=pos+n;
}
static void open_entry(void) {
    if (b.folder) {
        char path[256];
        if (selected(path)) { snprintf(b.dir,sizeof b.dir,"%s",path); browse(0); }
    } else if (is_ini(b.name)) { b.depth=0; page(0); }
    else if (*b.name) info("Viewer: .ini only");
}
static void command(int row,int action) {
    int delta=action==NX_PANEL_PREV?-1:1;
    int apply=action==NX_PANEL_APPLY;
    unsigned now=sceKernelGetSystemTimeLow();
    if (row!=4 || b.reading) b.armed=0;
    if (b.reading) {
        if (row==5 && apply) b.reading=0;
        else if (delta>0 && b.next<b.size) {
            if (b.depth>=8) {
                for (int i=1;i<8;i++) b.history[i-1]=b.history[i];
                --b.depth;
            }
            b.history[b.depth++]=b.offset;
            page(b.next);
        } else if (delta<0) page(b.depth?b.history[--b.depth]:0);
    } else if (row==0) {
        if (apply && nx_hw.model==5) b.device=!b.device;
        else if (!apply) b.category=(b.category+3+delta)%3;
        category();
    } else if (row==1) {
        if (apply && *b.name) open_entry(); else browse(*b.name?b.index+delta:0);
    } else if (row==2 && *b.name) {
        char temp[61];
        if (delta<0) b.name_offset=0;
        else {
            b.name_offset+=text_row(temp,b.name+b.name_offset,strlen(b.name+b.name_offset));
            if (!b.name[b.name_offset]) b.name_offset=0;
        }
    } else if (row==3 && apply) up();
    else if (row==4 && *b.name && !b.folder) {
        if (action==NX_PANEL_NEXT) { b.armed=1; b.stamp=now; }
        else {
            int remove=apply && armed_now(b.armed,b.stamp,now);
            b.armed=0;
            char path[256];
            if (remove && selected(path)) {
                if (sceIoRemove(path)<0) info("Delete failed");
                else { info("File deleted"); browse(b.index); }
            }
        }
    } else if (row==5 && apply) nx_refresh();
}
static int panel_action(int row,int action,int lang,char *label,unsigned label_size,char *value,unsigned value_size) {
    if ((unsigned)row>=6) return -1;
    if (action!=NX_PANEL_READ) command(row,action);
    const char *name="",*v="";
    char buf[64];
    if (b.reading) {
        if (row<4) v=b.lines[row];
        else if (row==4) {
            name=NX_TEXT(lang,"Page < >","Страница < >","ページ < >");
            snprintf(buf,sizeof buf,"+%u %s",b.offset,b.next>=b.size?"EOF":"");
            v=buf;
        } else { name=NX_TEXT(lang,"Back","Назад","もどる"); v="[X]"; }
    } else if (row==0) {
        name=nx_hw.model==5?"< > / [X] ms/ef":"< >";
        snprintf(buf,sizeof buf,"%s%s",b.device?"ef0:":"ms0:",roots[b.category]);
        v=buf;
    } else if (row==1) {
        name=NX_TEXT(lang,"Item < > / Open X","Файл < > / Вход X","ファイル < > / X");
        if (*b.name) {
            snprintf(buf,sizeof buf,"#%d %s",b.index+1,b.folder?"DIR":is_ini(b.name)?"INI":"FILE");
            v=buf;
        } else v="--";
    } else if (row==2) {
        name=NX_TEXT(lang,"Name >","Имя >","なまえ >");
        text_row(buf,b.name+b.name_offset,strlen(b.name+b.name_offset)); v=buf;
    } else if (row==3) {
        name="[X] ..";
        unsigned n=strlen(b.dir);
        for (unsigned i=0;i<n;++i) if (b.dir[i]=='/') v=b.dir+i+1;
        if (!*v) v="/";
        text_row(buf,v,strlen(v)); v=buf;
    } else if (row==4) {
        name=NX_TEXT(lang,"Delete","Удалить","けす");
        v=!b.name[0]||b.folder?"--":armed_now(b.armed,b.stamp,sceKernelGetSystemTimeLow())?
            NX_TEXT(lang,"Confirm [X]","Точно? [X]","けす? [X]"):"Right -> X";
    } else {
        name=NX_TEXT(lang,"Free block [X]","Своб. блок [X]","あき RAM [X]");
        snprintf(buf,sizeof buf,"%02ug %uMB %uK%s",(unsigned)nx_hw.model,
                 (unsigned)nx_hw.ram_mb,(unsigned)(nx_hw.free_ram>>10),nx_hw.low_ram?" !":"");
        v=buf;
    }
    snprintf(label,label_size,"%s",name);
    snprintf(value,value_size,"%s",v);
    return 0;
}
static int plugin_start(void) {
    b.device=nx_hw.storage[0]=='e';
    b.category=1;
    category();
    return 0;
}
static int plugin_stop(void) { b.armed=0; return 0; }
NX_PLUGIN("NexusXmb","XMB",6,NX_VSH)
