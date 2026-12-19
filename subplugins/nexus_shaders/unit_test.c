#define NEXUS_HOST_SIM
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef struct { int unused; } PspGeContext;
#define GU_COLOR_8888 3
#define GU_REVERSE_SUBTRACT 2
#define GU_SPRITES 6
#define GU_TEXTURE_32BITF 3
#define GU_TRANSFORM_2D 1
#define GU_VERTEX_16BIT 1
static void sceKernelDcacheWritebackInvalidateRange(const void *p, unsigned n) { (void)p; (void)n; }
#include "../../src/plugins/shaders/shader_list.c"

int main(void) {
    static ShaderBuffers buf;
    static u32 snap[SH_SNAPSHOT_BYTES / 4];
    memset(&buf, 0, sizeof(buf));
    buf.snapshot = snap;
    shader_buffers_init(&buf);

    for (int fmt = 0; fmt <= 3; fmt++) {
        for (int m = 0; m < SHADER_COUNT; m++) {
            for (int aa = 0; aa < AA_COUNT; aa++) {
                if (m == SHADER_OFF && aa == AA_OFF) continue;
                u32 *end = build_shader_list(&buf, 0x04000000u, 512, fmt, (ShaderMode)m, (AaMode)aa);
                assert(end > buf.list && (size_t)(end - buf.list) <= SH_LIST_WORDS);
                assert((end[-2] >> 24) == GE_FINISH && (end[-1] >> 24) == GE_END);
            }
        }
    }
    puts("nexus_shaders OK");
    return 0;
}
