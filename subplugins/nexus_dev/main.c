#include "../client.h"
#include <pspsysmem_kernel.h>
#include "profiler.h"

static Profile stats;
static unsigned partition,thread,site;

static void collect(unsigned kind,unsigned now,unsigned ra,unsigned arg) {
    int key=sceKernelCpuSuspendIntr();
    capture(&stats,kind,now,ra,arg);
    sceKernelCpuResumeIntr(key);
}
static unsigned select_index(unsigned i,int action,unsigned n) {
    if (!n) return 0;
    return (i+(action==NX_PANEL_PREV?n-1:!!action))%n;
}
static void thread_info(int action,char *l,unsigned z,char *v,unsigned m) {
    SceUID ids[128];
    int count=0;
    int got=sceKernelGetThreadmanIdList(SCE_KERNEL_TMID_Thread,ids,128,&count);
    snprintf(l,z,"Threads %d",count);
    SceKernelThreadInfo info={.size=sizeof(info)};
    if (!got && count>0) got=count;
    if (got>128) got=128;
    if (got<=0) { snprintf(v,m,"--"); return; }
    thread=select_index(thread,action,got);
    if (sceKernelReferThreadStatus(ids[thread],&info)<0) { snprintf(v,m,"--"); return; }
    snprintf(l,z,"Thread %u/%d P%d",thread+1,count,info.currentPriority);
    snprintf(v,m,"%.13s %02X",info.name,(unsigned)info.status);
}
static int panel_action(int row,int action,int lang,char *l,unsigned z,char *v,unsigned m) {
    (void)lang;
    static const unsigned parts[]={1,2,6,8};
    if (row==0) {
        partition=select_index(partition,action,4);
        unsigned p=parts[partition];
        unsigned a=sceKernelPartitionTotalFreeMemSize(p), b=sceKernelPartitionMaxFreeMemSize(p);
        snprintf(l,z,"P%u free / max",p);
        if (a>0x4000000u || b>a) snprintf(v,m,"--");
        else snprintf(v,m,"%u/%u KiB",a>>10,b>>10);
    } else if (row==1) thread_info(action,l,z,v,m);
    else if (row==2 || row==3) {
        unsigned t=row==2 ? stats.frame_us : stats.ge_us;
        snprintf(l,z,"%s",row==2 ? "Frame" : "GE queue-sync");
        if (t) snprintf(v,m,"%u.%03u ms",t/1000,t%1000);
        else snprintf(v,m,"--");
    } else if (row==4) {
        static const char *const names[]={"Delay","VBlank","Clock"};
        Site item={0};
        int key=sceKernelCpuSuspendIntr();
        unsigned n=candidates(&stats,0,&item);
        site=select_index(site,action,n);
        if (site) candidates(&stats,site,&item);
        sceKernelCpuResumeIntr(key);
        snprintf(l,z,"60Hz %u/%u",n?site+1:0,n);
        if (!n) snprintf(v,m,"--");
        else snprintf(v,m,"%s %08X +%u",names[item.kind-NX_DELAY],item.pc,item.score);
    } else {
        int key=sceKernelCpuSuspendIntr();
        if (action==NX_PANEL_APPLY) { memset(&stats,0,sizeof(stats)); site=0; }
        else if (action) stats.hold^=1;
        sceKernelCpuResumeIntr(key);
        snprintf(l,z,"Capture");
        snprintf(v,m,"%s [X] Reset",stats.hold?"Hold":"Live");
    }
    return 0;
}
static int plugin_start(void) { return nx_set_probe(collect); }
static int plugin_stop(void) { return nx_set_probe(NULL); }
NX_PLUGIN("NexusDev","Dev profiler",6,NX_GAME)
