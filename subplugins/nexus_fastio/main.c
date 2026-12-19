#include "../client.h"
#include <pspsysmem_kernel.h>
#include "cache.h"

static FastCache *cache;
static unsigned char *data;
static int block=-1, lock=-1, partition;
static unsigned user_limit=0x0a000000u;
static volatile unsigned enabled=1, window=PAGE_BYTES;

/* Serialize metadata and shadow I/O. The core drains all callbacks before
 * stopping this PRX, including any threads waiting on this semaphore. */
static void closed(int fd) {
    if (sceKernelWaitSema(lock,1,NULL)<0) return;
    forget(cache,fd);
    sceKernelSignalSema(lock,1);
}

static void opened(const char *path,int flags,int fd,int redirected) {
    if (fd<0 || redirected || flags!=PSP_O_RDONLY || !file_unit(path)) return;
    if (sceKernelWaitSema(lock,1,NULL)<0) return;
    remember(cache,fd,path);
    sceKernelSignalSema(lock,1);
}

static int cached(int fd,void *dst,unsigned size,int *result) {
    FastFile *f=find_file(cache,fd);
    unsigned ahead=window;
    if (!f || !valid_request((uintptr_t)dst,user_limit,f->unit,size,ahead)) return 0;
    SceOff current=sceIoLseek(fd,0,PSP_SEEK_CUR);
    if (current<0 || current>0x7fffffffu) return 0;
    unsigned pos=(unsigned)current;
    int hit;
    unsigned slot=choose_page(cache,fd,pos,size,&hit);
    unsigned char *src=data+slot*PAGE_BYTES;
    FastPage *p=&cache->pages[slot];
    if (!hit) {
        ++cache->misses;
        /* Never move the game's cursor by a speculative read. A temporary
         * descriptor is also safe on drivers which reject larger transfers. */
        int shadow=sceIoOpen(f->path,PSP_O_RDONLY,0);
        if (shadow<0) return 0;
        int got=-1;
        p->length=0;
        if (!pos || sceIoLseek(shadow,current,PSP_SEEK_SET)==current)
            got=sceIoRead(shadow,src,ahead/f->unit);
        sceIoClose(shadow);
        if (got<=0 || (unsigned)got>ahead/f->unit) return 0;
        *p=(FastPage){pos,(unsigned)got,MAX_PAGES,fd};
        if ((unsigned)got<size) { touch(cache,slot); return 0; }
    } else ++cache->hits;
    touch(cache,slot);
    /* If another thread sought while the shadow was filling, leave the
     * request to the native driver at the new position. */
    if (sceIoLseek(fd,0,PSP_SEEK_CUR)!=current ||
        sceIoLseek(fd,current+size,PSP_SEEK_SET)!=current+size) return 0;
    memcpy(dst,src+(pos-p->base)*f->unit,size*f->unit);
    *result=(int)size;
    return 1;
}

static int read_cached(int fd,void *dst,unsigned size,int *result) {
    if (!enabled || !size || size>window || sceKernelWaitSema(lock,1,NULL)<0) return 0;
    int handled=cached(fd,dst,size,result);
    sceKernelSignalSema(lock,1);
    return handled;
}

static void release(void) {
    if (lock>=0) sceKernelDeleteSema(lock);
    if (block>=0) sceKernelFreePartitionMemory(block);
    lock=block=-1;
    cache=NULL;
}
static int plugin_stop(void) {
    if (nx_set_io(NULL)<0) return -1;
    release();
    return 0;
}
static int plugin_start(void) {
    if (nx_hw.ram_mb<64 || nx_hw.model==1) {
        nx_toast("Fast IO",NX_TEXT(nx_hw.lang,"OFF: 64 MB required","Выкл. Нужны 64 МБ","64 MB がひつよう"),0xff0099ffu);
        return -1;
    }
    PspSysmemPartitionInfo part={.size=sizeof(part)};
    if (sceKernelQueryMemoryPartitionInfo(2,&part)>=0 && part.startaddr==0x08800000u &&
        part.memsize<=0x03800000u) user_limit=part.startaddr+part.memsize;
    for (unsigned count=MAX_PAGES; count>=4 && !cache; count/=2) {
        unsigned bytes=count*PAGE_BYTES+sizeof(FastCache)+64u;
        for (int p=8; p<=9; ++p) {
            block=sceKernelAllocPartitionMemory(p,"NxFastIO",PSP_SMEM_Low,bytes,NULL);
            if (block<0) continue;
            cache=sceKernelGetBlockHeadAddr(block);
            if (!cache) { release(); continue; }
            memset(cache,0,sizeof(*cache));
            cache->count=count;
            data=(unsigned char *)(((uintptr_t)(cache+1)+63u)&~63u);
            partition=p;
            break;
        }
    }
    if (!cache) { nx_toast("Fast IO","No extra RAM (P8/P9)",0xff0099ffu); return -1; }
    lock=sceKernelCreateSema("NxFastIO",0,1,1,NULL);
    static const NexusIoCallbacks cb={.opened=opened,.closed=closed,.read=read_cached};
    if (lock<0 || nx_set_io(&cb)<0) { release(); return -1; }
    return 0;
}

static int panel_action(int row,int action,int lang,char *label,unsigned label_size,char *value,unsigned value_size) {
    const char *name;
    if (row==0) {
        name=NX_TEXT(lang,"Read cache","Кэш чтения","よみこみ キャッシュ");
        if (action) enabled ^= 1u;
        snprintf(value,value_size,"%s",enabled ? "ON" : "OFF");
    } else if (row==1) {
        name=NX_TEXT(lang,"Read ahead","Упреждение","さきよみ");
        if (action==NX_PANEL_PREV) window=window==16384 ? PAGE_BYTES : window/2;
        else if (action) window=window==PAGE_BYTES ? 16384u : window*2;
        snprintf(value,value_size,"%u KiB",window>>10);
    } else if (row==2) {
        name=NX_TEXT(lang,"Extra RAM","Доп. память","メモリ");
        snprintf(value,value_size,"P%d / %u KiB",partition,cache->count*64u);
    } else if (row==3) {
        name=NX_TEXT(lang,"Hits / misses","Попадания / мимо","ヒット / ミス");
        snprintf(value,value_size,"%u / %u",cache->hits,cache->misses);
    } else return -1;
    snprintf(label,label_size,"%s",name);
    return 0;
}
NX_PLUGIN("NexusFastIO","Fast IO",4,NX_GAME)
