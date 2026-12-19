#include "../client.h"

#ifndef PSP_ATTR_DIR
#define PSP_ATTR_DIR 0x10
#endif

#define SM_GAMEID_LEN   12
#define SM_PATH_LEN     96
#define SM_MAX_FILES    32
#define SM_NAME_LEN     32
#define SM_RING_SLOTS   3
#define SM_CRC_BYTES    4096
#define SM_SCAN_PERIOD  60
#define SM_MIN_BACKUP_S 300

typedef struct {
    char     name[SM_NAME_LEN];
    uint32_t crc;
    uint32_t size;
    uint32_t last_bak_s;
} SmFile;

typedef struct {
    char     game_id[SM_GAMEID_LEN];
    char     save_folder[48];
    SmFile   files[SM_MAX_FILES];
    int      file_count;
    uint32_t write_idx;
    uint32_t backup_count;
    uint32_t clock_s;
    int      has_game;
} SmState;

static SmState s_sm;
static volatile int s_enabled = 1;
static volatile int s_run = 1;
static volatile int s_force_poll = 0;
static SceUID s_thid = -1;

static const char *storage_root(void) {
    return nx_runtime2 ? nx_runtime2->get_storage() : "ms0:";
}

static uint32_t sm_crc32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return ~crc;
}

static void sm_mkdir_p(const char *path) {
    char tmp[SM_PATH_LEN * 2];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof(tmp)) return;
    memcpy(tmp, path, n + 1);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (p > tmp && p[-1] != ':') sceIoMkdir(tmp, 0777);
            *p = '/';
        }
    }
    sceIoMkdir(tmp, 0777);
}

static void sm_resolve_save_folder(void) {
    if (s_sm.save_folder[0]) return;
    char dir[SM_PATH_LEN];
    snprintf(dir, sizeof(dir), "%s/PSP/SAVEDATA/%s", storage_root(), s_sm.game_id);
    int fd = sceIoDopen(dir);
    if (fd >= 0) {
        sceIoDclose(fd);
        snprintf(s_sm.save_folder, sizeof(s_sm.save_folder), "%s", s_sm.game_id);
        return;
    }
    snprintf(dir, sizeof(dir), "%s/PSP/SAVEDATA", storage_root());
    fd = sceIoDopen(dir);
    if (fd < 0) return;
    size_t glen = strlen(s_sm.game_id);
    SceIoDirent de;
    for (;;) {
        memset(&de, 0, sizeof(de));
        if (sceIoDread(fd, &de) <= 0) break;
        if (de.d_name[0] == '.' || !(de.d_stat.st_attr & PSP_ATTR_DIR)) continue;
        if (glen > 0 && strncmp(de.d_name, s_sm.game_id, glen) == 0) {
            snprintf(s_sm.save_folder, sizeof(s_sm.save_folder), "%.47s", de.d_name);
            break;
        }
    }
    sceIoDclose(fd);
}

static void sm_savedata_dir(char *out, int len, const char *gid) {
    sm_resolve_save_folder();
    const char *folder = s_sm.save_folder[0] ? s_sm.save_folder : gid;
    snprintf(out, (size_t)len, "%s/PSP/SAVEDATA/%s", storage_root(), folder);
}
static void sm_slot_dir(char *out, int len, const char *gid, uint32_t slot) {
    snprintf(out, (size_t)len, "%s/seplugins/nexus_saves/%s/slot_%lu",
             storage_root(), gid, (unsigned long)slot);
}
static void sm_slot_file(char *out, int len, const char *gid, uint32_t slot, const char *fn) {
    snprintf(out, (size_t)len, "%s/seplugins/nexus_saves/%s/slot_%lu/%s",
             storage_root(), gid, (unsigned long)slot, fn);
}

static uint8_t s_io_buf[SM_CRC_BYTES];

static __attribute__((noinline)) int sm_copy_file(const char *src, const char *dst) {
    SceUID fd_in = sceIoOpen(src, PSP_O_RDONLY, 0);
    if (fd_in < 0) return -1;
    char dir[SM_PATH_LEN * 2];
    size_t n = strlen(dst);
    if (n < sizeof(dir)) {
        memcpy(dir, dst, n + 1);
        char *slash = strrchr(dir, '/');
        if (slash) {
            *slash = '\0';
            sm_mkdir_p(dir);
        }
    }
    SceUID fd_out = sceIoOpen(dst, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd_out < 0) { sceIoClose(fd_in); return -2; }
    int rc = 0;
    for (;;) {
        int rd = sceIoRead(fd_in, s_io_buf, sizeof(s_io_buf));
        if (rd < 0) { rc = -3; break; }
        if (rd == 0) break;
        if (sceIoWrite(fd_out, s_io_buf, (size_t)rd) != rd) { rc = -3; break; }
    }
    sceIoClose(fd_in);
    sceIoClose(fd_out);
    return rc;
}

static __attribute__((noinline)) uint32_t sm_file_crc(const char *path) {
    SceUID fd = sceIoOpen(path, PSP_O_RDONLY, 0);
    if (fd < 0) return 0xFFFFFFFFu;
    int rd = sceIoRead(fd, s_io_buf, SM_CRC_BYTES);
    sceIoClose(fd);
    if (rd < 0) return 0xFFFFFFFFu;
    return rd ? sm_crc32(s_io_buf, (size_t)rd) : 0;
}

static int sm_file_size(const char *path) {
    SceIoStat st;
    return sceIoGetstat(path, &st) == 0 ? (int)st.st_size : -1;
}

static int sm_scan_live(void) {
    char dir[SM_PATH_LEN];
    sm_savedata_dir(dir, sizeof(dir), s_sm.game_id);
    SceIoDirent de;
    int fd = sceIoDopen(dir);
    if (fd < 0) return -1;
    int count = 0;
    while (count < SM_MAX_FILES) {
        memset(&de, 0, sizeof(de));
        if (sceIoDread(fd, &de) <= 0) break;
        const char *nm = de.d_name;
        if (!nm || !nm[0] || nm[0] == '.' || (de.d_stat.st_attr & PSP_ATTR_DIR)) continue;
        strncpy(s_sm.files[count].name, nm, SM_NAME_LEN - 1);
        s_sm.files[count].name[SM_NAME_LEN - 1] = '\0';
        count++;
    }
    sceIoDclose(fd);
    return count;
}

static int sm_poll(int force) {
    if ((!s_enabled && !force) || !s_sm.has_game) return 0;
    s_sm.clock_s += SM_SCAN_PERIOD;
    int live = sm_scan_live();
    if (live < 0) return 0;
    int new_count = 0, backed_up = 0;
    uint32_t slot = s_sm.write_idx;
    for (int i = 0; i < live; i++) {
        SmFile *f = &s_sm.files[i];
        char path[SM_PATH_LEN];
        sm_savedata_dir(path, sizeof(path), s_sm.game_id);
        size_t dl = strlen(path);
        snprintf(path + dl, sizeof(path) - dl, "/%s", f->name);
        int sz = sm_file_size(path);
        if (sz < 0) continue;
        uint32_t crc = sm_file_crc(path);
        if (crc == 0xFFFFFFFFu) continue;
        new_count++;
        int changed = (f->crc != crc) || (f->size != (uint32_t)sz);
        uint32_t age = s_sm.clock_s - f->last_bak_s;
        if (force || (changed && (f->crc != 0 || f->size != 0) && age >= SM_MIN_BACKUP_S)) {
            char dst[SM_PATH_LEN * 2];
            sm_slot_file(dst, sizeof(dst), s_sm.game_id, slot, f->name);
            if (sm_copy_file(path, dst) == 0) {
                f->crc = crc; f->size = (uint32_t)sz; f->last_bak_s = s_sm.clock_s;
                backed_up++;
                continue;
            }
        }
        f->crc = crc; f->size = (uint32_t)sz;
        if (!f->last_bak_s) f->last_bak_s = s_sm.clock_s;
    }
    if (backed_up > 0) {
        s_sm.write_idx = (slot + 1) % SM_RING_SLOTS;
        s_sm.backup_count++;
    }
    s_sm.file_count = new_count;
    return backed_up;
}

static int sm_restore_last(void) {
    if (!s_sm.has_game) return -1;
    for (uint32_t k = 0; k < SM_RING_SLOTS; k++) {
        uint32_t slot = (s_sm.write_idx + SM_RING_SLOTS - 1 - k) % SM_RING_SLOTS;
        char slot_dir[SM_PATH_LEN];
        sm_slot_dir(slot_dir, sizeof(slot_dir), s_sm.game_id, slot);
        SceIoDirent de;
        int fd = sceIoDopen(slot_dir);
        if (fd < 0) continue;
        int restored = 0, io_err = 0;
        for (;;) {
            memset(&de, 0, sizeof(de));
            if (sceIoDread(fd, &de) <= 0) break;
            const char *nm = de.d_name;
            if (!nm || !nm[0] || nm[0] == '.' || (de.d_stat.st_attr & PSP_ATTR_DIR)) continue;
            char src[SM_PATH_LEN * 2], dst[SM_PATH_LEN * 2];
            sm_slot_file(src, sizeof(src), s_sm.game_id, slot, nm);
            sm_savedata_dir(dst, sizeof(dst), s_sm.game_id);
            size_t dl = strlen(dst);
            snprintf(dst + dl, sizeof(dst) - dl, "/%s", nm);
            if (sm_copy_file(src, dst) == 0) restored++;
            else io_err++;
        }
        sceIoDclose(fd);
        if (restored > 0) return io_err ? -2 : 0;
        if (io_err > 0) return -2;
    }
    return -1;
}

static int worker_th(SceSize args, void *argp) {
    (void)args; (void)argp;
    int sec = 0;
    while (s_run) {
        sceKernelDelayThread(1000000);
        if (!s_run) break;
        if (nx_paused()) continue;
        if (s_force_poll || (s_enabled && ++sec >= SM_SCAN_PERIOD)) {
            int forced = s_force_poll;
            s_force_poll = 0;
            sec = 0;
            int res = sm_poll(forced);
            if (res > 0) {
                nx_toast("AUTO-BACKUP", "Save checkpoint saved", 0xFF55FF55u);
            } else if (forced) {
                nx_toast("SAVE MGR", "No saves found for game", 0xFF5555FFu);
            }
        }
    }
    return 0;
}

static int panel_action(int row, int action, int lang, char *l, unsigned z, char *v, unsigned m) {
    if (row == 0) {
        if (action == NX_PANEL_PREV || action == NX_PANEL_NEXT || action == NX_PANEL_APPLY)
            s_enabled = !s_enabled;
        snprintf(l, z, "%s", NX_TEXT(lang, "Auto-Backup", "Автобэкап", "自動保存"));
        snprintf(v, m, "%s", s_enabled ? "ON (5m)" : "OFF");
    } else if (row == 1) {
        snprintf(l, z, "%s", NX_TEXT(lang, "Checkpoints", "Чекпойнты", "保存数"));
        snprintf(v, m, "%u (%s)", (unsigned)s_sm.backup_count, s_sm.has_game ? s_sm.game_id : "N/A");
    } else if (row == 2) {
        if (action == NX_PANEL_APPLY) {
            s_force_poll = 1;
            nx_toast("SAVE MGR", NX_TEXT(lang, "Backup scheduled", "Бэкап запущен", "保存中"), 0xFF00FFFFu);
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Backup Now", "Снять копию", "今すぐ保存"));
        snprintf(v, m, "[X]");
    } else {
        if (action == NX_PANEL_APPLY) {
            int rc = sm_restore_last();
            nx_toast("RESTORE SAVE",
                rc == 0 ? NX_TEXT(lang, "Restored!", "Откат выполнен!", "復元完了")
                        : NX_TEXT(lang, "No checkpoint", "Нет копий", "データなし"),
                rc == 0 ? 0xFF55FF55u : 0xFF5555FFu);
        }
        snprintf(l, z, "%s", NX_TEXT(lang, "Restore Last", "Откат сейва", "復元"));
        snprintf(v, m, "[X]");
    }
    return 0;
}

static int plugin_start(void) {
    if (!nx_runtime2) return -1;
    memset(&s_sm, 0, sizeof(s_sm));
    const char *gid = nx_game_id();
    if (gid && gid[0] && strcmp(gid, "UNKNOWN") != 0 && strcmp(gid, "NONE") != 0) {
        strncpy(s_sm.game_id, gid, SM_GAMEID_LEN - 1);
        s_sm.has_game = 1;
    }
    s_run = 1;
    s_thid = sceKernelCreateThread("nexus_saves_th", worker_th, 0x38, 0x3000, 0, NULL);
    if (s_thid < 0) return s_thid;
    if (sceKernelStartThread(s_thid, 0, NULL) < 0) {
        sceKernelDeleteThread(s_thid);
        s_thid = -1;
        return -1;
    }
    return 0;
}

static int plugin_stop(void) {
    s_run = 0;
    return nx_stop_thread(&s_thid);
}

NX_PLUGIN("NexusSaves", "Save Manager", 4, NX_GAME)
