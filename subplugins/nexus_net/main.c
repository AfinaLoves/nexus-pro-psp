#include "../client.h"
#include <pspwlan.h>
#include <pspnet_adhoc.h>
#include <pspnet_adhocctl.h>
#include <pspnet_apctl.h>
#include "peers.h"

#define POINTS 16
#define PORT 27313
#define W(symbol,nid) ((__typeof__(&symbol))(uintptr_t)nx_find("sceWlan_Driver","sceWlanDrv",nid))
#define AD(symbol,nid) ((__typeof__(&symbol))(uintptr_t)nx_find("sceNetAdhoc_Library","sceNetAdhoc",nid))
#define CTL(symbol,nid) ((__typeof__(&symbol))(uintptr_t)nx_find("sceNetAdhocctl_Library","sceNetAdhocctl",nid))

typedef struct {
    unsigned char mac[8],remote[8];
    unsigned short port;
    int len,state;
    union SceNetApctlInfo ap;
    /* Firmware variants disagree on the trailing timestamp width. Use
     * only the common nickname/MAC prefix and follow checked next links. */
    unsigned char nodes[POINTS*160] __attribute__((aligned(8)));
    pdpStatStruct pdp[POINTS];
    uint32_t msg[16];
} Scratch;
typedef struct {
    int wlan, state, strength, count, queued, test;
    struct { char nick[17]; unsigned char mac[6]; int loss; } peers[POINTS];
} Snapshot;
static Snapshot published;
static volatile int stop, beacon;
static int selected;
static int tid=-1;

static void read_peers(Scratch *s,Peer *peers,int *count,Snapshot *out) {
    __typeof__(&sceNetAdhocctlGetState) state=CTL(sceNetAdhocctlGetState,0x75ECD386);
    __typeof__(&sceNetAdhocctlGetPeerList) list=CTL(sceNetAdhocctlGetPeerList,0xE162CB14);
    if (!state || !list || state(&s->state)<0) { *count=0; return; }
    out->state=s->state;
    if (out->state!=1) { *count=0; return; }
    s->len=sizeof(s->nodes);
    memset(s->nodes,0,sizeof(s->nodes));
    if (list(&s->len,s->nodes)<0 || s->len<=0 || (unsigned)s->len>sizeof(s->nodes)) {
        *count=0; return;
    }
    for (int i=0;i<*count;++i) peers[i].active=0;
    struct SceNetAdhocctlPeerInfo *node=(void *)s->nodes;
    uintptr_t base=(uintptr_t)s->nodes, end=base+(unsigned)s->len;
    for (int i=0;i<POINTS && node;++i) {
        uintptr_t ptr=(uintptr_t)node;
        if ((ptr&3) || ptr<base || ptr>end || end-ptr<offsetof(struct SceNetAdhocctlPeerInfo,mac)+6) break;
        unsigned char mac[6];
        memcpy(mac,node->mac,6);
        int k=peer_index(peers,*count,mac);
        if (k<0 && *count<POINTS) {
            k=(*count)++;
            peers[k]=(Peer){0};
            memcpy(peers[k].mac,mac,6);
        }
        if (k>=0) {
            peers[k].active=1;
            peer_name(peers[k].nick,node->nickname);
        }
        node=node->next;
    }
    for (int i=0;i<*count;) {
        if (!peers[i].active) peers[i]=peers[--*count];
        else ++i;
    }
    out->count=*count;
}

static void read_stats(Scratch *s,Snapshot *out) {
    __typeof__(&sceWlanGetSwitchState) sw=W(sceWlanGetSwitchState,0xD7763699);
    __typeof__(&sceWlanDevIsPowerOn) power=W(sceWlanDevIsPowerOn,0x93440B11);
    out->wlan=sw ? sw() : -1;
    if (out->wlan==1 && power && power()==1) out->wlan=2;
    /* APCTL exposes a local infrastructure percentage only, not a peer
     * dBm value. Never pass it off as an Ad-Hoc signal measurement. */
    __typeof__(&sceNetApctlGetInfo) info=(void *)nx_find("sceNetApctl_Library","sceNetApctl",0x2BEFDF23);
    __typeof__(&sceNetApctlGetState) state=(void *)nx_find("sceNetApctl_Library","sceNetApctl",0x5DEAC81B);
    if (state && info && !state(&s->state) && s->state==PSP_NET_APCTL_STATE_GOT_IP &&
        !info(PSP_NET_APCTL_INFO_STRENGTH,&s->ap) && s->ap.strength<=100)
        out->strength=s->ap.strength;
    __typeof__(&sceNetAdhocGetPdpStat) stats=AD(sceNetAdhocGetPdpStat,0xC7C1FC57);
    s->len=sizeof(s->pdp);
    if (!stats || stats(&s->len,s->pdp)<0 || (unsigned)s->len>sizeof(s->pdp)) return;
    unsigned q=0;
    for (unsigned i=0;i<(unsigned)s->len/sizeof(s->pdp[0]);++i)
        q+=s->pdp[i].rcvdData;
    out->queued=(int)(q&0x7fffffffu);
}

typedef struct { int id; unsigned epoch, seq, last; } Beacon;
static void close_beacon(Beacon *b) {
    __typeof__(&sceNetAdhocPdpDelete) del=AD(sceNetAdhocPdpDelete,0x7F27BB5E);
    if (b->id>=0 && del) del(b->id,0);
    b->id=-1;
}
static int poll_beacon(Scratch *s,Beacon *b,Peer *peers,int count,unsigned now) {
    __typeof__(&sceNetAdhocPdpCreate) create=AD(sceNetAdhocPdpCreate,0x6F92741B);
    __typeof__(&sceNetAdhocPdpSend) send=AD(sceNetAdhocPdpSend,0xABED3790);
    __typeof__(&sceNetAdhocPdpRecv) recv=AD(sceNetAdhocPdpRecv,0xDFE53E03);
    __typeof__(&sceWlanGetEtherAddr) mac=W(sceWlanGetEtherAddr,0x0C622081);
    if (!create || !send || !recv || !mac || !AD(sceNetAdhocPdpDelete,0x7F27BB5E)) return -1;
    if (b->id<0) {
        if (mac(s->mac)<0) return -1;
        b->id=create(s->mac,PORT,2048,0);
        if (b->id<0) return -1;
        b->epoch=now;
        b->last=now-1000000u;
    }
    for (int i=0;i<POINTS;++i) {
        s->len=sizeof(s->msg);
        if (recv(b->id,s->remote,&s->port,s->msg,&s->len,0,1)<0) break;
        if (s->port!=PORT || s->len!=12 || s->msg[0]!=0x314E584Eu) continue;
        int idx=peer_index(peers,count,s->remote);
        if (idx>=0) peer_sample(&peers[idx],s->msg[1],s->msg[2],now);
    }
    if (now-b->last>=1000000u) {
        b->last=now;
        memset(s->remote,0xff,6);
        s->msg[0]=0x314E584Eu; s->msg[1]=b->epoch; s->msg[2]=b->seq;
        if (send(b->id,s->remote,PORT,s->msg,12,0,1)<0) return -1;
        ++b->seq;
    }
    return 1;
}

static int net_thread(SceSize size,void *arg) {
    (void)size; (void)arg;
    unsigned k1=pspSdkSetK1(0);
    int uid=sceKernelAllocPartitionMemory(2,"NexusPeers",PSP_SMEM_High,sizeof(Scratch),NULL);
    Scratch *s=uid>=0?sceKernelGetBlockHeadAddr(uid):NULL;
    Beacon b={.id=-1};
    Peer peers[POINTS];
    int count=0;
    while (!stop && s && nx_refresh()==0 && !nx_hw.low_ram) {
        Snapshot out={.state=-1,.queued=-1,.strength=-1};
        read_stats(s,&out);
        read_peers(s,peers,&count,&out);
        unsigned now=sceKernelGetSystemTimeLow();
        if (beacon && out.state==1) out.test=poll_beacon(s,&b,peers,count,now);
        else if (b.id>=0) close_beacon(&b);
        for (int i=0;i<count;++i) {
            memcpy(out.peers[i].mac,peers[i].mac,6);
            memcpy(out.peers[i].nick,peers[i].nick,17);
            out.peers[i].loss=out.test==1?loss_pct(&peers[i],now):-1;
        }
        int irq=sceKernelCpuSuspendIntr();
        published=out;
        sceKernelCpuResumeIntr(irq);
        for (int i=0;i<5 && !stop;i++) sceKernelDelayThread(50000);
    }
    if (b.id>=0) close_beacon(&b);
    if (uid>=0) sceKernelFreePartitionMemory(uid);
    if (!stop) {
        int irq=sceKernelCpuSuspendIntr();
        published=(Snapshot){.wlan=-2,.state=-1,.queued=-1,.strength=-1};
        sceKernelCpuResumeIntr(irq);
    }
    pspSdkSetK1(k1);
    return 0;
}
static int plugin_start(void) {
    stop=beacon=selected=0;
    published=(Snapshot){.wlan=-1,.state=-1,.queued=-1,.strength=-1};
    tid=sceKernelCreateThread("NexusPeerStats",net_thread,0x36,0x3000,0,NULL);
    if (tid<0) return -1;
    if (sceKernelStartThread(tid,0,NULL)<0) { sceKernelDeleteThread(tid); tid=-1; return -1; }
    return 0;
}
static int plugin_stop(void) {
    stop=1;
    return nx_stop_thread(&tid);
}
static int panel_action(int row,int action,int lang,char *label,unsigned ls,char *value,unsigned vs) {
    Snapshot p;
    int irq=sceKernelCpuSuspendIntr();
    p=published;
    sceKernelCpuResumeIntr(irq);
    int i=selected<p.count?selected:0;
    const char *name;
    if (row==0) {
        name="WLAN / Ad-Hoc";
        snprintf(value,vs,"%s / %s",p.wlan==-2?"LOW RAM":p.wlan<0?"N/A":p.wlan==0?"OFF":p.wlan==1?"IDLE":"ON",
                 p.state==1?"LINK":p.state<0?"N/A":"IDLE");
    } else if (row==1) {
        name=NX_TEXT(lang,"Peer < >","Участник < >","ピア < >");
        if (action && p.count) selected=i=(i+p.count+(action==NX_PANEL_PREV?-1:1))%p.count;
        if (p.count) snprintf(value,vs,"%d/%d %.13s",i+1,p.count,p.peers[i].nick);
        else snprintf(value,vs,"0");
    } else if (row==2) {
        name="MAC";
        unsigned char *m=p.peers[i].mac;
        if (p.count) snprintf(value,vs,"%02X:%02X:%02X:%02X:%02X:%02X",m[0],m[1],m[2],m[3],m[4],m[5]);
        else snprintf(value,vs,"-");
    } else if (row==3) {
        name="RSSI / AP";
        if (p.strength>=0) snprintf(value,vs,"N/A / %d%%",p.strength);
        else snprintf(value,vs,"N/A / N/A");
    } else if (row==4) {
        name=NX_TEXT(lang,"PDP queued","В очереди PDP","PDP キュー");
        if (p.queued>=0) snprintf(value,vs,"%d B",p.queued);
        else snprintf(value,vs,"N/A");
    } else {
        name=NX_TEXT(lang,"Test loss [X]","Потери теста [X]","ロス テスト [X]");
        if (action==NX_PANEL_APPLY && p.wlan!=-2) beacon=!beacon;
        if (beacon && p.test==1 && p.count && p.peers[i].loss>=0)
            snprintf(value,vs,"%d%%",p.peers[i].loss);
        else snprintf(value,vs,"%s",!beacon?"OFF":p.test<0?"PDP ERROR":"ON / N/A");
    }
    snprintf(label,ls,"%s",name);
    return 0;
}
NX_PLUGIN("NexusNet","Net",6,NX_BOTH)

