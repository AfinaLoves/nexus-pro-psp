#pragma once

/* The panic latch lasts for this PRX session. Reclaiming the optional buffers
 * must not cause another round of allocations while a game is starting. */
void ram_budget_init(void);
void ram_budget_shutdown(void);
int ram_budget_tick(void);       /* worker only, 1 once to publish the alarm */
int ram_budget_low(void);
int ram_budget_model(void);      /* generation, e.g. 01g -> 1, Go -> 5 */
unsigned ram_budget_free(void);  /* largest contiguous user block in bytes */
unsigned ram_budget_free_part(int part);
void ram_budget_fail(int partition);

/* P1/P2 only. The caller owns *uid on success. */
void *ram_budget_alloc(int partition, const char *name, unsigned bytes, int *uid);
void ram_budget_release(int *uid);

static inline unsigned ram_user_reserve(int generation) {
    return (generation <= 1 ? 512u : 256u) * 1024u;
}

static inline int ram_fits(unsigned available, unsigned size, unsigned reserve) {
    return available >= reserve && size <= available - reserve;
}
