#include <assert.h>
#include <stdio.h>
#include "profiler.h"
int main(void) {
    Profile p={0};
    unsigned t=0xfffff000u;
    Site s={0};
    for (int i=0;i<8;i++,t+=16667) {
        capture(&p,NX_GE_START,t,0,0);
        capture(&p,NX_GE_START,t+100,0,0);
        capture(&p,NX_GE_DONE,t+2000,0,0);
        capture(&p,NX_PRESENT,t+3000,0,0);
        capture(&p,NX_CLOCK,t,0x08801238,0);
        capture(&p,NX_DELAY,t,0x88801438,1000);
        capture(&p,NX_VBLANK,t,0x08801437,0);
        capture(&p,NX_CLOCK,t*2,0x08801438,0);
    }
    assert(candidates(&p,0,&s)==1 && s.pc==0x08801230 && s.score==7);
    assert(p.ge_us==2000 && p.frame_us==16667);
    p.hold=1;
    capture(&p,NX_PRESENT,t+6000,0,0);
    assert(p.frame_us==16667);
    p.hold=0;
    capture(&p,NX_CLOCK,t+500000,0x08801238,0);
    assert(!candidates(&p,0,&s));
    puts("dev: timer sites, 32-bit rollover, GE, pause PASS");
}
