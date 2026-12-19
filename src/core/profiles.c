#include "profiles.h"
#include "bridge_internal.h"
#include "config.h"
#include "cal_passport.h"
#include "oc_driver.h"
#include "../plugins/fps_unlock/fps_unlock.h"
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PROFILE_COUNT 40
#define PASSPORT_V2_MAGIC 0x4E584332U

typedef struct {
    uint32_t magic;
    uint32_t version;
    int32_t  psp_model;
    uint32_t tachyon_ver;
    uint32_t baryon_ver;
    uint32_t fuse_config;
    uint64_t bad_mask;
    uint32_t eco_cpu_khz;
    uint32_t eco_bus_khz;
    uint32_t bal_cpu_khz;
    uint32_t bal_bus_khz;
    uint32_t max_cpu_khz;
    uint32_t max_bus_khz;
    uint32_t top_dma_mbps_x10;
    uint32_t checksum;
} CalPassportV2Disk;

static const int profiles_cpu[PROFILE_COUNT] = {333000, 222000, 402000, 450000, 480000, 510000, 528000, 546000, 552000, 564000};
static const int profiles_bus[PROFILE_COUNT] = {166000, 111000, 201000, 225000, 240000, 255000, 264000, 273000, 276000, 282000};
static int count = 10, selected = 0, applied = 333000;
static int complete = 1;

void profiles_load(void) {
    nexus_cal_load_passport();
    SceUID fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_cal_v2.bin" : "ms0:/seplugins/nexus_cal_v2.bin", PSP_O_RDONLY, 0);
    if (fd >= 0) {
        CalPassportV2Disk p;
        int got = sceIoRead(fd, &p, sizeof(p));
        sceIoClose(fd);
        if (got == (int)sizeof(p) && p.magic == PASSPORT_V2_MAGIC && p.version == 2U) {
            uint32_t exp_crc = PASSPORT_V2_MAGIC ^ p.eco_cpu_khz ^ p.bal_cpu_khz ^ p.max_cpu_khz ^ p.max_bus_khz ^ (uint32_t)p.bad_mask;
            if (p.checksum == exp_crc) {
                oc_driver_set_skip_mask(p.bad_mask);
            }
        }
    }
    complete = 1;
}

void profiles_move(int step) { selected = (selected + count + step) % count; }
int profiles_selection(void) { return profiles_cpu[selected]; }
int profiles_table_ready(void) { return complete; }

int profiles_apply(void) {
    int cpu = profiles_cpu[selected];
    int bus = profiles_bus[selected];
    OcStatus st;
    if (cpu == 333000 && bus == 166000) {
        st = oc_driver_restore_stock();
    } else if (cpu == 330000 && bus <= 165000) {
        st = oc_driver_set_grid(55);
    } else {
        uint32_t min_pll = ((uint32_t)bus * 2U > (uint32_t)cpu) ? ((uint32_t)bus * 2U) : (uint32_t)cpu;
        uint32_t max_pll = ((min_pll + 5999U) / 6000U) * 6000U;
        if (max_pll < 336000U) max_pll = 336000U;
        st = oc_driver_set_clocks((uint32_t)cpu, (uint32_t)bus, max_pll);
    }
    if (st == OC_OK) applied = cpu;
    return st;
}

int profiles_applied(void) { return applied; }

void profiles_start(int cpu) {
    OcDriverStatus status;
    if (oc_driver_get_status(&status) != OC_OK || status.psp_model != OC_PSP_9000) {
        count = 2;
        complete = 0;
    }
    selected = 0;
    for (int i = 0; i < count; i++) {
        if (profiles_cpu[i] == cpu) {
            selected = i;
            break;
        }
    }
    if (profiles_apply() != OC_OK) {
        selected = 0;
        (void)oc_driver_restore_stock();
    }
}

/* ================================================================
 * Per-Game Profiles v2: ms0:/seplugins/nexus_profiles.cfg
 * Format: one line per game, e.g.
 *   ULJM05681=4,2,60,1,9,3,0,1,2
 *   (game_id=power,fps_mode,fps_cap,hud_mode,brightness,shader,swap_xo,
 *    swap_dpad,remap_preset)  - v7/v8 optional for old 7-value files
 * Static buffers only - ZERO malloc, ZERO hot-loop I/O.
 * ================================================================ */
#define GP_MAX_LINE 128
#define GP_BUF_SIZE 1536

static int gp_read_file(char *s_gp_buf) {
    int fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_profiles.cfg" : NEXUS_PROFILES_PATH, PSP_O_RDONLY, 0777);
    int n;
    if (fd < 0) return 0;
    n = sceIoRead(fd, s_gp_buf, (int)GP_BUF_SIZE - 1);
    sceIoClose(fd);
    if (n <= 0) return 0;
    s_gp_buf[n] = '\0';
    return 1;
}

static int gp_parse_line(const char *line, const char *gid, int *vals, int max_vals) {
    /* line: "GAMEID=v0,v1,...,v(max_vals-1)" - trailing fields optional */
    size_t glen = strlen(gid);
    int i;
    const char *p;
    if (strncmp(line, gid, glen) != 0 || line[glen] != '=') return 0;
    p = line + glen + 1;
    for (i = 0; i < max_vals; i++) {
        char *end = NULL;
        long v;
        if (i > 0) {
            if (*p != ',') break; /* old short line: rest stays 0 */
            p++;
        }
        v = strtol(p, &end, 10);
        if (end == p) break;
        vals[i] = (int)v;
        p = end;
    }
    return i > 0 ? i : 0; /* number of parsed fields */
}

__attribute__((noinline)) int game_profiles_apply(const char *game_id) {
    char s_gp_buf[GP_BUF_SIZE];
    int vals[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0};
    char line[GP_MAX_LINE];
    const char *p;
    NexusConfig *cfg;

    if (!game_id || !*game_id) return 0;
    if (!gp_read_file(s_gp_buf)) return 0;

    p = s_gp_buf;
    while (*p) {
        size_t len;
        const char *e;
        while (*p == '\r' || *p == '\n' || *p == ' ' || *p == '#') p++;
        if (!*p) break;
        e = strchr(p, '\n');
        len = e ? (size_t)(e - p) : strlen(p);
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        if (gp_parse_line(line, game_id, vals, 9) >= 7) {
            cfg = nexus_config_get();
            if (vals[0] >= NEXUS_POWER_STOCK && vals[0] < NEXUS_POWER_COUNT)
                cfg->power_mode = (NexusPowerMode)vals[0];
            if (vals[1] >= 0 && vals[1] <= 4) cfg->fps_mode = vals[1];
            if (vals[2] >= 0 && vals[2] < FPS_CAP_COUNT) cfg->fps_cap = vals[2];
            if (vals[3] >= 0 && vals[3] <= 3) cfg->hud_mode = vals[3];
            if (vals[4] >= 1 && vals[4] <= 11) cfg->brightness_step = vals[4];
            if (vals[5] >= 0 && vals[5] <= 15) cfg->shader_mode = vals[5];
            cfg->swap_xo = vals[6] ? 1 : 0;
            /* v7/v8: swap_dpad + remap_preset (0 on legacy 7-value lines) */
            cfg->swap_dpad = vals[7] ? 1 : 0;
            if (vals[8] >= 0 && vals[8] < 5) cfg->remap_preset = vals[8];
            return 1;
        }
        p += len;
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
    return 0;
}

__attribute__((noinline)) int game_profiles_save(const char *game_id) {
    char s_gp_buf[GP_BUF_SIZE], s_gp_out[GP_BUF_SIZE];
    NexusConfig *cfg;
    char line[GP_MAX_LINE];
    size_t outlen = 0;
    size_t glen;
    int fd, found = 0, n;

    if (!game_id || !*game_id) return 0;
    cfg = nexus_config_get();
    glen = strlen(game_id);

    snprintf(line, sizeof(line), "%s=%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
             game_id, (int)cfg->power_mode, cfg->fps_mode, cfg->fps_cap,
             cfg->hud_mode, cfg->brightness_step, cfg->shader_mode,
             cfg->swap_xo ? 1 : 0, cfg->swap_dpad ? 1 : 0,
             cfg->remap_preset);

    /* Rewrite whole file: copy old lines, replacing the matching one. */
    if (gp_read_file(s_gp_buf)) {
        const char *p = s_gp_buf;
        while (*p && outlen + sizeof(line) + 1 < sizeof(s_gp_out)) {
            const char *e = strchr(p, '\n');
            size_t len = e ? (size_t)(e - p) + 1 : strlen(p);
            if (len > (size_t)glen && strncmp(p, game_id, glen) == 0
                && p[glen] == '=') {
                size_t ll = strlen(line);
                if (outlen + ll < sizeof(s_gp_out)) {
                    memcpy(s_gp_out + outlen, line, ll);
                    outlen += ll;
                }
                found = 1;
            } else if (outlen + len < sizeof(s_gp_out)) {
                memcpy(s_gp_out + outlen, p, len);
                outlen += len;
            }
            if (!e) break;
            p = e + 1;
        }
    }
    if (!found) {
        size_t ll = strlen(line);
        if (outlen + ll < sizeof(s_gp_out)) {
            memcpy(s_gp_out + outlen, line, ll);
            outlen += ll;
        }
    }

    fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_profiles.cfg" : NEXUS_PROFILES_PATH,
                   PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) return 0;
    n = sceIoWrite(fd, s_gp_out, (int)outlen);
    sceIoClose(fd);
    return n == (int)outlen;
}
