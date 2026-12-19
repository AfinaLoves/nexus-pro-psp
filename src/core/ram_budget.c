#include "ram_budget.h"
#include <stddef.h>
#ifndef RAM_BUDGET_TEST
#include <pspkernel.h>
#include <pspsdk.h>
#include <pspsysmem_kernel.h>
#include "hooks.h"
#include "runtime.h"
#include "../ui/hud.h"
#include "../plugins/gallery/gallery_pro.h"
#include "../plugins/graphs/graphs.h"
#endif

static volatile int panic;
static int model = 1;
static unsigned sampled_at;
static int notified, released;

int ram_budget_model(void) { return model; }
int ram_budget_low(void) { return panic; }

void ram_budget_fail(int partition) {
    if (partition == 1 || partition == 2) panic = 1;
}

/* Some firmwares report signed error codes through SceSize. */
static unsigned max_block(int part) {
    unsigned n = sceKernelPartitionMaxFreeMemSize(part);
    return n <= 64u * 1024u * 1024u ? n : 0;
}

unsigned ram_budget_free_part(int part) {
    unsigned k1 = pspSdkSetK1(0);
    unsigned n = max_block(part);
    pspSdkSetK1(k1);
    return n;
}

unsigned ram_budget_free(void) {
    return ram_budget_free_part(2);
}

static unsigned reserve(int part) {
    return part == 1 ? (model == 1 ? 8u : 4u) * 1024u : ram_user_reserve(model);
}

static void sample(void) {
    unsigned k1 = pspSdkSetK1(0);
    (void)sceKernelMaxFreeMemSize();
    if (max_block(1) < reserve(1)) panic = 1;
    pspSdkSetK1(k1);
}

void ram_budget_init(void) {
    unsigned k1 = pspSdkSetK1(0);
    int id = sceKernelGetModel();
    pspSdkSetK1(k1);
    model = (id >= 0 && id <= 10) ? id + 1 : 1;
    panic = notified = released = 0;
    sampled_at = sceKernelGetSystemTimeLow();
    sample();
}

void *ram_budget_alloc(int part, const char *name, unsigned bytes, int *uid) {
    if (!uid || *uid >= 0 || !bytes || (part != 1 && part != 2) || panic) return NULL;
    unsigned k1 = pspSdkSetK1(0);
    void *ptr = NULL;
    int low_part = 0;
    if (ram_fits(max_block(part), bytes, reserve(part))) {
        int block = sceKernelAllocPartitionMemory(part, name, PSP_SMEM_High, bytes, NULL);
        if (block >= 0) {
            ptr = sceKernelGetBlockHeadAddr(block);
            if (ptr) *uid = block;
            else { sceKernelFreePartitionMemory(block); low_part = 1; }
        } else {
            low_part = 1;
        }
    } else {
        low_part = 1;
    }
    pspSdkSetK1(k1);
    /* Only Partition 1 (kernel) shortage triggers global LOW RAM panic;
     * Partition 2 (user) is routinely claimed by XMB/game heaps. */
    if (!ptr && part == 1 && low_part) ram_budget_fail(part);
    return ptr;
}

void ram_budget_release(int *uid) {
    if (*uid < 0) return;
    unsigned k1 = pspSdkSetK1(0);
    sceKernelFreePartitionMemory(*uid);
    *uid = -1;
    pspSdkSetK1(k1);
}

/* Gallery and graph caches are worker-owned. */
void ram_budget_shutdown(void) {
    gallery_close();
    graphs_set_enabled(0);
}

int ram_budget_tick(void) {
    if (!panic) {
        unsigned now = sceKernelGetSystemTimeLow();
        if (now - sampled_at < 250000u) return 0;
        sampled_at = now;
        sample();
        if (!panic) return 0;
    }
    int warn = !notified;
    if (warn) {
        ram_budget_shutdown();
        notified = 1;
    }
    /* A set-frame-buffer hook may still hold both buffers. Retry next tick
     * if the display lock or GE list is busy, never free underneath it. */
    if (!released && nexus_display_lock()) {
        if (nx_runtime_shader_release_ge() == 0 && hud_release_ge() == 0) released = 1;
        nexus_display_unlock();
    }
    return warn;
}
