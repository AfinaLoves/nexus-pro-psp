# Hardware Test Calibrator

## Overview

This module performs cold-boot hardware self-test and calibration for PSP-3000.

## Features

- Bus stress test via KSEG1 uncached memory
- PLL lock verification
- Media Engine heartbeat test
- Clock calibration algorithm

## Interfaces

- `hw_test_calib_main()` — Entry point
- `hw_test_calib_calibrate()` — Clock calibration

## Safety

- All tests run in KSEG1 uncached RAM
- Tests do not affect ms0 disk I/O during gameplay
- Safe rollback to 333 MHz on fail