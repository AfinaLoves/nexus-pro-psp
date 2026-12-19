#ifndef NX_COMPAT_H
#define NX_COMPAT_H
#include <string.h>
#include <stdint.h>
/* NXDB v1: little-endian 16-bit count followed by sorted 10-byte
 * records {game id[9], tip id}. No paths or executable settings. */
typedef int (*ReadAt)(int fd, unsigned off, void *buf, unsigned n);
static int normalize_game(char key[10], const char *id) {
    if (!id) return -1;
    for (int i=0;i<9;++i) {
        if (i==4 && *id=='-') ++id;
        char c=*id++;
        if (c>='a' && c<='z') c-=32;
        if (i<4 ? (c<'A'||c>'Z') : (c<'0'||c>'9')) return -1;
        key[i]=c;
    }
    key[9]=0;
    return *id ? -1 : 0;
}
static int compat_lookup(int fd, unsigned size, const char *key, ReadAt read_at) {
    uint8_t bytes[10];
    if (size<8 || read_at(fd,0,bytes,8)!=8 || memcmp(bytes,"NXDB\1\12",6)) return -1;
    unsigned lo=0, hi=bytes[6]+256u*bytes[7];
    if (size!=8+10*hi) return -1;
    while (lo<hi) {
        unsigned mid=(lo+hi)/2;
        if (read_at(fd,8+mid*10,bytes,10)!=10) return -1;
        int cmp=memcmp(key,bytes,9);
        if (!cmp) return (bytes[9]>=1 && bytes[9]<=3) ? bytes[9] : -1;
        if (cmp<0) hi=mid; else lo=mid+1;
    }
    return 0;
}
#endif
