#pragma once
/* Shared infrastructure session for Cloud and Joy. Optional libraries are
 * resolved in the worker after module_start. All socket and APCTL pointers
 * passed to user libraries refer to an explicitly allocated P2 workspace. */
#include <pspnet.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <psputility_netmodules.h>
#include <pspsysmem_kernel.h>
#include <netinet/in.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>

typedef struct {
    union SceNetApctlInfo ap;
    struct sockaddr_in addr, peer;
    socklen_t len;
    int state, one;
    unsigned char data[NX_IO_SIZE];
} NetWork;

#define AP(n) nx_find("sceNetApctl_Library","sceNetApctl",n)
#define INET(n) nx_find("sceNetInet_Library","sceNetInet",n)
#define NET(n) nx_find("sceNet_Library","sceNet",n)
#define UTILITY(n) nx_find("sceUtility_Driver","sceUtility",n)
#define FN(sym,addr) ((__typeof__(&sym))(uintptr_t)(addr))
#define F(type,name) __typeof__(&type) name

typedef struct {
    NetWork *w;
    int uid, fd, own_common, own_inet, started_net, started_inet, started_ap, joined;
    F(sceNetInetSocket, socket_fn);
    F(sceNetInetBind, bind_fn);
    F(sceNetInetSetsockopt, options);
    F(sceNetInetClose, close_fn);
    F(sceNetApctlGetState, state);
    F(sceNetApctlGetInfo, info);
    F(sceNetInetGetErrno, err);
} Network;
static Network net;
static volatile int enabled, quitting, profile = 1;
static int worker_id = -1;
static const char *volatile status = "OFF";
static char ip[16], secret[17];
static unsigned key[2];

static int session_key(void) {
    typedef int (*Kirk)(void *, int, void *, int, int);
    Kirk random20 = (Kirk)(uintptr_t)nx_find("sceMemlmd","semaphore",0x4C537C72);
    unsigned raw[16] __attribute__((aligned(64))) = {0};
    if (!random20 || random20(raw,20,NULL,0,14) != 0 || !(raw[0] | raw[1])) return -1;
    key[0] = raw[0]; key[1] = raw[1];
    snprintf(secret,sizeof(secret),"%08X%08X",key[0],key[1]);
    return 0;
}

static int nonblocking(int fd) {
    net.w->one = 1;
    return net.options(fd,SOL_SOCKET,SO_NONBLOCK,&net.w->one,sizeof(int));
}

static int net_present(void) {
    return net.state && AP(0x5DEAC81B) == (unsigned)(uintptr_t)net.state &&
           INET(0x8D7284EA) == (unsigned)(uintptr_t)net.close_fn;
}

static void net_end(void) {
    if (net.fd >= 0 && net_present()) net.close_fn(net.fd);
    /* Never terminate an already-running app's network stack. */
    F(sceNetApctlDisconnect, leave) = FN(sceNetApctlDisconnect,AP(0x24FE91A1));
    F(sceNetApctlTerm, stop_ap) = FN(sceNetApctlTerm,AP(0xB3EDD0EC));
    F(sceNetInetTerm, stop_inet) = FN(sceNetInetTerm,INET(0xA9ED66B9));
    F(sceNetTerm, stop_net) = FN(sceNetTerm,NET(0x281928A9));
    F(sceUtilityUnloadNetModule, unload) = FN(sceUtilityUnloadNetModule,UTILITY(0x64D50C56));
    if (net.joined && leave) leave();
    if (net.started_ap && stop_ap) stop_ap();
    if (net.started_inet && stop_inet) stop_inet();
    if (net.started_net && stop_net) stop_net();
    if (unload && net.own_inet) unload(PSP_NET_MODULE_INET);
    if (unload && net.own_common) unload(PSP_NET_MODULE_COMMON);
    if (net.uid >= 0) sceKernelFreePartitionMemory(net.uid);
    memset(&net,0,sizeof(net));
    net.uid = net.fd = -1;
    memset(key,0,sizeof(key));
    memset(secret,0,sizeof(secret));
    ip[0]=0;
}

/* Return an actionable panel status or NULL for success. For an existing
 * connection we take ownership of our socket only. */
static const char *net_begin(int port, int kind) {
    net.uid = net.fd = -1;
    if (nx_refresh() < 0 || nx_hw.low_ram ||
        nx_hw.free_ram < (nx_hw.ram_mb==32 ? 768u : 512u)*1024u) return "LOW RAM";
    if (session_key() < 0) return "RNG unavailable";
    net.uid = sceKernelAllocPartitionMemory(2,"NexusNetIO",PSP_SMEM_High,sizeof(NetWork),NULL);
    if (net.uid < 0 || !(net.w=sceKernelGetBlockHeadAddr(net.uid))) return "P2 full";
    memset(net.w,0,sizeof(*net.w));
    F(sceUtilityLoadNetModule, load) = FN(sceUtilityLoadNetModule,UTILITY(0x1579A159));
    if (!NET(0x39AF39A6)) {
        if (!load || !UTILITY(0x64D50C56) || load(PSP_NET_MODULE_COMMON)<0) return "NET unavailable";
        net.own_common=1;
    }
    if (!INET(0x8B7B220F)) {
        if (sceKernelFindModuleByName("sceNetAdhoc_Library")) return "Ad-Hoc busy";
        if (!load || !UTILITY(0x64D50C56) || load(PSP_NET_MODULE_INET)<0) return "INET unavailable";
        net.own_inet=1;
    }
    net.socket_fn=FN(sceNetInetSocket,INET(0x8B7B220F));
    net.options=FN(sceNetInetSetsockopt,INET(0x2FE71FE7));
    net.bind_fn=FN(sceNetInetBind,INET(0x1A33F9AE));
    net.close_fn=FN(sceNetInetClose,INET(0x8D7284EA));
    net.err=FN(sceNetInetGetErrno,INET(0xFBABE411));
    net.info=FN(sceNetApctlGetInfo,AP(0x2BEFDF23));
    net.state=FN(sceNetApctlGetState,AP(0x5DEAC81B));
    if (!net.socket_fn || !net.options || !net.bind_fn || !net.close_fn ||
        !net.err || !net.info || !net.state) return "Missing net API";

    if (net.own_common) {
        F(sceNetInit, start)=FN(sceNetInit,NET(0x39AF39A6));
        if (!start || !NET(0x281928A9) || start(128*1024,0x30,4096,0x30,4096)<0)
            return "Net init failed";
        net.started_net=1;
    }
    if (net.own_inet) {
        F(sceNetInetInit, inet)=FN(sceNetInetInit,INET(0x17943399));
        F(sceNetApctlInit, ap)=FN(sceNetApctlInit,AP(0xE2F91F9B));
        if (!inet || !INET(0xA9ED66B9) || inet()<0) return "Inet init failed";
        net.started_inet=1;
        if (!ap || !AP(0xB3EDD0EC) || ap(0x2000,0x30)<0) return "AP init failed";
        net.started_ap=1;
    }
    if (net.state(&net.w->state)<0) return "Start Wi-Fi first";
    if (net.w->state == PSP_NET_APCTL_STATE_DISCONNECTED) {
        if (!net.started_ap) return "Connect Wi-Fi first";
        F(sceNetApctlConnect, join)=FN(sceNetApctlConnect,AP(0xCFB957C6));
        if (!join || !AP(0x24FE91A1) || join(profile)<0) return "Check AP profile";
        net.joined=1;
    }
    for (int i=0; enabled && !quitting && net.w->state!=PSP_NET_APCTL_STATE_GOT_IP; ++i) {
        if (i>=300) return "AP timeout";
        sceKernelDelayThread(100000);
        if (!net_present() || net.state(&net.w->state)<0) return "Wi-Fi stopped";
    }
    if (quitting || !enabled) return "OFF";
    if (net.info(PSP_NET_APCTL_INFO_IP,&net.w->ap)<0) return "IP unavailable";
    memcpy(ip,net.w->ap.ip,sizeof(ip)-1);
    net.fd=net.socket_fn(AF_INET,kind,0);
    if (net.fd<0 || nonblocking(net.fd)<0) return "Socket failed";
    struct sockaddr_in *a=&net.w->addr;
    a->sin_len=sizeof(*a);
    a->sin_family=AF_INET;
    a->sin_port=htons((unsigned short)port);
    if (net.bind_fn(net.fd,(struct sockaddr *)a,sizeof(*a))<0) return "Port busy";
    return NULL;
}

static int net_online(void) {
    return enabled && !quitting && net_present() && net.state(&net.w->state)==0 &&
           net.w->state==PSP_NET_APCTL_STATE_GOT_IP && nx_refresh()==0 && !nx_hw.low_ram;
}

static int start_worker(const char *name,SceKernelThreadEntry fn,int stack) {
    quitting=enabled=0;
    worker_id=sceKernelCreateThread(name,fn,0x36,stack,0,NULL);
    if (worker_id<0) return -1;
    if (sceKernelStartThread(worker_id,0,NULL)<0) {
        sceKernelDeleteThread(worker_id);
        worker_id=-1;
        return -1;
    }
    return 0;
}
static int stop_worker(void) {
    quitting=1;
    enabled=0;
    SceUInt timeout=1500000;
    if (worker_id>=0) {
        if (sceKernelWaitThreadEnd(worker_id,&timeout)<0) return -1;
        sceKernelDeleteThread(worker_id);
        worker_id=-1;
    }
    return 0;
}
static int network_row(int row,int action,int lang,char *label,unsigned ls,char *value,unsigned vs) {
    const char *title;
    switch(row) {
    case 0:
        title=NX_TEXT(lang,"Start / stop [X]","Вкл / выкл [X]","スタート [X]");
        if (action==NX_PANEL_APPLY && !quitting) {
            enabled=!enabled;
            status=enabled?"Connecting":"OFF";
        }
        snprintf(value,vs,"%s",status);
        break;
    case 1:
        title=NX_TEXT(lang,"Wi-Fi profile","Профиль Wi-Fi","Wi-Fi せってい");
        if (!enabled && action) profile=(profile+9+(action==NX_PANEL_PREV?-1:1))%10+1;
        snprintf(value,vs,"%d",profile);
        break;
    case 2:
        title="IP";
        snprintf(value,vs,"%s",enabled && ip[0]?ip:"-");
        break;
    case 3:
        title=NX_TEXT(lang,"Session key","Ключ сеанса","キー");
        snprintf(value,vs,"%s",enabled && ip[0]?secret:"-");
        break;
    default: return -1;
    }
    snprintf(label,ls,"%s",title);
    return 0;
}

