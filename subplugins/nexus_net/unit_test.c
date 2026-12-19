#include <assert.h>
#include <stdio.h>
#include "peers.h"
int main(void) {
    Peer peers[2]={{0}};
    unsigned char mac[]={1,2,3,4,5,6};
    memcpy(peers[1].mac,mac,6);
    assert(peer_index(peers,2,mac)==1);
    assert(peer_index(peers,1,mac)==-1);
    Peer *p=peers+1;
    peer_name(p->nick,"name\t123456789012345678");
    assert(!strcmp(p->nick,"name?12345678901"));
    assert(loss_pct(p,0)==-1);
    peer_sample(p,1,UINT32_MAX,UINT32_MAX-100);
    assert(loss_pct(p,50)==-1);
    peer_sample(p,1,0,500000);
    assert(loss_pct(p,500001)==0);
    peer_sample(p,1,2,2500000);
    assert(loss_pct(p,2500000)==33);
    peer_sample(p,1,2,3000000);
    peer_sample(p,1,1,3000000);
    peer_sample(p,1,500,3100000);
    assert(loss_pct(p,3100000)==33);
    assert(loss_pct(p,7600000)==-1);
    peer_sample(p,2,0,8000000);
    assert(loss_pct(p,8000000)==-1);
    for (unsigned i=1;i<=2000;++i) peer_sample(p,2,i,8000000+i);
    assert(loss_pct(p,8002000)==0 && p->expected<=1000);
    puts("Net peer list, sequence loss, stale expiry PASS");
}
