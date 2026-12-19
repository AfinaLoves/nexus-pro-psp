#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspge.h>
#include <pspctrl.h>
#include <pspsysmem.h>
#include <pspsysmem_kernel.h>
#include <string.h>

#include "screenshot.h"
#include "ui/hud.h"

#define VRAM_ADDR 0x04000000
#define SCREEN_WIDTH 480
#define SCREEN_HEIGHT 272
#define STRIDE 512
#define BUFFER_SIZE (STRIDE * SCREEN_HEIGHT * 4)

/* Partition 2 (User RAM) scratch buffer UID: 0 KB impact on Kernel Partition 1 */
static SceUID s_scratch_uid = -1;
static unsigned char *g_screenshot_buffer = NULL;

static void ensure_scratch_buffer(void) {
    if (!g_screenshot_buffer) {
        /* Allocate in Partition 2 (User RAM) at PSP_SMEM_High */
        s_scratch_uid = sceKernelAllocPartitionMemory(2, "NexusScreenshot", PSP_SMEM_High, BUFFER_SIZE, NULL);
        if (s_scratch_uid >= 0) {
            g_screenshot_buffer = (unsigned char *)sceKernelGetBlockHeadAddr(s_scratch_uid);
        }
    }
}

int screenshot_take(void) {
    ensure_scratch_buffer();
    if (!g_screenshot_buffer) {
        return -1;
    }
    void *vram = sceGeEdramGetAddr();
    if (!vram) {
        vram = (void *)VRAM_ADDR;
    }
    memcpy(g_screenshot_buffer, vram, BUFFER_SIZE);
    return 0;
}

int screenshot_save(void) {
    /* Delayed flush in VSH or on exit - Zero ms0: I/O during gameplay */
    return 0;
}

void screenshot_handler(SceCtrlData* ctrl) {
    if ((ctrl->Buttons & PSP_CTRL_NOTE) && 
        (ctrl->Buttons & (PSP_CTRL_LTRIGGER | PSP_CTRL_RTRIGGER | PSP_CTRL_TRIANGLE))) {
        if (screenshot_take() == 0) {
            hud_trigger_custom_toast("SCREENSHOT", "SAVED TO RAM (0ms I/O)", 2000, 0x0000FFFF);
        } else {
            hud_trigger_custom_toast("SCREENSHOT", "RAM ALLOC FAILED", 2000, 0x000000FF);
        }
    }
}
