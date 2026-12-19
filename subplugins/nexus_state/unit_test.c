#include <assert.h>
#include <stdio.h>
#include "lz4_block.h"

static unsigned char input[NX_BLOCK], output[NX_BOUND], decoded[NX_BLOCK];
static uint16_t table[NX_HASH];
static unsigned read_length(unsigned n, unsigned *i, unsigned end) {
    if (n == 15) {
        unsigned b;
        do {
            assert(*i < end);
            b = output[(*i)++];
            n += b;
        } while (b == 255);
    }
    return n;
}
static void check(unsigned size) {
    unsigned end = nx_lz4(input, size, output, table);
    assert(end && end <= NX_BOUND);
    unsigned i = 0, n = 0;
    while (i < end) {
        unsigned tok = output[i++];
        unsigned lit = read_length(tok >> 4, &i, end);
        assert(lit <= end - i && lit <= size - n);
        memcpy(decoded + n, output + i, lit);
        n += lit;
        i += lit;
        if (i == end) {
            assert(size < 5 || lit >= 5);
            break;
        }
        assert(i + 2 <= end && n + 12 <= size);
        unsigned off = output[i] + 256u * output[i+1];
        i += 2;
        unsigned m = 4 + read_length(tok & 15, &i, end);
        assert(off && off <= n && n + m <= size);
        while (m--) { decoded[n] = decoded[n-off]; ++n; }
    }
    assert(n == size && !memcmp(input, decoded, n));
}
int main(void) {
    for (unsigned i = 0; i < 300; ++i) check(i);
    check(NX_BLOCK);
    assert(nx_lz4(input, NX_BLOCK, output, table) < 160);
    assert(!nx_lz4(input, NX_BLOCK+1, output, table));
    unsigned x = 1;
    for (unsigned j = 0; j < 80; ++j) {
        for (unsigned i = 0; i < NX_BLOCK; ++i) {
            x = x * 1664525u + 1013904223u;
            input[i] = (unsigned char)((x >> 24) & (255u >> (j % 8)));
        }
        check(NX_BLOCK);
        check(x % NX_BLOCK);
    }
    puts("nexus_state: LZ4 round trips PASS");
    return 0;
}
