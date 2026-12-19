#ifndef NEXUS_SAVE_MANAGER_H
#define NEXUS_SAVE_MANAGER_H

#include <stdint.h>

/* Smart Save Manager (VOL14 Part 4 / VOL11 sec 2.2 AUTO-CHECKPOINT)
 * "Time machine" for game saves:
 *  - scans ms0:/PSP/SAVEDATA/<GAME_ID>/ every 60 s (worker thread ONLY!)
 *  - CRC of first 4 KB of every file; on change -> copy into a ring of 3
 *    slots under ms0:/seplugins/nexus_saves/<GAME_ID>/slot_0..2/
 *  - RESTORE LAST SAVE rolls the newest slot back over the live file.
 *
 * HARD RULES:
 *  - ALL disk I/O happens inside save_manager_poll() which is called ONLY
 *    from the worker thread in main.c. NEVER from display/ctrl/audio hooks.
 *  - Static 16 KB I/O buffer lives in .bss (zero kernel-stack pressure).
 *  - pspSdkSetK1(0) wraps every kernel I/O call.
 */

#define SAVE_MGR_RING_SLOTS   3
#define SAVE_MGR_CRC_BYTES    4096   /* CRC covers first 4 KB of a file */
#define SAVE_MGR_SCAN_PERIOD  60     /* seconds between scans */
#define SAVE_MGR_MIN_BACKUP_S 300    /* >= 5 min since last backup per file */

void save_manager_init(const char *game_id);
void save_manager_set_enabled(int on);
int  save_manager_is_enabled(void);

/* Call from the worker main loop ~every second. Returns 1 when a new
 * checkpoint was written (so UI can toast). NEVER blocks > a few ms. */
int  save_manager_poll(void);

/* Restore newest checkpoint over the live save. Returns:
 *  0 = restored, -1 = nothing to restore, -2 = I/O error */
int  save_manager_restore_last(void);

/* Diagnostics for the SYS menu */
int          save_manager_backup_count(void);
const char  *save_manager_last_game(void);

#endif /* NEXUS_SAVE_MANAGER_H */