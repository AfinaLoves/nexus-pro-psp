#include <assert.h>
#include <stdint.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "../subplugins/ambient_fx/bmp_loader.h"
#include "../src/plugins/shaders/ge_uv.h"

/* Drive the production allocator and worker against controllable PSP calls. */
#define RAM_BUDGET_TEST 1
#define PSP_SMEM_High 1
static unsigned clock_us, global_max, partition_max[3], k1_state;
static int model_id, fail_alloc, fail_addr, allocs, releases;
static int lock_ok, ge_busy, locked, closed, graphs, freed_hud;
static char storage[2048];

static unsigned pspSdkSetK1(unsigned next) {
    unsigned prev = k1_state; k1_state = next; return prev;
}
static int sceKernelGetModel(void) { return model_id; }
static unsigned sceKernelGetSystemTimeLow(void) { return clock_us; }
static unsigned sceKernelMaxFreeMemSize(void) { return global_max; }
static unsigned sceKernelPartitionMaxFreeMemSize(int part) {
    assert(part == 1 || part == 2);
    return partition_max[part];
}
static int sceKernelAllocPartitionMemory(int p,const char *name,int type,unsigned size,void *addr) {
    assert(!k1_state && name && type == PSP_SMEM_High && !addr);
    assert(size <= sizeof(storage) && size <= partition_max[p]);
    ++allocs;
    return fail_alloc ? -1 : 42;
}
static void *sceKernelGetBlockHeadAddr(int id) {
    assert(!k1_state && id == 42);
    return fail_addr ? NULL : storage;
}
static void sceKernelFreePartitionMemory(int id) { assert(id == 42 && !k1_state); ++releases; }
static void gallery_close(void) { ++closed; }
static void graphs_set_enabled(int on) { graphs = on; }
static int nexus_display_lock(void) { assert(!locked); return locked = lock_ok; }
static void nexus_display_unlock(void) { assert(locked); locked = 0; }
static int nx_runtime_shader_release_ge(void) { assert(locked); return ge_busy ? -1 : 0; }
static int hud_release_ge(void) { assert(locked); ++freed_hud; return 0; }
#include "../src/core/ram_budget.c"

static void setup(int id) {
    clock_us = UINT_MAX - 1000;
    model_id = id;
    global_max = partition_max[1] = partition_max[2] = 2u << 20;
    k1_state = 123;
    fail_alloc = fail_addr = allocs = releases = closed = ge_busy = freed_hud = 0;
    lock_ok = graphs = 1;
    ram_budget_init();
    assert(k1_state == 123 && !ram_budget_low());
}

static void test_budget(void) {
    setup(0);
    assert(ram_budget_model() == 1 && ram_budget_free() == (2u << 20));
    int uid = -1;
    assert(ram_budget_alloc(1,"cache",1024,&uid) == storage);
    assert(uid == 42 && k1_state == 123);
    ram_budget_release(&uid);
    ram_budget_release(&uid);
    assert(uid == -1 && releases == 1);
    /* Tight User P2 + zero sceKernelMaxFreeMemSize() must NOT trigger Kernel LOW RAM panic */
    global_max = 0;
    partition_max[2] = 512u * 1024u - 1;
    assert(!ram_budget_alloc(2,"tight_p2",32,&uid) && !ram_budget_low());
    assert(!ram_budget_tick() && graphs && !closed);
    partition_max[2] = 2u << 20;
    global_max = 2u << 20;

    /* Kernel P1 shortage triggers global LOW RAM panic & releases GE once idle */
    partition_max[1] = 8u * 1024u - 1;
    clock_us += 249999;
    assert(!ram_budget_tick());
    lock_ok = 0;
    clock_us++;
    assert(ram_budget_tick() && ram_budget_low());
    assert(!graphs && closed == 1 && !freed_hud);
    ge_busy = lock_ok = 1;
    assert(!ram_budget_tick() && !freed_hud && !locked);
    ge_busy = 0;
    assert(!ram_budget_tick() && freed_hud == 1 && !locked);
    partition_max[1] = 4u << 20;
    assert(!ram_budget_tick() && freed_hud == 1 && closed == 1);
    assert(!ram_budget_alloc(2,"late",32,&uid) && allocs == 1);

    setup(8);
    assert(ram_budget_model() == 9);
    fail_alloc = 1;
    assert(!ram_budget_alloc(1,"fail",32,&uid));
    assert(ram_budget_low() && uid == -1 && !releases && allocs == 1);
    setup(4);
    fail_addr = 1;
    assert(!ram_budget_alloc(1,"null",32,&uid));
    assert(ram_budget_low() && uid == -1 && releases == 1 && k1_state == 123);
    setup(1);
    partition_max[1] = reserve(1) + 32;
    assert(!ram_budget_alloc(1,"guard",33,&uid) && !allocs);
    partition_max[1] = reserve(1) - 1;
    assert(ram_budget_tick() && !ram_budget_tick());
    setup(-1);
    assert(ram_budget_model() == 1);
    global_max = 1024;
    ram_budget_init();
    assert(!ram_budget_low());
    global_max = 65u << 20;
    ram_budget_init();
    assert(!ram_budget_low());
    setup(2);
    partition_max[1] = UINT_MAX;
    ram_budget_init();
    assert(ram_budget_low());
    assert(!ram_fits(1000u,UINT_MAX,1u));
}

static void test_bitmap(void) {
    assert(!waifu_wall_fits(1,510u * 1024u - 1u,0));
    assert(!waifu_wall_fits(1,WAIFU_WALL_BYTES + 300u * 1024u,0));
    assert(waifu_wall_fits(2,WAIFU_WALL_BYTES + 300u * 1024u,0));
    assert(waifu_wall_fits(1,WAIFU_WALL_BYTES + 512u * 1024u,0));
    assert(!waifu_wall_fits(9,4u << 20,1));
    uint8_t hdr[54] = {'B','M',[10]=54,[14]=40,[18]=2,[22]=1,[26]=1,[28]=24};
    WaifuBmpInfo info;
    assert(waifu_parse_bmp_header(hdr,&info) && info.row_bytes == 8);
    hdr[25]=128; hdr[22]=0;
    assert(!waifu_parse_bmp_header(hdr,&info));
    const uint8_t row[] = {255,0,0,0,255,0,0,0};
    uint32_t dst[WAIFU_W];
    waifu_resample_bmp_row(row,2,24,dst);
    assert(dst[239] == 0xffff0000u && dst[240] == 0xff00ff00u);
    for (int i = -1025; i <= 1025; ++i) {
        /* Host oracle only. The kernel implementation is integer Q1. */
        float expected = i * 0.5f;
        uint32_t bits;
        memcpy(&bits, &expected, sizeof(bits));
        assert(ge_uv_q1(i) == bits);
    }
}

int main(void) {
    test_budget();
    test_bitmap();
    puts("Panic budget, WaifuFX fallback and GE Q1 PASS");
    return 0;
}
