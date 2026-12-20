# Nexus Pro v4

**Modular kernel-mode performance, hardware tuning & sub-plugin suite for Sony PSP (6.60 / 6.61 PRO-C, PROMOD, ARK-4/5)**

> **Official Trailer (1080p60, real PSP):** https://youtu.be/b0hDoyht7Og  
> **Download (1-Click Plug & Play):** [GitHub Releases](https://github.com/AfinaLoves/nexus-pro-psp/releases)  
> Russian documentation: [README_RU.md](README_RU.md)

## Choose your download

| Your PSP or current setup | Download |
| --- | --- |
| PSP-3000 **04g** | [RC2a Universal · full ZIP](https://github.com/AfinaLoves/nexus-pro-psp/releases/download/v4.0.1-rc2a/NexusPro_v4.0.1_RC2a_Universal.zip) · automatic 04g Game Check |
| PSP-3000 **09g** | [RC2a Universal · full ZIP](https://github.com/AfinaLoves/nexus-pro-psp/releases/download/v4.0.1-rc2a/NexusPro_v4.0.1_RC2a_Universal.zip) · original calibration path |
| Other boards or unsure which revision you have | [v4.0 main release](https://github.com/AfinaLoves/nexus-pro-psp/releases/tag/v4.0) · [RC1 calibration and ARK-5 fixes](https://github.com/AfinaLoves/nexus-pro-psp/releases/tag/v4.0.1-rc1) |
| Already running 04g Game Check 1 or Universal RC2 | [RC2a core update only](https://github.com/AfinaLoves/nexus-pro-psp/releases/download/v4.0.1-rc2a/NexusPro_v4.0.1_RC2a_Universal_CoreOnly.zip) |

**[RC2a is experimental](https://github.com/AfinaLoves/nexus-pro-psp/releases/tag/v4.0.1-rc2a).** Both revisions use the same full ZIP. NexusCalV2 detects the board. The 3000 model number alone does not identify the revision. Back up your files before installation. Read README_INSTALL.txt before calibrating. Overclocking can freeze or restart the PSP.

## Architecture: Lean Kernel + Unloadable Sub-Plugins

`nexus_core.prx` keeps only essential system primitives resident in kernel RAM:
- CPU/BUS overclocking (`oc_bus`) with Silicon Passport safety limits and thermal/battery guard
- Compact direct-framebuffer UI renderer, HUD overlay & menu (`ui/`)
- 11-step LCD brightness, 30-step native volume sync & Sony `impose.prx` OSD suppression
- Frame-pacing / FPS Unlock & Auto-Tuner
- Safe syscall dispatcher (`NexusBridge v2` + `NexusRuntime v1/v2`) and hot-reload module manager (`mod_loader`, up to 24 slots)

Heavy and optional features live in **15 independent `.prx` sub-plugins** under `subplugins/` (`ms0:/seplugins/nexus_mods/`). Disabled modules are **not loaded into RAM** and leave zero active hooks or bus overhead. Toggling any module in the `MODS` tab loads or unloads it live without rebooting (subject to `hot_reload_enter()/leave()` drain barriers and `ram_budget`).

### External Sub-Plugins (`subplugins/`)

| Module | Scope | Function |
|---|---|---|
| `ambient_fx` | VSH (manual GAME) | Custom 480x272 BMP wallpapers and particle effects |
| `nexus_audio3d` | GAME | Q15 spatial audio DSP (Headphones, Wide Speakers, Concert, Night Boost) + `pspcap` bridge |
| `nexus_shaders` | GAME | 7 GE hardware post-process shaders and AA/smoothing with P2 DMA drain on unload |
| `nexus_saves` | GAME | Smart Save Manager (CRC-checked 3-slot rolling backups + instant restore) |
| `nexus_macro` | GAME | Macro Forge (4-slot combo recorder/player via `ctrl_filter`) |
| `nexus_bgm` | GAME | Background WAV/MP3 player from `/MUSIC/` |
| `nexus_cloud` | VSH | Local HTTP server (port 8080) for image transfer, AmbientFX upload, and TAR save backups |
| `nexus_xmb` | VSH | File browser for root, `PSP/GAME`, `ISO`, and INI viewer |
| `nexus_fastio` | GAME (64 MB) | Synchronous `disc0:`/`umd0:` LRU read cache in P8/P9 |
| `nexus_tex` | GAME | Synchronous `disc0:` file/texture replacement from `/seplugins/nexus_mods/tex/<GAME_ID>/` |
| `nexus_net` | GAME / VSH | Ad-Hoc peer monitor (up to 16 peers), PDP loss test (port 27313), WLAN signal |
| `nexus_joy` | GAME | PC gamepad bridge over UDP (port 27312) or PSPLINK USBHostFS |
| `nexus_state` | GAME (64 MB) | Experimental LZ4 diagnostic memory snapshot |
| `nexus_compat` | GAME | Compatibility hints DB for supported titles |
| `nexus_dev` | GAME | Partition RAM monitor, thread viewer, GE/frame timings, 60 Hz site heuristic |

## Build & Verification

Requires PSPSDK (`C:/pspdev`) and Clang (`C:/msys64/clang64/bin` in MSYS2) for host ASan/UBSan tests:

```bash
bash build.sh -j6 all
bash tests/run_host_tests.sh
python tests/check_prx.py
```

- `nexus_core.elf` (`psp-size`): `text=154060`, `data=464`, `bss=43104`, `dec=197628` (`nexus_core.prx`: `223254` bytes)
- Host suite: 26 tests compiled with `-fsanitize=address,undefined`
- Binary verification (`check_prx.py`): ELF/PRX headers, `NexusBridge` + `NexusRuntime v1/v2` NIDs, CFW imports, and `COP1=0` across `nexus_core.prx` and all 15 sub-plugins.

## Support the Project

Nexus Pro v4 is 100% free and open source (MIT). If it breathed new life into your PSP and you want to support further development, crypto donations are welcome:

| Network | Address |
|---|---|
| **TON / USDT (TON)** | `UQCaBMEOYZBV28ikpWmXwGHeXW2KLERLzgbGOvlVyqvCbXVV` |
| **Bitcoin (BTC)** | `bc1qm2nw5uyma3uc6m38t2zc90wt6hryqg7tq568wg` |
| **Ethereum / EVM (ETH, USDT, USDC)** | `0x44b58f0C6B04C2561358A456e5B39c5b088A7773` |
