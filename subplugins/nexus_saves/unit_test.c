#include <assert.h>
#include <stdint.h>
#include <stdio.h>

static uint32_t sm_crc32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)p[i];
        for (int b = 0; b < 8; b++)
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
    }
    return ~crc;
}

int main(void) {
    const char *s1 = "123456789";
    assert(sm_crc32(s1, 9) == 0xCBF43926u);
    uint32_t write_idx = 0;
    for (int i = 0; i < 5; i++) write_idx = (write_idx + 1) % 3;
    assert(write_idx == 2);
    assert((write_idx + 3 - 1) % 3 == 1);
    puts("nexus_saves OK");
    return 0;
}
