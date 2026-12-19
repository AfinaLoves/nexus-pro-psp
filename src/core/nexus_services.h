#pragma once
#include "nexus_bridge.h"

/* Supplemental kernel service table, independently versioned. The six
 * NexusBridge v2 exports and both v2 structures remain unchanged. */
#define NX_SERVICES_NID 0x3FB5A879u
#define NX_SERVICES_VERSION 1u
typedef struct {
    int (*redirect)(const char *path,int flags,char *out,unsigned capacity);
    void (*opened)(const char *requested,int flags,int fd,int redirected);
    int (*read)(int fd,void *dst,unsigned size,int *result);
    void (*closed)(int fd);
    void (*present)(void);
} NexusIoCallbacks;
enum { NX_GE_START, NX_GE_DONE, NX_PRESENT, NX_DELAY, NX_VBLANK, NX_CLOCK };
typedef void (*NexusProbe)(unsigned event, unsigned us, unsigned ra, unsigned arg);
typedef struct {
    uint32_t size, version;
    const char *(*game_id)(void);
    int (*paused)(void);
    int (*push_pad)(unsigned buttons, int lx, int ly, unsigned ttl_ms);
    int (*set_io)(const NexusIoCallbacks *);
    int (*set_probe)(NexusProbe);
} NexusServices;
const NexusServices *nexus_ext_get_services(void);

/* v2 supplemental service table: exported on a separate NID so v1 sub-plugins
 * keep exact ABI compatibility without recompilation. */
#define NX_SERVICES_V2_NID 0x85ABFB55u
#define NX_SERVICES_V2_VERSION 2u

typedef struct {
    uint16_t frames;
    uint8_t stereo;
    uint8_t active;
    uint32_t reset_seq;
} NexusAudioMeta;

typedef struct {
    uint32_t size;
    void (*process)(int ch, void *buf, const NexusAudioMeta *meta);
} NexusAudioCallbacks;

typedef void (*NexusCtrlFilterFn)(unsigned *buttons, uint8_t *lx, uint8_t *ly, int vsh_or_paused);

typedef struct {
    uint32_t size;
    int (*is_busy)(void);
    int (*apply)(void *topaddr, int stride, int format, int draw);
    int (*is_active)(void);
    int (*release_ge)(void);
} NexusShaderCallbacks;

typedef struct {
    uint32_t size, version;
    const char *(*game_id)(void);
    int (*paused)(void);
    int (*push_pad)(unsigned buttons, int lx, int ly, unsigned ttl_ms);
    int (*set_io)(const NexusIoCallbacks *);
    int (*set_probe)(NexusProbe);
    int (*set_audio)(const NexusAudioCallbacks *);
    int (*get_audio_meta)(int ch, NexusAudioMeta *out);
    int (*set_ctrl_filter)(NexusCtrlFilterFn);
    int (*set_shader)(const NexusShaderCallbacks *);
    void *(*alloc_p2)(const char *name, unsigned bytes, int *uid);
    void (*free_p2)(int *uid);
    int (*get_lang)(void);
    const char *(*get_storage)(void);
} NexusServicesV2;
const NexusServicesV2 *nexus_ext_get_services_v2(void);

/* Translucent live BGM side drawer contract (registered by nexus_bgm.prx).
 * Runs live over the game/XMB without pausing background threads. */
#define NX_BGM_DRAWER_NID     0x09298312u
#define NX_BGM_VISIBLE_TRACKS 6

typedef struct {
    uint32_t size;
    uint8_t  playing;        /* 0=paused, 1=playing, 2=waiting/conflict */
    uint8_t  bgm_vol;        /* 0..100% */
    uint8_t  order_mode;     /* 0=Loop All, 1=Shuffle, 2=Repeat 1 */
    uint8_t  progress_pct;   /* 0..100% */
    uint16_t track_count;    /* total WAV/MP3 tracks in /MUSIC */
    uint16_t playing_idx;    /* active playing track index */
    uint16_t cursor_idx;     /* selected track index in list */
    uint16_t scroll_top;     /* top visible track index */
    uint16_t visible_count;  /* 0..NX_BGM_VISIBLE_TRACKS */
    char     names[NX_BGM_VISIBLE_TRACKS][28];
    char     cur_title[32];
} NexusBgmDrawerState;

enum {
    NX_BGM_ACT_OPEN = 0,
    NX_BGM_ACT_LIST_UP,
    NX_BGM_ACT_LIST_DOWN,
    NX_BGM_ACT_PLAY_CURSOR,
    NX_BGM_ACT_PLAY_PAUSE,
    NX_BGM_ACT_PREV_TRACK,
    NX_BGM_ACT_NEXT_TRACK,
    NX_BGM_ACT_VOL_DOWN,
    NX_BGM_ACT_VOL_UP,
    NX_BGM_ACT_ORDER_PREV,
    NX_BGM_ACT_ORDER_NEXT
};

typedef struct {
    uint32_t size;
    int (*get_state)(NexusBgmDrawerState *out);
    int (*action)(int act);
} NexusBgmDrawer;

int nexus_ext_register_bgm_drawer(const NexusBgmDrawer *drawer);
