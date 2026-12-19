#ifndef NEXUS_TELEMETRY_H
#define NEXUS_TELEMETRY_H

#include <psptypes.h>

#define TELEMETRY_RING_SIZE 1024

typedef struct {
    u32 timestamp_ms;
    int cpu_mhz;
    int bus_mhz;
    int fps;
    int batt_mv;
} TelemetryEntry;

void telemetry_init(void);
void telemetry_push(int cpu, int bus, int fps, int batt_mv);
int telemetry_get_latest(TelemetryEntry *out);
int telemetry_flush_to_disk(const char *path);

#endif /* NEXUS_TELEMETRY_H */