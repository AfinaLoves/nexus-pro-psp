#include "../client.h"
#include <pspge.h>
#include "redirect.h"

typedef int (*Enqueue)(const void *, void *, int, PspGeListArgs *);
typedef int (*ListSync)(int, int);
static Enqueue enqueue;
static ListSync sync_list;
static int list_id = -1, block = -1;
static unsigned *commands;
static char root[64];
static volatile unsigned enabled = 1, auto_flush = 1, pending, replaced, flushes;
static int tracked[16];
static unsigned ntracked;

static int redirect(const char *path,int flags,char *out,unsigned capacity) {
    return enabled && flags == PSP_O_RDONLY && tex_redirect(path,root,out,capacity);
}

static void closed(int fd) {
    int irq = sceKernelCpuSuspendIntr();
    if (fd < 0) ntracked = 0;
    for (unsigned i=0; i<ntracked; ++i) {
        if (tracked[i] == fd) { tracked[i] = tracked[--ntracked]; break; }
    }
    sceKernelCpuResumeIntr(irq);
}

static void opened(const char *requested,int flags,int fd,int redirected) {
    (void)requested; (void)flags;
    closed(fd);
    if (!redirected || fd < 0) return;
    int irq = sceKernelCpuSuspendIntr();
    if (ntracked < sizeof(tracked)/sizeof(*tracked)) tracked[ntracked++] = fd;
    ++replaced;
    pending = 1;
    sceKernelCpuResumeIntr(irq);
}

static int read_asset(int fd,void *dst,unsigned size,int *result) {
    if (!auto_flush || !commands || !size) return 0;
    int irq = sceKernelCpuSuspendIntr();
    int found = 0;
    for (unsigned i=0; i<ntracked; ++i) if (tracked[i] == fd) { found = 1; break; }
    sceKernelCpuResumeIntr(irq);
    if (!found) return 0;
    *result = sceIoRead(fd,dst,size);
    if (*result > 0) pending = 1;
    return 1;
}

static int ge_idle(void) {
    if (list_id < 0) return 1;
    if (sync_list(list_id,1) != 0) return 0;
    list_id = -1;
    return 1;
}

static void present(void) {
    if (!commands || !pending || !auto_flush || !ge_idle()) return;
    pending = 0;
    list_id = enqueue(commands,NULL,-1,NULL);
    if (list_id < 0) pending = 1;
    else ++flushes;
}

static int plugin_stop(void) {
    if (!ge_idle()) return -1;
    if (nx_set_io(NULL) < 0) return -1;
    if (block >= 0) sceKernelFreePartitionMemory(block);
    commands = NULL;
    block = -1;
    return 0;
}

static int plugin_start(void) {
    const char *gid = nx_game_id();
    if (!tex_game_id(gid)) { nx_toast("Nexus TEX","Missing GAME_ID",0xff0099ffu); return -1; }
    char dir[48];
    snprintf(dir,sizeof(dir),"%s/seplugins/nexus_mods/tex",nx_hw.storage);
    sceIoMkdir(dir,0777);
    snprintf(root,sizeof(root),"%s/%.9s",dir,gid);
    sceIoMkdir(root,0777);
    size_t end = strlen(root);
    root[end] = '/'; root[end+1] = 0;

    enqueue = (Enqueue)nx_find("sceGE_Manager","sceGe_driver",0xAFE6C9EFu);
    if (!enqueue) enqueue = (Enqueue)nx_find("sceGE_Manager","sceGe_user",0xAB49E76Au);
    sync_list = (ListSync)nx_find("sceGE_Manager","sceGe_driver",0x4B9554EBu);
    if (!sync_list) sync_list = (ListSync)nx_find("sceGE_Manager","sceGe_user",0x03444EB4u);
    if (enqueue && sync_list && nx_hw.free_ram >= 65536) {
        block = sceKernelAllocPartitionMemory(2,"NxTexGE",PSP_SMEM_High,128,NULL);
        if (block >= 0) {
            uintptr_t a = (uintptr_t)sceKernelGetBlockHeadAddr(block);
            /* Standard games cannot DMA GE command lists from extra memory. */
            if (a >= 0x08800000u && a <= 0x09ffff80u) {
                commands = (unsigned *)((a + 63u) & ~63u);
                static const unsigned tex_flush[] = {0xcb000000u,0xcc000000u,0x0f000000u,0x0c000000u};
                memcpy(commands,tex_flush,sizeof(tex_flush));
                sceKernelDcacheWritebackRange(commands,64);
            } else {
                sceKernelFreePartitionMemory(block);
                block = -1;
            }
        }
    }
    static const NexusIoCallbacks cb = { .redirect=redirect, .opened=opened,
        .read=read_asset, .closed=closed, .present=present };
    if (nx_set_io(&cb) < 0) {
        if (block >= 0) sceKernelFreePartitionMemory(block);
        commands = NULL;
        block = -1;
        return -1;
    }
    if (!commands) nx_toast("Nexus TEX","GE flush unavailable",0xff0099ffu);
    return 0;
}

static int panel_action(int row,int action,int lang,char *label,unsigned label_size,char *value,unsigned value_size) {
    const char *name;
    if (row == 0) {
        name=NX_TEXT(lang,"Redirect","Подмена","おきかえ");
        if (action) enabled ^= 1u;
        snprintf(value,value_size,"%s",enabled ? "ON" : "OFF");
    } else if (row == 1) {
        name = "GAME_ID";
        snprintf(value,value_size,"%s",nx_game_id());
    } else if (row == 2) {
        name=NX_TEXT(lang,"Redirected opens","Открыто замен","おきかえ かいすう");
        snprintf(value,value_size,"%u",replaced);
    } else if (row == 3) {
        name=NX_TEXT(lang,"GE tex flush","Сброс кэша GE","GE キャッシュ");
        if (action && commands) { auto_flush ^= 1u; pending = 1; }
        if (!commands) snprintf(value,value_size,"N/A");
        else snprintf(value,value_size,"%s (%u)",auto_flush ? "ON" : "OFF",flushes);
    } else return -1;
    snprintf(label,label_size,"%s",name);
    return 0;
}
NX_PLUGIN("NexusTex", "Texture redirect", 4, NX_GAME)
