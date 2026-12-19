#ifndef NEXUS_GALLERY_PRO_H
#define NEXUS_GALLERY_PRO_H

#include <stdint.h>

/* Built-in screenshot gallery (ms0: / ef0: PICTURE, BMP viewer).
 * ZERO sceIo* calls in render/input hooks: all disk I/O runs exclusively
 * in gallery_tick() on the background worker thread -> zero deadlocks. */

void gallery_open(void);          /* request async scan & open viewer */
void gallery_close(void);         /* leave viewer & release RAM */
int  gallery_is_open(void);       /* 1 while viewer active */
void gallery_next(void);          /* request next image */
void gallery_prev(void);          /* request previous image */
void gallery_delete_current(void);/* request async delete + rescan */
void gallery_tick(void);          /* worker thread ONLY: performs disk I/O */
void gallery_render(void);        /* render hook ONLY: pure RAM->VRAM blit */

#endif
