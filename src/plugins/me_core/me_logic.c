#include "me_core.h"
static int same(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
int me_policy_is_owner(const char *name) {
    static const char *const owners[] = {"sceMpeg", "sceMpeg_library", "sceAudiocodec",
        "sceAtrac3plus", "sceMp3", "sceAvcodec", "sceVideocodec", "NexusCalibrator",
        "NexusCalibration", "sceMeCodecWrapper"};
    unsigned i;
    if (!name) return 0;
    for (i=0; i<sizeof(owners)/sizeof(owners[0]); ++i)
        if (same(name, owners[i])) return 1;
    return 0;
}
MeState me_policy_target(MeMode mode, int available, int suspended, int fault,
                         int busy, int force_allowed) {
    if (!available) return ME_STATE_UNAVAILABLE;
    if (mode == ME_MODE_OFF) return ME_STATE_OFF;
    if (suspended) return ME_STATE_SUSPENDED;
    if (fault) return ME_STATE_FAULT;
    if (busy && (mode != ME_MODE_FORCE || !force_allowed)) return ME_STATE_YIELDED_GAME;
    if (mode == ME_MODE_FORCE && !force_allowed) return ME_STATE_YIELDED_GAME;
    return ME_STATE_ACTIVE;
}
int me_mailbox_complete(const volatile MeMailbox *m, uint32_t sequence) {
    return sequence != 0 && m->completion == sequence;
}
int me_deadline_expired(uint32_t start, uint32_t now, uint32_t budget) {
    return (uint32_t)(now-start) >= budget;
}
const char *me_core_mode_name(MeMode mode) {
    return mode == ME_MODE_OFF ? "OFF" : mode == ME_MODE_FORCE ? "FORCE" : "AUTO";
}
const char *me_core_state_name(MeState state) {
    switch (state) {
    case ME_STATE_ACTIVE: return "ACTIVE";
    case ME_STATE_YIELDED_GAME: return "YIELDED";
    case ME_STATE_UNAVAILABLE: return "N/A";
    case ME_STATE_FAULT: return "FAULT";
    case ME_STATE_SUSPENDED: return "SLEEP";
    default: return "OFF";
    }
}
