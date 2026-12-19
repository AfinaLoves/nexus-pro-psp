#include "../../core/bridge_internal.h"
#include "playtime.h"
#include "../../core/config.h"
#include <stdio.h>
#include <string.h>

#ifndef NEXUS_HOST_SIM
#include <pspkernel.h>
#include <pspiofilemgr.h>
#include <pspsdk.h>
#endif

typedef struct {
    char     game_id[12];
    uint32_t total_sec;
    uint32_t xp;          /* +1 XP per 60s of play (v2) */
} PlaytimeEntry;

typedef struct {
    uint32_t      magic;    /* 0x5450584E "NXPT" */
    uint32_t      version;  /* 2 */
    uint32_t      count;
    uint32_t      crc32;
    uint32_t      total_xp; /* NEXUS LEAGUE profile XP (all games + VSH) */
    uint32_t      vsh_sec;  /* XMB / VSH lifetime playtime */
    PlaytimeEntry entries[PLAYTIME_MAX_GAMES];
} PlaytimeFile;

#define PLAYTIME_MAGIC   0x5450584Eu
#define PLAYTIME_VERSION 2u

/* NEXUS LEAGUE ranks (VOL11 sec 2.1): 1 XP = 60s of play */
#define XP_RANK_RUNNER      600u    /* 10 h  */
#define XP_RANK_HACKER     3600u    /* 60 h  */
#define XP_RANK_CYBER      18000u   /* 300 h */
#define XP_RANK_LEGEND     60000u   /* 1000 h */
#define XP_PER_LEVEL        600u    /* 1 level per 10 h */

static PlaytimeFile s_pt_db;
static int s_cur_idx = -1;
static int s_is_vsh = 1;
static int s_dirty = 0;
static uint32_t s_unsaved_sec = 0;

static uint32_t pt_crc32(const void *data, size_t len) {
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

/* CRC covers entries + league fields (total_xp / vsh_sec) */
static uint32_t pt_crc_full(const PlaytimeFile *f) {
    uint32_t c1 = pt_crc32(f->entries, sizeof(f->entries));
    uint32_t c2 = pt_crc32(&f->total_xp, sizeof(f->total_xp) + sizeof(f->vsh_sec));
    return c1 ^ c2;
}

static int find_or_add_game(const char *gid) {
    if (!gid || !gid[0] || strcmp(gid, "UNKNOWN") == 0 || strcmp(gid, "XMB / VSH") == 0) return -1;
    uint32_t cnt = s_pt_db.count;
    if (cnt > PLAYTIME_MAX_GAMES) cnt = PLAYTIME_MAX_GAMES;
    for (uint32_t i = 0; i < cnt; i++) {
        if (strncmp(s_pt_db.entries[i].game_id, gid, 11) == 0) {
            return (int)i;
        }
    }
    if (cnt < PLAYTIME_MAX_GAMES) {
        memset(&s_pt_db.entries[cnt], 0, sizeof(PlaytimeEntry));
        strncpy(s_pt_db.entries[cnt].game_id, gid, 11);
        s_pt_db.entries[cnt].game_id[11] = '\0';
        s_pt_db.entries[cnt].total_sec = 0;
        s_pt_db.entries[cnt].xp = 0;
        s_pt_db.count = cnt + 1;
        return (int)cnt;
    }
    return -1;
}

void playtime_init(int is_vsh, const char *game_id) {
    s_is_vsh = is_vsh ? 1 : 0;
    s_cur_idx = -1;
    s_dirty = 0;
    s_unsaved_sec = 0;
    memset(&s_pt_db, 0, sizeof(s_pt_db));
    s_pt_db.magic = PLAYTIME_MAGIC;
    s_pt_db.version = PLAYTIME_VERSION;

#ifndef NEXUS_HOST_SIM
    PlaytimeFile s_pt_tmp;
    u32 k1 = pspSdkSetK1(0);
    SceUID fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_playtime.bin" : NEXUS_PLAYTIME_BIN, PSP_O_RDONLY, 0);
    if (fd >= 0) {
        int n = sceIoRead(fd, &s_pt_tmp, sizeof(s_pt_tmp));
        sceIoClose(fd);
        if (n == (int)sizeof(s_pt_tmp) &&
            s_pt_tmp.magic == PLAYTIME_MAGIC &&
            s_pt_tmp.count <= PLAYTIME_MAX_GAMES) {
            if (s_pt_tmp.version == PLAYTIME_VERSION) {
                /* v2 file: verify full CRC */
                if (s_pt_tmp.crc32 == pt_crc_full(&s_pt_tmp)) {
                    memcpy(&s_pt_db, &s_pt_tmp, sizeof(s_pt_db));
                }
            } else if (s_pt_tmp.version == 1u) {
                /* v1 -> v2 migration: derive XP from lifetime seconds */
                memcpy(&s_pt_db, &s_pt_tmp, sizeof(s_pt_db));
                s_pt_db.version = PLAYTIME_VERSION;
                s_pt_db.total_xp = 0;
                s_pt_db.vsh_sec = 0;
                uint32_t cnt = s_pt_db.count;
                if (cnt > PLAYTIME_MAX_GAMES) cnt = PLAYTIME_MAX_GAMES;
                for (uint32_t i = 0; i < cnt; i++) {
                    s_pt_db.entries[i].xp = s_pt_db.entries[i].total_sec / 60u;
                    s_pt_db.total_xp += s_pt_db.entries[i].xp;
                }
                s_pt_db.crc32 = pt_crc_full(&s_pt_db);
                s_dirty = 1; /* persist migrated v2 immediately on next save */
            }
        }
    }
    pspSdkSetK1(k1);
#endif

    if (!s_is_vsh && game_id) {
        s_cur_idx = find_or_add_game(game_id);
    }
}

int playtime_save(void) {
#ifndef NEXUS_HOST_SIM
    if (!s_dirty || !nexus_module_enabled(NEXUS_MOD_PLAYTIME)) return 0;
    s_pt_db.magic   = PLAYTIME_MAGIC;
    s_pt_db.version = PLAYTIME_VERSION;
    s_pt_db.crc32   = pt_crc_full(&s_pt_db);

    u32 k1 = pspSdkSetK1(0);
    SceUID fd = sceIoOpen(nexus_storage()[0]=='e' ? "ef0:/seplugins/nexus_playtime.bin" : NEXUS_PLAYTIME_BIN, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
    if (fd < 0) {
        pspSdkSetK1(k1);
        return -1;
    }
    int w = sceIoWrite(fd, &s_pt_db, sizeof(s_pt_db));
    sceIoClose(fd);
    pspSdkSetK1(k1);
    if (w == (int)sizeof(s_pt_db)) {
        s_dirty = 0;
        s_unsaved_sec = 0;
        return 0;
    }
    return -2;
#else
    return 0;
#endif
}

void playtime_tick_1s(int is_paused) {
    if (!nexus_module_enabled(NEXUS_MOD_PLAYTIME)) return;
    if (is_paused) return;

    if (s_is_vsh) {
        /* XMB / VSH lifetime playtime + league XP (RAM only, no Disk I/O here!) */
        s_pt_db.vsh_sec++;
        s_dirty = 1;
        s_unsaved_sec++;
    } else if (s_cur_idx >= 0 && s_cur_idx < (int)PLAYTIME_MAX_GAMES) {
        PlaytimeEntry *e = &s_pt_db.entries[s_cur_idx];
        e->total_sec++;
        if ((e->total_sec % 60u) == 0u) {
            e->xp++;              /* NEXUS LEAGUE: +1 XP per minute of play */
            s_pt_db.total_xp++;
        }
        s_dirty = 1;
        s_unsaved_sec++;
    } else {
        return;
    }

    /* Automatic background save every 5 minutes so sudden power loss keeps all hours! */
    if (s_unsaved_sec >= PLAYTIME_AUTOSAVE_S) {
        playtime_save();
    }
}

uint32_t playtime_get_current_sec(void) {
    if (s_cur_idx >= 0 && s_cur_idx < (int)PLAYTIME_MAX_GAMES) {
        return s_pt_db.entries[s_cur_idx].total_sec;
    }
    return 0u;
}

uint32_t playtime_get_vsh_sec(void) {
    return s_pt_db.vsh_sec;
}

uint32_t playtime_get_total_xp(void) {
    return s_pt_db.total_xp;
}

int playtime_get_level(void) {
    uint32_t xp = s_pt_db.total_xp;
    uint32_t lvl = xp / XP_PER_LEVEL;
    if (lvl > 9999u) lvl = 9999u;
    return (int)(lvl + 1u);
}

const char *playtime_get_rank(void) {
    uint32_t xp = s_pt_db.total_xp;
    if (xp >= XP_RANK_LEGEND)  return "LEGEND";
    if (xp >= XP_RANK_CYBER)   return "CYBERNETIC";
    if (xp >= XP_RANK_HACKER)  return "HACKER";
    if (xp >= XP_RANK_RUNNER)  return "RUNNER";
    return "NOVICE";
}

void playtime_format_str(uint32_t total_sec, char *buf, int buf_len) {
    if (!buf || buf_len < 8) return;
    uint32_t days = total_sec / 86400u;
    uint32_t hrs  = (total_sec % 86400u) / 3600u;
    uint32_t mins = (total_sec % 3600u) / 60u;
    uint32_t secs = total_sec % 60u;
    if (days > 0u) {
        snprintf(buf, (size_t)buf_len, "%ud %02uh %02um %02us",
                 (unsigned)days, (unsigned)hrs, (unsigned)mins, (unsigned)secs);
    } else {
        snprintf(buf, (size_t)buf_len, "%02uh %02um %02us",
                 (unsigned)hrs, (unsigned)mins, (unsigned)secs);
    }
}