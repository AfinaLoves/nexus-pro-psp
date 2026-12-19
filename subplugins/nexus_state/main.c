#include "../client.h"
#include <pspsysmem_kernel.h>
#include <pspthreadman_kernel.h>
#include <pspiofilemgr.h>
#include <pspsdk.h>
#include <stdio.h>
#include "lz4_block.h"

#define MAX_IDS 256
#define VRAM_START 0x04000000u
#define VRAM_SIZE 0x00200000u

/* Little-endian NXST v1. Thread records, user partition, then EDRAM.
 * Each section is a sequence of {raw_size, lz4_size, lz4_bytes[]}.
 * The raw section lengths determine block boundaries. No restore path. */
typedef struct {
    char magic[4];
    uint32_t version, header_size, model, time_us;
    char game[16];
    uint32_t user_start, user_size, video_start, video_size;
    uint32_t threads, thread_stride, contexts, block_size;
} NxHeader;
typedef struct {
    uint32_t uid, has_context;
    SceKernelThreadInfo info;
    struct SceThreadContext context;
} NxThread;
typedef struct {
    uint16_t hash[NX_HASH];
    unsigned char compressed[NX_BOUND], raw[NX_BLOCK];
    SceUID ids[MAX_IDS];
    NxThread threads[MAX_IDS];
} Work;
static unsigned last_size, last_threads, last_regs;
static int last_result;

typedef int (*ThreadInfoFn)(SceUID, SceKernelThreadKInfo *);

static int collect(Work *w, NxHeader *h) {
    ThreadInfoFn get = (ThreadInfoFn)nx_find("sceThreadManager", "ThreadManForKernel", 0x2D69D086);
    int count = 0;
    if (sceKernelGetThreadmanIdList(SCE_KERNEL_TMID_Thread, w->ids, MAX_IDS, &count) < 0 ||
        count <= 0 || count >= MAX_IDS) return -1;
    for (int i = 0; i < count; ++i) {
        NxThread *t = &w->threads[h->threads];
        memset(t, 0, sizeof(*t));
        t->info.size = sizeof(t->info);
        if (sceKernelReferThreadStatus(w->ids[i], &t->info) < 0) return -1;
        if (!(t->info.attr & PSP_THREAD_ATTR_USER) ||
            (t->info.status & (PSP_THREAD_STOPPED | PSP_THREAD_KILLED))) continue;
        if (!(t->info.status & PSP_THREAD_SUSPEND)) return -1;
        t->uid = w->ids[i];
        ++h->threads;
        if (!get) continue;
        SceKernelThreadKInfo ki = { .size = sizeof(ki) };
        if (get(w->ids[i], &ki) < 0 || ki.size != sizeof(ki) ||
            ki.entry != t->info.entry || ki.stack != t->info.stack) continue;
        uintptr_t pc = (uintptr_t)ki.thContext;
        if ((pc & 3u) || pc < 0x88000000u ||
            pc > 0x88800000u - sizeof(t->context)) continue;
        /* Never serialize a thread's kernel/syscall register frame. */
        pc = ki.thContext->EPC & ~0x40000000u;
        if (pc < h->user_start || pc - h->user_start >= h->user_size) continue;
        memcpy(&t->context, ki.thContext, sizeof(t->context));
        t->has_context = 1;
        ++h->contexts;
    }
    return h->threads ? 0 : -1;
}

static int write_all(int fd, const void *buf, unsigned n) {
    const unsigned char *src = buf;
    while (n) {
        int got = sceIoWrite(fd, src, n);
        if (got <= 0 || (unsigned)got > n) return -1;
        n -= (unsigned)got;
        src += got;
    }
    return 0;
}
static int section(int fd, Work *w, const void *addr, unsigned n) {
    const unsigned char *src = addr;
    while (n) {
        unsigned raw = n < NX_BLOCK ? n : NX_BLOCK;
        memcpy(w->raw, src, raw);
        uint32_t lengths[] = {raw, nx_lz4(w->raw, raw, w->compressed, w->hash)};
        if (!lengths[1] || lengths[1] > NX_BOUND || write_all(fd, lengths, sizeof(lengths)) ||
            write_all(fd, w->compressed, lengths[1])) return -1;
        src += raw;
        n -= raw;
    }
    return 0;
}

static int capture(Work *w) {
    const char *game = nx_game_id();
    if (!game || strlen(game) != 9) return -2;
    for (unsigned i = 0; i < 9; ++i)
        if (!(game[i] >= 'A' && game[i] <= 'Z') &&
            !(game[i] >= '0' && game[i] <= '9')) return -2;
    PspSysmemPartitionInfo part = { .size = sizeof(part) };
    if (sceKernelQueryMemoryPartitionInfo(2, &part) < 0) return -3;
    unsigned start = part.startaddr & 0x1fffffffu;
    if (start < 0x08800000u || start >= 0x0c000000u || !part.memsize ||
        part.memsize > 0x0c000000u - start) return -3;
    NxHeader h = { .magic = {'N','X','S','T'}, .version = 1, .header_size = sizeof(h),
        .model = nx_hw.model, .time_us = sceKernelGetSystemTimeLow(),
        .user_start = start, .user_size = part.memsize,
        .video_start = VRAM_START, .video_size = VRAM_SIZE,
        .thread_stride = sizeof(NxThread), .block_size = NX_BLOCK };
    memcpy(h.game, game, 9);
    if (collect(w, &h)) return -4;

    char dir[40], path[68], temp[76], backup[76];
    snprintf(dir, sizeof(dir), "%s/seplugins/states", nx_hw.storage);
    sceIoMkdir(dir, 0777);
    snprintf(path, sizeof(path), "%s/%s.nxst", dir, h.game);
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    snprintf(backup, sizeof(backup), "%s.bak", path);
    int fd = sceIoOpen(temp, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0600);
    if (fd < 0) return -5;
    int bad = write_all(fd, &h, sizeof(h)) ||
        section(fd, w, w->threads, h.threads * h.thread_stride) ||
        section(fd, w, (void *)h.user_start, h.user_size) ||
        section(fd, w, (void *)(h.video_start | 0x40000000u), h.video_size);
    SceOff bytes = sceIoLseek(fd, 0, PSP_SEEK_CUR);
    if (sceIoClose(fd) < 0 || bad || bytes < 0) {
        sceIoRemove(temp);
        return -5;
    }
    SceIoStat st;
    int exists = sceIoGetstat(path, &st) >= 0;
    if (exists) {
        sceIoRemove(backup);
        if (sceIoRename(path, backup) < 0) { sceIoRemove(temp); return -5; }
    }
    if (sceIoRename(temp, path) < 0) {
        if (exists) sceIoRename(backup, path);
        sceIoRemove(temp);
        return -5;
    }
    if (exists) sceIoRemove(backup);
    last_size = (unsigned)bytes;
    last_threads = h.threads;
    last_regs = h.contexts;
    return 1;
}

static int save_state(void) {
    if (nx_refresh() < 0 || nx_hw.ram_mb < 64 || nx_hw.low_ram || !nx_paused()) return -1;
    int uid = -1;
    for (int part = 8; part <= 9 && uid < 0; ++part)
        uid = sceKernelAllocPartitionMemory(part, "NxSnapshot", PSP_SMEM_Low, sizeof(Work), NULL);
    if (uid < 0) return -3;
    Work *w = sceKernelGetBlockHeadAddr(uid);
    int rc = w ? capture(w) : -3;
    sceKernelFreePartitionMemory(uid);
    return rc;
}

static int plugin_start(void) {
    if (nx_hw.ram_mb < 64) {
        nx_toast("NXST", "64 MB RAM required", 0xff0099ffu);
        return -1;
    }
    nx_toast("NXST experimental", "Audio streams may skip", 0xff0099ffu);
    return 0;
}
static int plugin_stop(void) { return 0; }

static int panel_action(int row,int action,int lang,char *label,unsigned label_size,char *value,unsigned value_size) {
    const char *name;
    if (row == 0) {
        name = NX_TEXT(lang, "Snapshot [X]", "Снимок [X]", "スナップ [X]");
        if (action == NX_PANEL_APPLY) {
            unsigned k1 = pspSdkSetK1(0);
            last_result = save_state();
            pspSdkSetK1(k1);
            nx_toast("NXST", last_result > 0 ? NX_TEXT(lang,"Snapshot saved","Снимок сохранён","保存しました") :
                NX_TEXT(lang,"Capture failed","Сбой записи","保存エラー"),
                last_result > 0 ? 0xff42db67u : 0xff4466ffu);
        }
        if (last_result < 0) snprintf(value, value_size, "ERR %d", last_result);
        else if (last_result > 0) snprintf(value, value_size, "%u KiB", last_size >> 10);
        else snprintf(value, value_size, "%s", nx_game_id());
    } else if (row == 1) {
        name = NX_TEXT(lang,"Audio streams","Звук","音声");
        snprintf(value,value_size,"%s",NX_TEXT(lang,"May skip","Возможны сбои","とぎれることあり"));
    } else if (row == 2) {
        name = NX_TEXT(lang,"Threads / contexts","Потоки / регистры","スレッド / レジスタ");
        snprintf(value,value_size,"%u / %u",last_threads,last_regs);
    } else if (row == 3) {
        name = NX_TEXT(lang,"Experimental","Эксперимент","テスト");
        snprintf(value,value_size,"%s",NX_TEXT(lang,"No restore","Без загрузки","保存のみ"));
    } else return -1;
    snprintf(label,label_size,"%s",name);
    return 0;
}
NX_PLUGIN("NexusState", "State (EXPERIMENTAL)", 4, NX_GAME)
