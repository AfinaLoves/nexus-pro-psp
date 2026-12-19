#ifndef NX_LZ4_BLOCK_H
#define NX_LZ4_BLOCK_H
#include <stdint.h>
#include <string.h>

/* Independent LZ4 blocks. The last five bytes are literals and the last
 * match starts at least twelve bytes before the end of the source. */
#define NX_BLOCK 32768u
#define NX_HASH 4096u
#define NX_BOUND (NX_BLOCK + NX_BLOCK / 255u + 16u)

static unsigned char *nx_length(unsigned char *out, unsigned len) {
    while (len >= 255u) { *out++ = 255; len -= 255; }
    *out++ = (unsigned char)len;
    return out;
}

static unsigned nx_lz4(const unsigned char *src, unsigned size, unsigned char *dst,
                       uint16_t *table) {
    if (size > NX_BLOCK) return 0;
    memset(table, 0xff, NX_HASH * sizeof(*table));
    unsigned char *op = dst;
    unsigned anchor = 0, pos = 0;
    while (pos + 12 <= size) {
        uint32_t v = src[pos] | ((uint32_t)src[pos+1] << 8) |
            ((uint32_t)src[pos+2] << 16) | ((uint32_t)src[pos+3] << 24);
        unsigned hash = (v * 2654435761u) >> 20;
        unsigned prev = table[hash];
        table[hash] = (uint16_t)pos;
        if (prev == UINT16_MAX || memcmp(src + prev, src + pos, 4)) {
            ++pos;
            continue;
        }
        unsigned match = 4;
        while (pos + match < size - 5 && src[prev + match] == src[pos + match]) ++match;
        unsigned lit = pos - anchor, m = match - 4, off = pos - prev;
        *op++ = (unsigned char)(((lit < 15 ? lit : 15) << 4) | (m < 15 ? m : 15));
        if (lit >= 15) op = nx_length(op, lit - 15);
        memcpy(op, src + anchor, lit);
        op += lit;
        *op++ = (unsigned char)off;
        *op++ = (unsigned char)(off >> 8);
        if (m >= 15) op = nx_length(op, m - 15);
        pos += match;
        anchor = pos;
    }
    unsigned lit = size - anchor;
    *op++ = (unsigned char)((lit < 15 ? lit : 15) << 4);
    if (lit >= 15) op = nx_length(op, lit - 15);
    memcpy(op, src + anchor, lit);
    return (unsigned)(op - dst) + lit;
}
#endif
