#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include "me_core.h"
int main(void) {
    MeMailbox m={0};
    assert(sizeof(m)==64 && _Alignof(MeMailbox)==64);
    assert(ME_STACK_TOP<0x80200000U && ME_IMAGE_BASE>=0x80000000U);
    for(int mode=0;mode<3;++mode)
        assert(me_policy_target(mode,0,0,0,0,1)==ME_STATE_UNAVAILABLE);
    assert(me_policy_target(ME_MODE_OFF,1,0,0,0,0)==ME_STATE_OFF);
    assert(me_policy_target(ME_MODE_AUTO_SAFE,1,0,0,0,0)==ME_STATE_ACTIVE);
    assert(me_policy_target(ME_MODE_AUTO_SAFE,1,0,0,1,0)==ME_STATE_YIELDED_GAME);
    assert(me_policy_target(ME_MODE_AUTO_SAFE,1,1,0,0,0)==ME_STATE_SUSPENDED);
    assert(me_policy_target(ME_MODE_AUTO_SAFE,1,0,1,0,0)==ME_STATE_FAULT);
    assert(me_policy_target(ME_MODE_FORCE,1,0,0,1,0)==ME_STATE_YIELDED_GAME);
    assert(me_policy_target(ME_MODE_FORCE,1,0,0,1,1)==ME_STATE_ACTIVE);
    const char *names[]={"sceMpeg","sceMpeg_library","sceAudiocodec","sceAtrac3plus",
        "sceMp3","sceAvcodec","sceVideocodec","NexusCalibrator","NexusCalibration","sceMeCodecWrapper"};
    for(unsigned i=0;i<sizeof(names)/sizeof(names[0]);++i) assert(me_policy_is_owner(names[i]));
    assert(!me_policy_is_owner(NULL) && !me_policy_is_owner("sceAudio") && !me_policy_is_owner("sceMpeg2"));
    assert(!me_mailbox_complete(&m,0));
    for(uint32_t i=1;i<=1000;++i) {
        m.sequence=i; assert(!me_mailbox_complete(&m,i));
        m.command=ME_JOB_PING; ++m.heartbeat; ++m.jobs_done; m.completion=i;
        assert(me_mailbox_complete(&m,i));
        assert(!me_mailbox_complete(&m,i+1));
    }
    assert(m.jobs_done==1000 && m.heartbeat==1000);
    assert(!me_deadline_expired(100,1299,1200));
    assert(me_deadline_expired(100,1300,1200));
    assert(!me_deadline_expired(UINT32_MAX-500,698,1200));
    assert(me_deadline_expired(UINT32_MAX-500,699,1200));
    puts("ME policy/mailbox PASS: ownership, mode, suspend, timeout latch, sequence, timer wrap");
    return 0;
}
