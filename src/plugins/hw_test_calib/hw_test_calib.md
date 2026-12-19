# Hardware Test Calibrator

This module performs cold-boot hardware self-test and calibration for PSP-3000.

## Features

- Bus stress test via KSEG1 uncached memory
- PLL lock verification
- Media Engine heartbeat test
- PENDING_VERIFY rollback guard

## Interfaces

- `hw_test_calib_main()` — Entry point
- [[hw_test_calib_main]]

## Safety

- All tests run in KSEG1 (0xA0000000) uncached RAM
- Tests do not affect ms0 disk I/O during gameplay
- Safe rollback to 333 MHz on fail