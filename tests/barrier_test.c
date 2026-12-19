/* Exercise production gate and PRX lifecycle with a deterministic scheduler.
 * The delay mock resumes a preempted reader while the writer is waiting. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../src/plugins/hot_reload/hot_reload.h"

#define NEXUS_RELOAD_TEST
#define SCE_KERNEL_ERROR_MEMBLOCK_ALLOC_FAILED 0x800200d9u
#define SCE_KERNEL_ERROR_HEAPBLOCK_ALLOC_FAILED 0x800200dcu
#define SCE_KERNEL_ERROR_HEAP_ALLOC_FAILED 0x800200ddu
#define SCE_KERNEL_ERROR_NO_MEMORY 0x80020190u
static uint32_t now = UINT32_MAX - 2000u, k1 = 123;
static int locked, release_at, stop_status, unload_error, load_error;
static int stop_uid, start_error, alloc_fail, forgotten, live;
static char events[64];
static unsigned pos;
static int sceKernelCpuSuspendIntr(void) { assert(!locked); locked = 1; return 0; }
static void sceKernelCpuResumeIntr(int state) { assert(locked && !state); locked = 0; }
static uint32_t sceKernelGetSystemTimeLow(void) { return now; }
static void sceKernelDelayThread(uint32_t us) {
    assert(!locked && !hot_reload_enter());
    now += us;
    if (release_at && --release_at == 0) hot_reload_leave();
}
static uint32_t pspSdkSetK1(uint32_t x) {
    uint32_t old = k1; k1 = x; return old;
}
static void event(char operation) {
    assert(!locked && !k1 && !hot_reload_enter() && pos < sizeof(events) - 1);
    events[pos++] = operation;
    events[pos] = 0;
}
static int sceKernelStopModule(int id, int n, void *p, int *st, void *opt) {
    assert(id == live && !n && !p && !opt);
    event('S'); *st = stop_status; return stop_uid ? id : 0;
}
static int sceKernelUnloadModule(int id) {
    assert(id == live && id == forgotten); event('U');
    if (unload_error) return -1;
    live = 0;
    return 0;
}
static int sceKernelLoadModule(const char *path, int n, void *opt) {
    assert(!live && path && !n && !opt); event('L');
    if (load_error) return load_error;
    forgotten = 0;
    live = 71;
    return live;
}
static int sceKernelStartModule(int id, int n, void *p, int *st, void *opt) {
    assert(id == live && !n && !p && !opt && st);
    event('A'); return start_error ? -1 : id;
}
static int sceKernelFindModuleByUID(int id) { return id == live; }
static void nexus_ext_forget_module(int id) { event('F'); forgotten = id; }
static void ram_budget_fail(int part) { assert(part == 1); ++alloc_fail; }
static int ram_budget_low(void) { return alloc_fail != 0; }

#include "../src/plugins/hot_reload/hot_reload.c"

static void expect_events(const char *s) {
    if (strcmp(events, s)) fprintf(stderr, "expected %s, got %s\n", s, events);
    assert(!strcmp(events, s) && k1 == 123 && !locked);
    assert(hot_reload_enter());
    hot_reload_leave();
    pos = 0; events[0] = 0;
}

int main(void) {
    assert(!hot_reload_begin());
    assert(hot_reload_begin() < 0 && !hot_reload_enter());
    hot_reload_end();
    assert(hot_reload_enter());
    release_at = 4;
    assert(reload_sub("x") == 0 && !release_at);
    expect_events("LA");
    assert(hot_reload_enter());
    assert(reload_sub("x") == -4 && live);
    hot_reload_leave();
    expect_events("");
    assert(!reload_sub("x"));
    expect_events("SFULA");
    stop_status = -1;
    assert(reload_sub("x") < 0 && live);
    expect_events("S");
    stop_status = 0; stop_uid = 1;
    assert(reload_sub("x") < 0 && live);
    expect_events("S");
    stop_uid = 0; unload_error = 1;
    assert(reload_sub("x") < 0 && live);
    expect_events("SFU");
    unload_error = 0;
    assert(!reload_sub("x"));
    expect_events("FULA");
    start_error = 1;
    assert(reload_sub("x") < 0 && !live);
    expect_events("SFULAFU");
    start_error = 0;
    load_error = -1;
    assert(reload_sub("x") < 0 && !alloc_fail);
    expect_events("L");
    load_error = (int)SCE_KERNEL_ERROR_NO_MEMORY;
    assert(reload_sub("x") < 0 && alloc_fail == 1);
    expect_events("L");
    load_error = 0;
    assert(reload_sub("x") == -7 && !live);
    expect_events("");
    alloc_fail = 0;
    assert(!reload_sub("x") && live);
    expect_events("LA");
    alloc_fail = 1;
    assert(reload_sub("x") == -7 && live);
    expect_events("");
    assert(!hot_reload_shutdown() && !live);
    expect_events("SFU");
    puts("Reload barrier PASS");
    return 0;
}
