#include "../client.h"
#define NX_IO_SIZE 64
#include "../nexus_cloud/network.h"
#include <psputils.h>
#include "pad.h"

static volatile int camera,usb;
static volatile unsigned received;

static int pad_sha(unsigned char *p,unsigned n,unsigned char *out) {
    return sceKernelUtilsSha1Digest(p,(u32)n,out);
}

static const char *run_joy(void) {
    const char *error=net_begin(27312,SOCK_DGRAM);
    if (error) return error;
    F(sceNetInetRecvfrom,recv_fn)=FN(sceNetInetRecvfrom,INET(0xC91142E4));
    if (!recv_fn) return "Recv unavailable";
    status="UDP :27312";
    nx_toast("Joy UDP :27312",ip,0xff55dd88);
    Pad pad={0};
    received=0;
    unsigned last_check=0;
    int active=0;
    while (enabled && !quitting) {
        unsigned now=sceKernelGetSystemTimeLow();
        if (now-last_check>=250000u) {
            if (!net_online()) return "Wi-Fi / RAM";
            last_check=now;
        }
        int changed=0;
        for (int i=0;i<8;i++) {
            NetWork *w=net.w;
            w->len=sizeof(w->peer);
            int n=(int)recv_fn(net.fd,w->data,sizeof(w->data),MSG_DONTWAIT,
                               (struct sockaddr *)&w->peer,&w->len);
            if (n<0) {
                int e=net.err();
                if (e!=11 && e!=35) return "Receive failed";
                break;
            }
            if (n!=PAD_PACKET) continue;
            uint8_t packet[PAD_PACKET];
            memcpy(packet,w->data,sizeof(packet));
            if (pad_decode(&pad,packet,n,camera,secret,pad_sha)) {
                ++received;
                changed=1;
            }
        }
        if (nx_paused()) {
            if (active) nx_push_pad(0,128,128,0);
            active=0;
        } else if (changed) {
            nx_push_pad(pad.buttons,pad.x,pad.y,PAD_TIMEOUT);
            active=1;
        }
        sceKernelDelayThread(5000);
    }
    return "OFF";
}

/* Optional PSPLINK USBHostFS async endpoint. Channel 4 maps to the
 * first application port (10004) in usbhostfs_pc. No network init on PSP.
 * ABI: https://github.com/pspdev/psplinkusb/blob/master/usbhostfs/usbasync.h */
typedef struct { unsigned char buf[4096]; int head,tail,count; } Endpoint;
#define HOSTFS(nid) nx_find("USBHostFS","USBHostFS_driver",nid)
static const char *run_usb(void) {
    net.uid=net.fd=-1;
    int (*reg)(unsigned,Endpoint *)=(void *)HOSTFS(0x75246D41);
    int (*unreg)(unsigned)=(void *)HOSTFS(0x587DDEDA);
    int (*read_timeout)(unsigned,unsigned char *,int,int)=(void *)HOSTFS(0xE4C00162);
    if (!reg || !unreg || !read_timeout) return "Need USBHostFS";
    if (nx_refresh()<0 || nx_hw.low_ram) return "LOW RAM";
    if (session_key()<0) return "RNG unavailable";
    int block=sceKernelAllocPartitionMemory(1,"NxUsbPad",PSP_SMEM_High,sizeof(Endpoint),NULL);
    if (block<0) return "LOW RAM";
    Endpoint *ep=sceKernelGetBlockHeadAddr(block);
    if (!ep || reg(4,ep)!=4) {
        sceKernelFreePartitionMemory(block);
        return "USB ch4 busy";
    }
    strcpy(ip,"USBHostFS ch4");
    status="USB :10004";
    received=0;
    Pad pad={0};
    PadStream stream={0};
    unsigned char bytes[8*PAD_PACKET];
    const char *result="OFF";
    while (enabled && !quitting) {
        if ((uintptr_t)read_timeout!=HOSTFS(0xE4C00162)) { result="USB detached"; break; }
        int n=read_timeout(4,bytes,sizeof(bytes),20000);
        int valid=0;
        if (n>0 && (unsigned)n<=sizeof(bytes)) {
            for (int i=0;i<n;++i) valid+=pad_feed(&stream,&pad,bytes[i],camera,secret,pad_sha);
            received+=valid;
            if (valid && !nx_paused()) nx_push_pad(pad.buttons,pad.x,pad.y,PAD_TIMEOUT);
        } else sceKernelDelayThread(1000);
    }
    if ((uintptr_t)unreg==HOSTFS(0x587DDEDA)) unreg(4);
    sceKernelFreePartitionMemory(block);
    return result;
}

static int joy_thread(SceSize size,void *arg) {
    (void)size; (void)arg;
    while (!quitting) {
        if (!enabled || nx_paused()) { sceKernelDelayThread(50000); continue; }
        unsigned k1=pspSdkSetK1(0);
        const char *result=usb ? run_usb() : run_joy();
        nx_push_pad(0,128,128,0);
        net_end();
        pspSdkSetK1(k1);
        enabled=0; status=result;
    }
    return 0;
}
static int plugin_start(void) {
    if (!nx_runtime || !nx_runtime->push_pad) return -1;
    return start_worker("NexusJoyRX",joy_thread,0x2000);
}
static int plugin_stop(void) {
    int rc=stop_worker();
    nx_push_pad(0,128,128,0);
    return rc;
}
static int panel_action(int row,int action,int lang,char *label,unsigned ls,char *value,unsigned vs) {
    if (row==1) {
        if (!enabled && action) {
            int index=usb?0:profile;
            index=(index+(action==NX_PANEL_PREV?10:1))%11;
            usb=!index;
            if (index) profile=index;
        }
        snprintf(label,ls,"USB / Wi-Fi");
        if (usb) snprintf(value,vs,"USBHostFS");
        else snprintf(value,vs,"UDP AP %d",profile);
        return 0;
    }
    if (row==2 && usb) {
        snprintf(label,ls,"USB");
        snprintf(value,vs,"ch4 / TCP 10004");
        return 0;
    }
    if (row<4) return network_row(row,action,lang,label,ls,value,vs);
    if (row==4) {
        if (action) camera=(camera+(action==NX_PANEL_PREV?2:1))%3;
        snprintf(label,ls,"%s",NX_TEXT(lang,"Right stick","Правый стик","みぎスティック"));
        snprintf(value,vs,"%s",camera==2?"Triangle/O/X/Sq":camera==1?"D-pad":"OFF");
    } else {
        snprintf(label,ls,"%s",NX_TEXT(lang,"Valid packets","Принято пакетов","パケット"));
        snprintf(value,vs,"%u",received);
    }
    return 0;
}
NX_PLUGIN("NexusJoy","Joy",6,NX_GAME)

