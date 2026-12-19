#ifndef NEXUS_SCREENSHOT_PRO_H
#define NEXUS_SCREENSHOT_PRO_H

#include <stdint.h>

/* Request a safe BMP screenshot from paused menu (handled by worker thread) */
void screenshot_pro_request(void);
int  screenshot_pro_consume_request(void);

/* Capture active framebuffer to ms0:/PICTURE/NEXUS_XXXX.bmp (ZERO malloc) */
int  screenshot_pro_capture(const void *vram, int stride, int pixelformat, char *out_name, int out_sz);

#endif /* NEXUS_SCREENSHOT_PRO_H */
