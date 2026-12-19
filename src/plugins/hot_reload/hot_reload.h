#ifndef NEXUS_HOT_RELOAD_H
#define NEXUS_HOT_RELOAD_H

typedef enum {
    HOT_RELOAD_CONFIG = 0,
    HOT_RELOAD_SUB_PRX = 1,
    HOT_RELOAD_RESTART_VSH = 2,
    HOT_RELOAD_RETUNE = 3,
    HOT_RELOAD_SUSPEND = 4,
    HOT_RELOAD_CALIBRATOR = 5,
    HOT_RELOAD_COUNT = 6
} HotReloadAction;

const char *hot_reload_action_name(int action);
int         hot_reload_execute(int action);
int         hot_reload_shutdown(void);

/* Acquire before reading any sub-PRX callback. Never hold a reference
 * across a blocking Sony syscall or an operation that initiates reload. */
int  hot_reload_enter(void);
void hot_reload_leave(void);
/* Only the worker acquires the writer gate; shutdown first joins it.
 * begin returns 0 after draining, or a negative error (gate restored). */
int  hot_reload_writer(void);
int  hot_reload_begin(void);
void hot_reload_end(void);
int  hot_reload_stop(int *uid, int *stopped);
int  hot_reload_start(const char *path, int *uid, int *stopped);

#endif
