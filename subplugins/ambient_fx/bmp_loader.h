#ifndef WAIFU_BMP_LOADER_H
#define WAIFU_BMP_LOADER_H

#include <stdint.h>
#include <stddef.h>
#include "../../src/core/ram_budget.h"

#define WAIFU_W 480
#define WAIFU_H 272
#define WAIFU_MAX_SRC_W 2048
#define WAIFU_PIXELS_BYTES (WAIFU_W * WAIFU_H * 4u)
#define WAIFU_WALL_BYTES (WAIFU_PIXELS_BYTES + WAIFU_MAX_SRC_W * 4u)

/* The streaming row is released together with the 510 KiB wallpaper. */
static inline int waifu_wall_fits(int model, unsigned free_user, int low_ram) {
    return !low_ram && ram_fits(free_user, WAIFU_WALL_BYTES, ram_user_reserve(model));
}

typedef struct {
    uint32_t width;
    int32_t  height; /* negative = top-down BMP */
    uint32_t data_off;
    uint16_t bpp;
    uint32_t comp;
    uint32_t row_bytes;
} WaifuBmpInfo;

static inline uint32_t bmp_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint16_t bmp_le16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* Validates uncompressed 24-bit or 32-bit BMP header and computes padded row stride. */
static inline int waifu_parse_bmp_header(const uint8_t hdr[54], WaifuBmpInfo *out) {
    if (!hdr || !out) return 0;
    if (hdr[0] != 'B' || hdr[1] != 'M') return 0;
    uint32_t dib_sz = bmp_le32(hdr + 14);
    if (dib_sz < 40u) return 0;
    uint32_t w = bmp_le32(hdr + 18);
    int32_t  h = (int32_t)bmp_le32(hdr + 22);
    uint16_t planes = bmp_le16(hdr + 26);
    uint16_t bpp    = bmp_le16(hdr + 28);
    uint32_t comp   = bmp_le32(hdr + 30);
    if (h < -WAIFU_MAX_SRC_W || h > WAIFU_MAX_SRC_W || !h) return 0;

    if (planes != 1u || (bpp != 24u && bpp != 32u) || comp != 0u) return 0;
    if (w == 0u || w > WAIFU_MAX_SRC_W) return 0;

    uint32_t raw_row = (w * (uint32_t)(bpp / 8u) + 3u) & ~3u;
    if (raw_row > WAIFU_MAX_SRC_W * 4u) return 0;

    out->width     = w;
    out->height    = h;
    out->data_off  = bmp_le32(hdr + 10);
    out->bpp       = bpp;
    out->comp      = comp;
    out->row_bytes = raw_row;
    if (out->data_off > INT32_MAX || dib_sz > out->data_off || out->data_off - dib_sz < 14u) return 0;
    return 1;
}

/* Converts one BMP BGR/BGRA source scanline to 480 ABGR8888 pixels with nearest-neighbor horizontal scaling. */
static inline void waifu_resample_bmp_row(const uint8_t *src_row, uint32_t src_w, uint16_t bpp, uint32_t *dst_480) {
    uint32_t step_bytes = (bpp == 32u) ? 4u : 3u;
    if (src_w == WAIFU_W) {
        for (uint32_t x = 0; x < WAIFU_W; x++) {
            const uint8_t *px = src_row + x * step_bytes;
            dst_480[x] = 0xFF000000u | ((uint32_t)px[0] << 16) | ((uint32_t)px[1] << 8) | (uint32_t)px[2];
        }
        return;
    }
    for (uint32_t x = 0; x < WAIFU_W; x++) {
        uint32_t sx = (x * src_w) / WAIFU_W;
        if (sx >= src_w) sx = src_w - 1u;
        const uint8_t *px = src_row + sx * step_bytes;
        dst_480[x] = 0xFF000000u | ((uint32_t)px[0] << 16) | ((uint32_t)px[1] << 8) | (uint32_t)px[2];
    }
}

#endif
