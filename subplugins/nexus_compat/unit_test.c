#include "compat.h"
#include <assert.h>
static uint8_t db[]="NXDB\1\12\3\0UCUS98653\2ULUS10041\3ULUS10509\1";
static int calls;
static int reader(int fd,unsigned pos,void *buf,unsigned n) {
    ++calls;
    assert(pos+n<=sizeof(db)-1);
    if (fd<0 && pos) return -1;
    memcpy(buf,db+pos,n);
    return (int)n;
}
int main(void) {
    char id[10];
    assert(normalize_game(id,"U")<0 && normalize_game(id,0)<0);
    assert(normalize_game(id,"ULUS10041X")<0);
    assert(!normalize_game(id,"ulus-10509"));
    unsigned n=sizeof db-1;
    assert(compat_lookup(0,n,id,reader)==1 && calls<=3);
    assert(compat_lookup(0,n,"UCUS98653",reader)==2);
    assert(compat_lookup(0,n,"ULUS10041",reader)==3);
    assert(!compat_lookup(0,n,"AAAA12345",reader));
    assert(!compat_lookup(0,n,"ZZZZ99999",reader));
    assert(compat_lookup(0,n-1,id,reader)<0);
    assert(compat_lookup(-1,n,id,reader)<0);
    db[n-1]=0xff;
    assert(compat_lookup(0,n,id,reader)<0);
    db[0]=0;
    assert(compat_lookup(0,n,id,reader)<0);
    return 0;
}
