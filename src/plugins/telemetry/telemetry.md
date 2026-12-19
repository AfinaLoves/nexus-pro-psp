# Telemetry Logger

This module implements a ring-buffer telemetry logger that writes telemetry data to RAM during gameplay and dumps to ms0 only on explicit request.

## Features

- Ring buffer for 2000 telemetry entries
- Zero ms0 disk I/O during gameplay
- Safe dump to `seplugins/nexus/telemetry.csv` only on request

## Interfaces

- `telemetry_init()` — Initialize logger
- `telemetry_log(cpu_mhz, bus_mhz, fps, batt_mv)` — Log entry
- `telemetry_dump()` — Flush to ms0