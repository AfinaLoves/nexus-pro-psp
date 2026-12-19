#ifndef NEXUS_FPS_DB_PATCH_H
#define NEXUS_FPS_DB_PATCH_H

#include <stdint.h>
#include <stddef.h>

#define FPS_DB_MAX_OPS   48
#define FPS_DB_MAX_SAVED 48

typedef struct {
    uint32_t addr;
    uint32_t val;
} FpsDbOp;

typedef struct {
    uint32_t offset;   /* byte offset from User RAM base (0x08800000) */
    uint32_t orig_val; /* original value before first patch */
    uint8_t  size;     /* 1, 2, or 4 bytes */
} FpsDbSaved;

typedef struct {
    FpsDbOp    ops[FPS_DB_MAX_OPS];
    int        op_count;
    FpsDbSaved saved[FPS_DB_MAX_SAVED];
    int        saved_count;
    int        applied_any;
} FpsDbPatchSet;

typedef void (*FpsDbFlushFn)(void *ptr, uint32_t len);

static inline int fps_db_parse_hex(const char *s, uint32_t *out, const char **endp) {
    while (*s == ' ' || *s == '\t') ++s;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    uint32_t v = 0;
    int digits = 0;
    while (*s) {
        uint32_t d;
        if (*s >= '0' && *s <= '9') d = (uint32_t)(*s - '0');
        else if (*s >= 'a' && *s <= 'f') d = (uint32_t)(*s - 'a' + 10);
        else if (*s >= 'A' && *s <= 'F') d = (uint32_t)(*s - 'A' + 10);
        else break;
        if (digits < 8) v = (v << 4) | d;
        ++digits;
        ++s;
    }
    if (digits == 0) return 0;
    *out = v;
    if (endp) *endp = s;
    return 1;
}

static inline int fps_db_add_line(FpsDbPatchSet *ps, const char *line) {
    if (!ps || !line || ps->op_count >= FPS_DB_MAX_OPS) return 0;
    uint32_t a = 0, v = 0;
    const char *next = NULL;
    if (!fps_db_parse_hex(line, &a, &next)) return 0;
    if (!fps_db_parse_hex(next, &v, NULL)) return 0;
    ps->ops[ps->op_count].addr = a;
    ps->ops[ps->op_count].val  = v;
    ps->op_count++;
    return 1;
}

static inline int fps_db_check_cond(uint32_t cur, uint32_t ref, uint32_t cmp_op) {
    switch (cmp_op & 3u) {
        case 0u: return cur == ref;
        case 1u: return cur != ref;
        case 2u: return cur < ref;
        default: return cur > ref;
    }
}

static inline void fps_db_record_orig(FpsDbPatchSet *ps, uint32_t off, uint8_t size, uint32_t orig) {
    for (int i = 0; i < ps->saved_count; ++i) {
        if (ps->saved[i].offset == off && ps->saved[i].size == size) return;
    }
    if (ps->saved_count < FPS_DB_MAX_SAVED) {
        ps->saved[ps->saved_count].offset   = off;
        ps->saved[ps->saved_count].orig_val = orig;
        ps->saved[ps->saved_count].size     = size;
        ps->saved_count++;
    }
}

/* Safely applies conditional CWCheat _L records inside [ram_base, ram_base + ram_size).
 * Strict bounds + alignment checks prevent MIPS AdEL/AdES crashes.
 * Returns number of memory writes performed (0 if conditions did not match). */
static inline int fps_db_apply(FpsDbPatchSet *ps, uint8_t *ram_base, uint32_t ram_size, FpsDbFlushFn flush_fn) {
    if (!ps || !ram_base || ram_size < 4u || ps->op_count <= 0) return 0;
    int writes = 0;
    int i = 0;
    while (i < ps->op_count) {
        uint32_t a = ps->ops[i].addr;
        uint32_t v = ps->ops[i].val;
        uint32_t op = (a >> 24) & 0xFFu;
        uint32_t top = (a >> 28) & 0xFu;

        if (op == 0xE0u || op == 0xE1u) {
            /* 0xE0nnvvvv 0xcaaaaaaa (16-bit) / 0xE1nn00vv 0xcaaaaaaa (8-bit) */
            int skip = (int)((a >> 16) & 0xFFu);
            uint32_t ref = (op == 0xE0u) ? (a & 0xFFFFu) : (a & 0xFFu);
            uint32_t cmp_op = (v >> 28) & 0xFu;
            uint32_t off = v & 0x0FFFFFFFu;
            int cond_ok = 0;
            if (op == 0xE0u) {
                if ((off & 1u) == 0u && off + 2u <= ram_size) {
                    uint16_t cur = *(const volatile uint16_t *)(ram_base + off);
                    cond_ok = fps_db_check_cond((uint32_t)cur, ref, cmp_op);
                }
            } else {
                if (off + 1u <= ram_size) {
                    uint8_t cur = *(const volatile uint8_t *)(ram_base + off);
                    cond_ok = fps_db_check_cond((uint32_t)cur, ref, cmp_op);
                }
            }
            ++i;
            if (!cond_ok) i += skip;
            continue;
        }

        if (op == 0xD0u) {
            /* 0xD0aaaaaa 0x00c0vvvv (16-bit single-line conditional) */
            uint32_t off = a & 0x01FFFFFFu;
            uint32_t ref = v & 0xFFFFu;
            uint32_t cmp_op = (v >> 20) & 0xFu;
            int cond_ok = 0;
            if ((off & 1u) == 0u && off + 2u <= ram_size) {
                uint16_t cur = *(const volatile uint16_t *)(ram_base + off);
                cond_ok = fps_db_check_cond((uint32_t)cur, ref, cmp_op);
            }
            ++i;
            if (!cond_ok) ++i;
            continue;
        }

        if (top == 0x2u) {
            uint32_t off = a & 0x01FFFFFFu;
            if ((off & 3u) == 0u && off + 4u <= ram_size) {
                volatile uint32_t *ptr = (volatile uint32_t *)(ram_base + off);
                uint32_t cur = *ptr;
                if (cur != v) {
                    fps_db_record_orig(ps, off, 4u, cur);
                    *ptr = v;
                    if (flush_fn) flush_fn((void *)(ram_base + off), 4u);
                    ++writes;
                }
            }
        } else if (top == 0x1u) {
            uint32_t off = a & 0x01FFFFFFu;
            uint16_t nv = (uint16_t)(v & 0xFFFFu);
            if ((off & 1u) == 0u && off + 2u <= ram_size) {
                volatile uint16_t *ptr = (volatile uint16_t *)(ram_base + off);
                uint16_t cur = *ptr;
                if (cur != nv) {
                    fps_db_record_orig(ps, off, 2u, (uint32_t)cur);
                    *ptr = nv;
                    if (flush_fn) flush_fn((void *)(ram_base + off), 2u);
                    ++writes;
                }
            }
        } else if (top == 0x0u) {
            uint32_t off = a & 0x01FFFFFFu;
            uint8_t nv = (uint8_t)(v & 0xFFu);
            if (off + 1u <= ram_size) {
                volatile uint8_t *ptr = (volatile uint8_t *)(ram_base + off);
                uint8_t cur = *ptr;
                if (cur != nv) {
                    fps_db_record_orig(ps, off, 1u, (uint32_t)cur);
                    *ptr = nv;
                    if (flush_fn) flush_fn((void *)(ram_base + off), 1u);
                    ++writes;
                }
            }
        }
        ++i;
    }
    if (writes > 0) ps->applied_any = 1;
    return writes;
}

static inline void fps_db_restore(FpsDbPatchSet *ps, uint8_t *ram_base, uint32_t ram_size, FpsDbFlushFn flush_fn) {
    if (!ps || !ram_base || ps->saved_count <= 0) return;
    for (int i = ps->saved_count - 1; i >= 0; --i) {
        uint32_t off = ps->saved[i].offset;
        uint8_t sz = ps->saved[i].size;
        uint32_t orig = ps->saved[i].orig_val;
        if (sz == 4u && (off & 3u) == 0u && off + 4u <= ram_size) {
            *(volatile uint32_t *)(ram_base + off) = orig;
            if (flush_fn) flush_fn((void *)(ram_base + off), 4u);
        } else if (sz == 2u && (off & 1u) == 0u && off + 2u <= ram_size) {
            *(volatile uint16_t *)(ram_base + off) = (uint16_t)orig;
            if (flush_fn) flush_fn((void *)(ram_base + off), 2u);
        } else if (sz == 1u && off + 1u <= ram_size) {
            *(volatile uint8_t *)(ram_base + off) = (uint8_t)orig;
            if (flush_fn) flush_fn((void *)(ram_base + off), 1u);
        }
    }
    ps->saved_count = 0;
    ps->applied_any = 0;
}

#endif
