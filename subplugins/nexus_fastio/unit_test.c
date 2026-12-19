#include <assert.h>
#include <stdio.h>
#include "cache.h"

int main(void) {
    FastCache c={.count=3};
    remember(&c,3,"disc0:/a");
    remember(&c,4,"UMD0:");
    assert(find_file(&c,3)->unit==1 && find_file(&c,4)->unit==2048);
    assert(!file_unit("ms0:/abc") && !file_unit("disc0:/"));
    assert(file_unit("umd0:/sce_lbn0x20_size0x10000")==2048);
    assert(valid_request(0x49ff0000u,0xa000000,2048,32,PAGE_BYTES));
    assert(!valid_request(0x49ff0001u,0xa000000,2048,32,PAGE_BYTES));
    assert(!valid_request(0x08800000u,0xa000000,2048,~0u,PAGE_BYTES));
    assert(!valid_request(0x88800000u,0xa000000,1,1,PAGE_BYTES));
    int hit;
    for (unsigned k=0; k<3; ++k) {
        unsigned i=choose_page(&c,3,k*8,2,&hit);
        assert(!hit);
        c.pages[i]=(FastPage){k*8,8,MAX_PAGES,3};
        touch(&c,i);
    }
    unsigned i=choose_page(&c,3,7,1,&hit);
    assert(hit);
    touch(&c,i);
    i=choose_page(&c,3,7,2,&hit);
    assert(!hit && c.pages[i].base==8);
    choose_page(&c,4,0,1,&hit);
    assert(!hit);
    remember(&c,3,"ms0:/not-a-disc");
    choose_page(&c,3,1,2,&hit);
    assert(!hit && !find_file(&c,3));
    forget(&c,-1);
    assert(!find_file(&c,4));
    puts("nexus_fastio: LRU, raw UMD, FD reuse PASS");
    return 0;
}
