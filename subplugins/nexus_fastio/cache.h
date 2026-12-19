#pragma once
#include <stdint.h>
#include <string.h>

enum { PAGE_BYTES=65536, MAX_PAGES=32, MAX_FILES=16 };
typedef struct {
    unsigned base, length, age;
    int fd;
} FastPage;
typedef struct { int fd; unsigned unit; char path[224]; } FastFile;
typedef struct {
    unsigned count, hits, misses;
    FastPage pages[MAX_PAGES];
    FastFile files[MAX_FILES];
} FastCache;

static int prefix_is(const char *s, const char *lower) {
    while (*lower) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 'a' - 'A');
        if (c != *lower++) return 0;
    }
    return 1;
}
static unsigned file_unit(const char *path) {
    if (!path) return 0;
    if (prefix_is(path,"disc0:/") && path[7]) return 1;
    /* Raw UMD reads AND seeks count 2048-byte sectors. */
    if (prefix_is(path,"umd0:") && (!path[5] || !strcmp(path+5,"/") ||
        prefix_is(path+5,"/sce_lbn"))) return 2048;
    return 0;
}
static int valid_request(uint32_t addr, unsigned limit, unsigned unit, unsigned n, unsigned bytes) {
    addr &= ~0x40000000u;
    return n && unit && n <= bytes / unit && addr >= 0x08800000u &&
           addr < limit && n * unit <= limit - addr;
}
static void forget(FastCache *c, int fd) {
    for (unsigned i=0; i<c->count; ++i)
        if (fd < 0 || c->pages[i].fd == fd) c->pages[i].length = 0;
    for (unsigned i=0; i<MAX_FILES; ++i)
        if (fd < 0 || c->files[i].fd == fd) c->files[i].unit = 0;
}
static FastFile *find_file(FastCache *c,int fd) {
    for (unsigned i=0; i<MAX_FILES; ++i)
        if (c->files[i].unit && c->files[i].fd == fd) return &c->files[i];
    return NULL;
}
static void remember(FastCache *c, int fd, const char *path) {
    forget(c,fd);
    unsigned unit = file_unit(path);
    if (!unit || strlen(path) >= sizeof(c->files[0].path)) return;
    for (unsigned i=0; i<MAX_FILES; ++i) if (!c->files[i].unit) {
        c->files[i].fd=fd;
        c->files[i].unit=unit;
        memcpy(c->files[i].path,path,strlen(path)+1);
        break;
    }
}
/* Bounded LRU ranks, no time rollover. Prefer a full hit over using a
 * short prefix: the caller falls through to a fresh read on a boundary. */
static unsigned choose_page(FastCache *c,int fd,unsigned pos,unsigned n,int *hit) {
    unsigned victim=0;
    *hit=0;
    for (unsigned i=0; i<c->count; ++i) {
        FastPage *p=&c->pages[i];
        if (p->fd == fd && p->length >= n && pos >= p->base && pos-p->base <= p->length-n) {
            *hit=1;
            return i;
        }
        if (!p->length || (c->pages[victim].length && p->age > c->pages[victim].age)) victim=i;
    }
    return victim;
}
static void touch(FastCache *c,unsigned index) {
    unsigned age=c->pages[index].age;
    for (unsigned i=0; i<c->count; ++i)
        if (c->pages[i].length && c->pages[i].age < age) ++c->pages[i].age;
    c->pages[index].age=0;
}
