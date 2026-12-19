#include "telemetry.h"
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <string.h>
#include <pspdebug.h>

#define TELEMETRY_RING_BUFFER_SIZE 1024

static TelemetryEntry s_buffer[TELEMETRY_RING_BUFFER_SIZE];
static volatile int s_head = 0;
static volatile int s_tail = 0;
static volatile int s_count = 0;

void telemetry_push(int cpu_mhz, int bus_mhz, int fps, int batt_mv) {
    int next_head = (s_head + 1) % TELEMETRY_RING_BUFFER_SIZE;
    if (next_head == s_tail) {
        s_tail = (s_tail + 1) % TELEMETRY_RING_BUFFER_SIZE;
    }

    TelemetryEntry *entry = &s_buffer[s_head];
    entry->timestamp_ms = sceKernelGetSystemTimeWide();
    entry->cpu_mhz = cpu_mhz;
    entry->bus_mhz = bus_mhz;
    entry->fps = fps;
    entry->batt_mv = batt_mv;

    s_head = next_head;
    if (s_count < TELEMETRY_RING_BUFFER_SIZE) {
        s_count++;
    }
}

int telemetry_get_latest(TelemetryEntry *out) {
    if (s_count == 0) return 0;
    int idx = (s_head - 1 + TELEMETRY_RING_BUFFER_SIZE) % TELEMETRY_RING_BUFFER_SIZE;
    *out = s_buffer[idx];
    return 1;
}

int telemetry_flush_to_disk(const char *path) {
    SceUID fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) return 0;

    for (int i = 0; i < s_count; i++) {
        int idx = (s_tail + i) % TELEMETRY_RING_BUFFER_SIZE;
        sceIoWrite(fd, &s_buffer[idx], sizeof(TelemetryEntry));
    }

    sceIoClose(fd);
    return 1;
}

void telemetry_init(void) {
    s_head = 0;
    s_tail = 0;
    s_count = 0;
}
