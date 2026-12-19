#include "screenshot_pro.h"
#include "../../ui/renderer.h"

#ifndef NEXUS_HOST_SIM
#include "../../core/bridge_internal.h"
#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspsdk.h>
#include <pspiofilemgr.h>
#endif
#include <stdio.h>
#include <string.h>

static volatile int s_shot_pending = 0;
static int s_shot_index = 1;

void screenshot_pro_request(void) {
#ifndef NEXUS_HOST_SIM
    int irq = sceKernelCpuSuspendIntr();
    s_shot_pending = 1;
    sceKernelCpuResumeIntr(irq);
#else
    s_shot_pending = 1;
#endif
}

int screenshot_pro_consume_request(void) {
#ifndef NEXUS_HOST_SIM
    int irq = sceKernelCpuSuspendIntr();
    int p = s_shot_pending;
    s_shot_pending = 0;
    sceKernelCpuResumeIntr(irq);
    return p;
#else
    int p = s_shot_pending;
    s_shot_pending = 0;
    return p;
#endif
}

#ifndef NEXUS_HOST_SIM
static void put_le16(u8 *p, u16 v) { p[0] = (u8)(v & 0xFFu); p[1] = (u8)((v >> 8) & 0xFFu); }
static void put_le32(u8 *p, u32 v) {
    p[0] = (u8)(v & 0xFFu); p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu); p[3] = (u8)((v >> 24) & 0xFFu);
}
#endif

__attribute__((noinline)) int screenshot_pro_capture(const void *vram, int stride, int pixelformat, char *out_name, int out_sz) {
#ifdef NEXUS_HOST_SIM
    (void)vram; (void)stride; (void)pixelformat;
    if (out_name && out_sz > 0) snprintf(out_name, (size_t)out_sz, "NEXUS_%04d.bmp", s_shot_index++);
    return 0;
#else
    if (!vram || stride < SCREEN_WIDTH) return -1;
    u32 k1 = pspSdkSetK1(0);

    /* Force uncached VRAM mirror (0x44xxxxxx) so CPU never reads stale D-cache lines */
    {
        uintptr_t raw = (uintptr_t)vram;
        u32 phys = (u32)(raw & 0x1FFFFFFFu);
        if (phys >= 0x04000000u && phys < 0x04200000u) {
            vram = (const void *)(uintptr_t)(phys | 0x40000000u);
        }
    }
    /* Capture on VBlank boundary so the framebuffer is complete and tear-free */
    sceDisplayWaitVblankStart();

    const char *dir = nexus_storage()[0] == 'e' ? "ef0:/PICTURE" : "ms0:/PICTURE";
    sceIoMkdir(dir, 0777);
    char path[64];
    SceUID fd = -1;
    for (int tries = 0; tries < 200; tries++) {
        snprintf(path, sizeof(path), "%s/NEXUS_%04d.bmp", dir, s_shot_index);
        SceUID chk = sceIoOpen(path, PSP_O_RDONLY, 0);
        if (chk >= 0) {
            sceIoClose(chk);
            s_shot_index = (s_shot_index % 9999) + 1;
            continue;
        }
        fd = sceIoOpen(path, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC, 0777);
        break;
    }
    if (fd < 0) {
        pspSdkSetK1(k1);
        return -2;
    }

    u8 hdr[54];
    memset(hdr, 0, sizeof(hdr));
    u32 img_sz = (u32)(SCREEN_WIDTH * SCREEN_HEIGHT * 3);
    hdr[0] = 'B'; hdr[1] = 'M';
    put_le32(hdr + 2, 54u + img_sz);
    put_le32(hdr + 10, 54u);
    put_le32(hdr + 14, 40u);
    put_le32(hdr + 18, (u32)SCREEN_WIDTH);
    put_le32(hdr + 22, (u32)SCREEN_HEIGHT);
    put_le16(hdr + 26, 1u);
    put_le16(hdr + 28, 24u);
    put_le32(hdr + 34, img_sz);

    /* Batch 16 rows per write (23KB static buffer -> 0KB stack + 17x fewer MS I/O calls) */
    static u8 s_rows_bgr[16][SCREEN_WIDTH * 3];
    int ok = (sceIoWrite(fd, hdr, 54) == 54);
    int batch_rows = 0;
    /* BMP rows are stored bottom-up */
    for (int y = SCREEN_HEIGHT - 1; ok && y >= 0; y--) {
        u8 *dst_row = s_rows_bgr[batch_rows];
        if (pixelformat == PSP_DISPLAY_PIXEL_FORMAT_8888) {
            const u32 *src = ((const u32 *)vram) + y * stride;
            for (int x = 0; x < SCREEN_WIDTH; x++) {
                u32 c = src[x];
                dst_row[x * 3 + 0] = (u8)((c >> 16) & 0xFFu);
                dst_row[x * 3 + 1] = (u8)((c >> 8) & 0xFFu);
                dst_row[x * 3 + 2] = (u8)(c & 0xFFu);
            }
        } else {
            const u16 *src = ((const u16 *)vram) + y * stride;
            for (int x = 0; x < SCREEN_WIDTH; x++) {
                u16 c = src[x];
                u8 r = 0, g = 0, b = 0;
                if (pixelformat == PSP_DISPLAY_PIXEL_FORMAT_565) {
                    r = (u8)((c & 0x1Fu) << 3);
                    g = (u8)(((c >> 5) & 0x3Fu) << 2);
                    b = (u8)(((c >> 11) & 0x1Fu) << 3);
                } else if (pixelformat == PSP_DISPLAY_PIXEL_FORMAT_5551) {
                    r = (u8)((c & 0x1Fu) << 3);
                    g = (u8)(((c >> 5) & 0x1Fu) << 3);
                    b = (u8)(((c >> 10) & 0x1Fu) << 3);
                } else {
                    r = (u8)((c & 0x0Fu) << 4);
                    g = (u8)(((c >> 4) & 0x0Fu) << 4);
                    b = (u8)(((c >> 8) & 0x0Fu) << 4);
                }
                dst_row[x * 3 + 0] = b;
                dst_row[x * 3 + 1] = g;
                dst_row[x * 3 + 2] = r;
            }
        }
        batch_rows++;
        if (batch_rows == 16 || y == 0) {
            int bytes = batch_rows * (SCREEN_WIDTH * 3);
            if (sceIoWrite(fd, s_rows_bgr, (size_t)bytes) != bytes) {
                ok = 0;
            }
            batch_rows = 0;
        }
    }
    sceIoClose(fd);
    sceIoSync(nexus_storage()[0] == 'e' ? "ef0:" : "ms0:", 0);
    if (ok && out_name && out_sz > 0) {
        snprintf(out_name, (size_t)out_sz, "NEXUS_%04d.bmp", s_shot_index);
        s_shot_index = (s_shot_index % 9999) + 1;
    }
    pspSdkSetK1(k1);
    return ok ? 0 : -3;
#endif
}
