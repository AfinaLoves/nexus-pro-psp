#include "../../core/bridge_internal.h"
/* Smart Save Manager - "time machine" for PSP saves (VOL14 Part 4).
 *
 * Design rules (Nexus Pro v3.6, PSP-3000 09g / 6.60 PRO-C):
 *  - ZERO disk I/O in hooks: all I/O runs in save_manager_poll() from the
 *    worker thread only.
 *  - Static 16 KB I/O buffer in .bss, never on the kernel stack.
 *  - pspSdkSetK1(0) around every kernel I/O call.
 *  - Ring of 3 slots per game: slot_0..2, newest = (write_idx).
 */
#include "save_manager.h"
#include "../../core/config.h"

#include <stdio.h>
#include <string.h>

#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspsdk.h>
#endif

/* Directory attribute bit in SceIoStat.st_attr (pspiofilemgr.h: PSP_ATTR_DIR) */
#ifndef PSP_ATTR_DIR
#define PSP_ATTR_DIR 0x10
#endif

#define SM_GAMEID_LEN   12
#define SM_PATH_LEN     96
#define SM_MAX_FILES    32   /* files per SAVEDATA dir (hard cap, static!) */
#define SM_NAME_LEN     32   /* filename cap: SAVEDATA names are short (ICON0.PNG etc) */


typedef struct {
    char     name[SM_NAME_LEN];
    uint32_t crc;        /* CRC32 of first 4 KB */
    uint32_t size;
    uint32_t last_bak_s; /* seconds since boot at last backup */
} SmFile;

typedef struct {
    char     game_id[SM_GAMEID_LEN];
    SmFile   files[SM_MAX_FILES];
    int      file_count;
    uint32_t write_idx;      /* next slot to overwrite (ring) */
    uint32_t backup_count;   /* total checkpoints ever written */
    uint32_t clock_s;        /* seconds since boot (from poll cadence) */
    int      has_game;
} SmState;

static SmState s_sm;
static int     s_enabled = 0;
static uint32_t s_scan_timer = 0;   /* seconds until next scan */

/* ------------------------- CRC32 (same as playtime.c) ------------------- */
static uint32_t sm_crc32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

/* ------------------------- path helpers --------------------------------- */
static void sm_savedata_dir(char *out, int len, const char *gid) {
    snprintf(out, (size_t)len, "%s/PSP/SAVEDATA/%s", nexus_storage(), gid);
}

static void sm_slot_dir(char *out, int len, const char *gid, uint32_t slot) {
    snprintf(out, (size_t)len, "%s/seplugins/nexus_saves/%s/slot_%lu", nexus_storage(), gid,
             (unsigned long)slot);
}

static void sm_slot_file(char *out, int len, const char *gid, uint32_t slot,
                         const char *fname) {
    snprintf(out, (size_t)len, "%s/seplugins/nexus_saves/%s/slot_%lu/%s", nexus_storage(),
             gid, (unsigned long)slot, fname);
}

/* ------------------------- low-level IO --------------------------------- */
#ifndef NEXUS_HOST_SIM

/* Copy one file src->dst using the worker stack. Returns zero or <0. */
static __attribute__((noinline)) int sm_copy_file(const char *src, const char *dst) {
    uint8_t s_io_buf[SAVE_MGR_CRC_BYTES];
    u32 k1 = pspSdkSetK1(0);
    SceUID fd_in = sceIoOpen(src, PSP_O_RDONLY, 0);
    if (fd_in < 0) { pspSdkSetK1(k1); return -1; }

    /* Ensure destination directory exists (mkdir is cheap, no mount I/O) */
    char dir[SM_PATH_LEN];
    size_t n = strlen(dst);
    if (n < sizeof(dir)) {
        memcpy(dir, dst, n + 1);
        char *slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            sceIoMkdir(dir, 0777); /* ok if exists */
        }
    }

    SceUID fd_out = sceIoOpen(dst, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd_out < 0) {
        sceIoClose(fd_in);
        pspSdkSetK1(k1);
        return -2;
    }

    int rc = 0;
    for (;;) {
        int rd = sceIoRead(fd_in, s_io_buf, sizeof(s_io_buf));
        if (rd < 0) { rc = -3; break; }
        if (rd == 0) break;
        int wr = sceIoWrite(fd_out, s_io_buf, (size_t)rd);
        if (wr != rd) { rc = -3; break; }
    }
    sceIoClose(fd_in);
    sceIoClose(fd_out);
    pspSdkSetK1(k1);
    return rc;
}

/* CRC of first 4 KB of a file. Returns 0xFFFFFFFF on open error. */
static __attribute__((noinline)) uint32_t sm_file_crc(const char *path) {
    uint8_t s_io_buf[SAVE_MGR_CRC_BYTES];
    u32 k1 = pspSdkSetK1(0);
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) { pspSdkSetK1(k1); return 0xFFFFFFFFu; }
    int rd = sceIoRead(fd, s_io_buf, SAVE_MGR_CRC_BYTES);
    sceIoClose(fd);
    pspSdkSetK1(k1);
    if (rd < 0) return 0xFFFFFFFFu;
    if (!rd) return 0;
    return sm_crc32(s_io_buf, (size_t)rd);
}

static int sm_file_size(const char *path) {
    u32 k1 = pspSdkSetK1(0);
    SceIoStat st;
    int rc = sceIoGetstat(path, &st);
    pspSdkSetK1(k1);
    return (rc == 0) ? (int)st.st_size : -1;
}

/* Scan live SAVEDATA dir; returns count of regular files (cap SM_MAX_FILES).
 * Fills s_sm.files[]. */
static int sm_scan_live(void) {
    char dir[SM_PATH_LEN];
    sm_savedata_dir(dir, sizeof(dir), s_sm.game_id);

    u32 k1 = pspSdkSetK1(0);
    SceIoDirent de;
    int fd = sceIoDopen(dir);
    if (fd < 0) { pspSdkSetK1(k1); return -1; }

    int count = 0;
    while (count < SM_MAX_FILES) {
        memset(&de, 0, sizeof(de));
        if (sceIoDread(fd, &de) <= 0) break;
        const char *nm = de.d_name;
        if (!nm || !nm[0] || nm[0] == '.' || de.d_stat.st_attr & PSP_ATTR_DIR)
            continue;
        /* Skip PARAM.SFO size check - keep all files, CRC will tell truth */
        strncpy(s_sm.files[count].name, nm, SM_NAME_LEN - 1);
        s_sm.files[count].name[SM_NAME_LEN - 1] = '\0';
        count++;
    }
    sceIoDclose(fd);
    pspSdkSetK1(k1);
    return count;
}
#endif /* !NEXUS_HOST_SIM */

/* ------------------------- public API ----------------------------------- */
void save_manager_init(const char *game_id) {
    memset(&s_sm, 0, sizeof(s_sm));
    s_scan_timer = 0;
    if (game_id && game_id[0] && strcmp(game_id, "UNKNOWN") != 0) {
        strncpy(s_sm.game_id, game_id, SM_GAMEID_LEN - 1);
        s_sm.game_id[SM_GAMEID_LEN - 1] = '\0';
        s_sm.has_game = 1;
    }
}

void save_manager_set_enabled(int on) { s_enabled = on ? 1 : 0; }
int  save_manager_is_enabled(void)   { return s_enabled; }

int save_manager_backup_count(void)  { return (int)s_sm.backup_count; }
const char *save_manager_last_game(void) { return s_sm.game_id; }

/* One scan+backup pass. Called ONLY from worker thread, ~every 60 s. */
int save_manager_poll(void) {
#ifndef NEXUS_HOST_SIM
    if (!s_enabled || !s_sm.has_game) return 0;

    s_sm.clock_s += SAVE_MGR_SCAN_PERIOD; /* poll cadence = 60 s */

    int live = sm_scan_live();
    if (live < 0) return 0; /* no SAVEDATA dir yet */

    /* Refresh CRC/size of known files, detect new ones */
    int new_count = 0;
    int backed_up = 0;
    for (int i = 0; i < live; i++) {
        SmFile *f = &s_sm.files[i];
        char path[SM_PATH_LEN];
        sm_savedata_dir(path, sizeof(path), s_sm.game_id);
        size_t dl = strlen(path);
        snprintf(path + dl, sizeof(path) - dl, "/%s", f->name);

        int sz = sm_file_size(path);
        if (sz < 0) continue; /* vanished */
        uint32_t crc = sm_file_crc(path);
        if (crc == 0xFFFFFFFFu) continue;

        /* Keep entry only if it fits our static table (already capped) */
        new_count++;

        /* Backup decision: changed CRC AND >= 5 min since last backup */
        int changed = (f->crc != crc) || (f->size != (uint32_t)sz);
        uint32_t age = s_sm.clock_s - f->last_bak_s;
        if (changed && (f->crc != 0 || f->size != 0) &&
            age >= SAVE_MGR_MIN_BACKUP_S) {
            uint32_t slot = s_sm.write_idx;
            char dst[SM_PATH_LEN * 2];
            sm_slot_file(dst, sizeof(dst), s_sm.game_id, slot, f->name);
            if (sm_copy_file(path, dst) == 0) {
                s_sm.write_idx = (slot + 1) % SAVE_MGR_RING_SLOTS;
                s_sm.backup_count++;
                f->crc = crc;
                f->size = (uint32_t)sz;
                f->last_bak_s = s_sm.clock_s;
                backed_up++;
                continue;
            }
        }
        /* Update metadata even without backup (first sighting) */
        f->crc = crc;
        f->size = (uint32_t)sz;
        if (f->last_bak_s == 0) f->last_bak_s = s_sm.clock_s;
    }
    s_sm.file_count = new_count;
    return backed_up;
#else
    return 0;
#endif
}

int save_manager_restore_last(void) {
#ifndef NEXUS_HOST_SIM
    if (!s_sm.has_game) return -1;

    /* Find the newest existing slot (walk ring backwards from write_idx-1) */
    for (uint32_t k = 0; k < SAVE_MGR_RING_SLOTS; k++) {
        uint32_t slot = (s_sm.write_idx + SAVE_MGR_RING_SLOTS - 1 - k) %
                        SAVE_MGR_RING_SLOTS;
        char slot_dir[SM_PATH_LEN];
        sm_slot_dir(slot_dir, sizeof(slot_dir), s_sm.game_id, slot);

        u32 k1 = pspSdkSetK1(0);
        SceIoDirent de;
        int fd = sceIoDopen(slot_dir);
        if (fd < 0) { pspSdkSetK1(k1); continue; }

        int restored = 0;
        for (;;) {
            memset(&de, 0, sizeof(de));
            if (sceIoDread(fd, &de) <= 0) break;
            const char *nm = de.d_name;
            if (!nm || !nm[0] || nm[0] == '.' ||
                (de.d_stat.st_attr & PSP_ATTR_DIR)) continue;
            char src[SM_PATH_LEN * 2], dst[SM_PATH_LEN * 2];
            sm_slot_file(src, sizeof(src), s_sm.game_id, slot, nm);
            sm_savedata_dir(dst, sizeof(dst), s_sm.game_id);
            size_t dl = strlen(dst);
            snprintf(dst + dl, sizeof(dst) - dl, "/%s", nm);
            if (sm_copy_file(src, dst) == 0) restored++;
        }
        sceIoDclose(fd);
        pspSdkSetK1(k1);
        if (restored > 0) return 0;
    }
    return -1;
#else
    return -1;
#endif
}