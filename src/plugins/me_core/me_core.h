#ifndef NEXUS_ME_CORE_H
#define NEXUS_ME_CORE_H
#include <stdint.h>
#include <stddef.h>
typedef enum { ME_MODE_OFF, ME_MODE_AUTO_SAFE, ME_MODE_FORCE } MeMode;
typedef enum { ME_STATE_OFF, ME_STATE_ACTIVE, ME_STATE_YIELDED_GAME,
               ME_STATE_UNAVAILABLE, ME_STATE_FAULT, ME_STATE_SUSPENDED } MeState;
enum { ME_JOB_NONE, ME_JOB_PING, ME_JOB_AUDIO_DSP, ME_JOB_SCREENSHOT, ME_JOB_MUSIC };
enum { ME_OK=0, ME_ERR_BUSY=-1, ME_ERR_TIMEOUT=-2, ME_ERR_UNAVAILABLE=-3,
       ME_ERR_JOB=-4 };
#define ME_AUDIO_TIMEOUT_US 1200U
#define ME_STACK_TOP 0x801FF000U
#define ME_IMAGE_BASE 0x80010000U
#define ME_UNCACHED(p) (((uintptr_t)(p) & 0x1FFFFFFFU) | 0xA0000000U)
/* One cache line. Only sequence is the request publication; completion is last. */
typedef struct __attribute__((aligned(64))) {
    volatile uint32_t sequence, completion, command, payload;
    volatile uint32_t heartbeat, jobs_done, ready;
    volatile int32_t result;
    uint32_t reserved[8];
} MeMailbox;
typedef struct { MeMode mode; MeState state; uint32_t jobs_done, heartbeat, timeouts; } MeStatus;
int me_core_init(MeMode mode);
void me_core_poll(void);
void me_core_shutdown(void);
void me_core_set_mode(MeMode mode);
int me_core_submit_job(unsigned command, void *payload, unsigned timeout_us);
void me_core_get_status(MeStatus *status);
const char *me_core_state_name(MeState state);
const char *me_core_mode_name(MeMode mode);
int me_core_cfw_available(void);
/* Pure policy, also exercised by the host suite. */
MeState me_policy_target(MeMode mode, int available, int suspended, int fault,
                         int busy, int force_allowed);
int me_policy_is_owner(const char *name);
int me_mailbox_complete(const volatile MeMailbox *mailbox, uint32_t sequence);
int me_deadline_expired(uint32_t start, uint32_t now, uint32_t budget);
#endif
