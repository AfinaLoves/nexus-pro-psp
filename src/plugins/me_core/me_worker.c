#include "me_core.h"
#ifdef ME_WITH_AUDIO
#include "../audio/audio_dsp.h"
#endif
/* Linked separately at ME_IMAGE_BASE. No PRX addresses, imports or gp data. */
void me_worker_main(volatile MeMailbox *m) {
    uint32_t seen=0;
    m->ready=1;
    __asm__ volatile("sync" ::: "memory");
    for (;;) {
        uint32_t seq=m->sequence;
        int result=ME_ERR_JOB;
        if (!seq || seq==seen) continue;
        __asm__ volatile("sync" ::: "memory");
        if (m->command==ME_JOB_PING) result=ME_OK;
#ifdef ME_WITH_AUDIO
        else if (m->command==ME_JOB_AUDIO_DSP) {
            volatile AudioMeJob *job=(volatile AudioMeJob *)(uintptr_t)m->payload;
            AudioDspState *state=(AudioDspState *)0x80020000U;
            int16_t *pcm=(int16_t *)0x80024000U;
            AudioDspParams params;
            unsigned i, bytes=job->frames*job->channels*2;
            if (job->frames<=AUDIO_MAX_FRAMES && (job->channels==1 || job->channels==2)
                    && job->stream<AUDIO_STREAMS) {
                const volatile unsigned char *src=(const volatile unsigned char *)(uintptr_t)job->state_in;
                unsigned char *dst=(unsigned char *)state;
                for (i=0;i<sizeof(*state);++i) dst[i]=src[i];
                src=(const volatile unsigned char *)(uintptr_t)job->pcm;
                dst=(unsigned char *)pcm;
                for (i=0;i<bytes;++i) dst[i]=src[i];
                params.preset=job->params.preset; params.gain=job->params.gain;
                params.depth=job->params.depth; params.bass=job->params.bass;
                params.drc=job->params.drc;
                audio_dsp_process(state, pcm, job->frames, job->channels, job->stream, &params);
                /* Commit into a separate transaction state. CPU keeps the old state
                   until completion; timeout can discard a partially copied result. */
                volatile unsigned char *out=(volatile unsigned char *)(uintptr_t)job->state_out;
                src=(unsigned char *)state;
                for (i=0;i<sizeof(*state);++i) out[i]=src[i];
                out=(volatile unsigned char *)(uintptr_t)job->pcm;
                src=(unsigned char *)pcm;
                for (i=0;i<bytes;++i) out[i]=src[i];
                result=ME_OK;
            }
        }
#endif
        m->result=result;
        ++m->heartbeat;
        ++m->jobs_done;
        seen=seq;
        __asm__ volatile("sync" ::: "memory");
        m->completion=seq;
        __asm__ volatile("sync" ::: "memory");
    }
}
