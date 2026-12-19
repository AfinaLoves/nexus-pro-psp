#include "../client.h"
#define NX_IO_SIZE 4096
#include "network.h"
#include "http.h"
#include "page.h"

static F(sceNetInetSend, transmit);
static F(sceNetInetRecv, receive);
static volatile unsigned downloads, uploads;
static unsigned last_check;
static int client;

/* Worker serializes clients. No blocking socket calls or per-request heap. */
static int ready(void) {
    if (!enabled || quitting) return 0;
    unsigned now=sceKernelGetSystemTimeLow();
    if (now-last_check>=250000u) {
        last_check=now;
        if (!net_online() || !sceKernelFindModuleByName("vsh_module")) return 0;
    }
    return 1;
}
static int transfer(int writing,unsigned char *p,unsigned n) {
    unsigned start=sceKernelGetSystemTimeLow();
    while (ready()) {
        int got=writing ? (int)transmit(client,p,n,MSG_DONTWAIT) :
                          (int)receive(client,p,n,MSG_DONTWAIT);
        if (got>=0) return got<=(int)n?got:-1;
        int e=net.err();
        if ((e!=11 && e!=35) || (unsigned)sceKernelGetSystemTimeLow()-start>5000000u) break;
        sceKernelDelayThread(2000);
    }
    return -1;
}
static int send_bytes(const void *src,unsigned n) {
    const unsigned char *p=src;
    while (n) {
        unsigned piece=n>NX_IO_SIZE?NX_IO_SIZE:n, off=0;
        if (p!=net.w->data) memcpy(net.w->data,p,piece);
        while (off<piece) {
            int k=transfer(1,net.w->data+off,piece-off);
            if (k<=0) return -1;
            off+=(unsigned)k;
        }
        p+=piece; n-=piece;
    }
    return 0;
}
static int header(int code,const char *type,int length) {
    char out[256], len[40]={0};
    if (length>=0) snprintf(len,sizeof(len),"Content-Length: %d\r\n",length);
    int n=snprintf(out,sizeof(out),"HTTP/1.1 %d %s\r\nContent-Type: %s\r\n%s"
        "Connection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "X-Frame-Options: DENY\r\nReferrer-Policy: no-referrer\r\n\r\n",
        code,code==200?"OK":"Error",type,len);
    return n>0 && n<(int)sizeof(out)?send_bytes(out,n):-1;
}
static void reply(int code,const char *msg) {
    int n=(int)strlen(msg);
    if (!header(code,"text/plain",n)) send_bytes(msg,n);
}
static int stream_file(const char *path,int n,int raw) {
    int fd=sceIoOpen(path,PSP_O_RDONLY,0);
    if (fd<0) { if (raw) reply(404,"Missing file"); return -1; }
    int ok=!raw || !header(200,"application/octet-stream",n);
    while (ok && n>0) {
        int got=sceIoRead(fd,net.w->data,n>NX_IO_SIZE?NX_IO_SIZE:n);
        if (got<=0 || send_bytes(net.w->data,got)<0) ok=0;
        else n-=got;
    }
    sceIoClose(fd);
    return ok?0:-1;
}
static void listing(int pictures) {
    char path[40];
    snprintf(path,sizeof(path),"%s/%s",nx_hw.storage,pictures?"PICTURE":"PSP/SAVEDATA");
    int dir=sceIoDopen(path);
    if (dir<0) { reply(404,"Directory unavailable"); return; }
    if (!header(200,"text/plain",-1)) {
        SceIoDirent de;
        while (ready()) {
            memset(&de,0,sizeof(de));
            if (sceIoDread(dir,&de)<=0) break;
            if (!name_ok(de.d_name)) continue;
            if (pictures ? (!FIO_S_ISREG(de.d_stat.st_mode) || !image(de.d_name,0))
                         : !FIO_S_ISDIR(de.d_stat.st_mode)) continue;
            if (send_bytes(de.d_name,strlen(de.d_name))<0 || send_bytes("\n",1)<0) break;
        }
    }
    sceIoDclose(dir);
}

static int archive_pass(const char *folder,int write) {
    char base[132],path[244];
    snprintf(base,sizeof(base),"%s/PSP/SAVEDATA/%s",nx_hw.storage,folder);
    int dir=sceIoDopen(base);
    if (dir<0) return -1;
    unsigned total=1024;
    SceIoDirent de;
    int rc=-1;
    while (ready()) {
        memset(&de,0,sizeof(de));
        int got=sceIoDread(dir,&de);
        if (got==0) { rc=(int)total; break; }
        if (got<0) break;
        if (!strcmp(de.d_name,".") || !strcmp(de.d_name,"..")) continue;
        /* Never call an incomplete archive a successful save backup. */
        if (!name_ok(de.d_name) || !FIO_S_ISREG(de.d_stat.st_mode) ||
            de.d_stat.st_size<0 || de.d_stat.st_size>0x3fffffff) break;
        unsigned n=(unsigned)de.d_stat.st_size, pad=(0u-n)&511;
        if (total>0x7fffffffu-512-n-pad) break;
        total+=512+n+pad;
        if (!write) continue;
        tar_header(net.w->data,folder,de.d_name,n);
        snprintf(path,sizeof(path),"%s/%s",base,de.d_name);
        if (send_bytes(net.w->data,512)<0 || stream_file(path,n,0)<0) break;
        memset(net.w->data,0,pad);
        if (send_bytes(net.w->data,pad)<0) break;
    }
    sceIoDclose(dir);
    return rc;
}
static void backup(const char *folder) {
    int n=archive_pass(folder,0);
    if (n<0) { reply(422,"Unsupported save directory or read error"); return; }
    if (header(200,"application/x-tar",n)<0 || archive_pass(folder,1)!=n) return;
    memset(net.w->data,0,1024);
    if (!send_bytes(net.w->data,1024)) ++downloads;
}

static void upload(const Request *req,unsigned buffered) {
    unsigned char *p=net.w->data;
    while (buffered<54) {
        int n=transfer(0,p+buffered,54-buffered);
        if (n<=0) return;
        buffered+=(unsigned)n;
    }
    if (buffered>req->size || !valid_wall(p,req->size)) {
        reply(400,"Expected a 480x272 uncompressed 24/32 bit BMP"); return;
    }
    char path[140];
    snprintf(path,sizeof(path),"%s/seplugins/waifu/%s",nx_hw.storage,req->leaf);
    SceIoStat st;
    if (sceIoGetstat(path,&st)>=0) { reply(409,"Choose a new file name"); return; }
    int fd=sceIoOpen(path,PSP_O_WRONLY|PSP_O_CREAT|PSP_O_EXCL,0666);
    if (fd<0) { reply(409,"Cannot create new file"); return; }
    unsigned left=req->size;
    while (left && ready()) {
        int n=buffered ? (int)buffered : transfer(0,p,left>NX_IO_SIZE?NX_IO_SIZE:left);
        if (n<=0 || sceIoWrite(fd,p,(unsigned)n)!=n) break;
        left-=(unsigned)n;
        buffered=0;
    }
    if (sceIoClose(fd)<0 || left) {
        sceIoRemove(path); /* only the exclusively created partial upload */
        reply(500,"Incomplete upload");
    } else { ++uploads; reply(200,"Saved"); }
}

static void serve(void) {
    char h[2049];
    unsigned count=0,start=sceKernelGetSystemTimeLow();
    unsigned char *p=net.w->data;
    for (;;) {
        if (count>=2048 || (unsigned)sceKernelGetSystemTimeLow()-start>6000000u) {
            reply(400,"Header too long"); return;
        }
        int n=transfer(0,p,2048-count);
        if (n<=0) return;
        unsigned i=0;
        for (;i<(unsigned)n;++i) {
            if (!p[i]) { reply(400,"Invalid header"); return; }
            h[count++]=(char)p[i];
            if (count<4 || memcmp(h+count-4,"\r\n\r\n",4)) continue;
            h[count]=0;
            unsigned body=(unsigned)n-i-1;
            memmove(p,p+i+1,body);
            Request req;
            int route=parse_http(h,secret,&req);
            if (route==ROOT) {
                if (!header(200,"text/html; charset=utf-8",sizeof(home_page)-1))
                    send_bytes(home_page,sizeof(home_page)-1);
            } else if (route==PICTURES || route==SAVES) listing(route==PICTURES);
            else if (route==PICTURE) {
                char path[128]; SceIoStat st;
                snprintf(path,sizeof(path),"%s/PICTURE/%s",nx_hw.storage,req.leaf);
                if (sceIoGetstat(path,&st)<0 || !FIO_S_ISREG(st.st_mode) ||
                    st.st_size<0 || st.st_size>0x7fffffff) reply(404,"Missing picture");
                else if (!stream_file(path,(int)st.st_size,1)) ++downloads;
            } else if (route==WALL) upload(&req,body);
            else if (route==BACKUP) backup(req.leaf);
            else if (route==DENIED) { sceKernelDelayThread(150000); reply(403,"Check session key"); }
            else reply(400,"Invalid request or filename");
            return;
        }
    }
}
static const char *run_cloud(void) {
    const char *error=net_begin(8080,SOCK_STREAM);
    if (error) return error;
    F(sceNetInetListen,listen_fn)=FN(sceNetInetListen,INET(0xD10A1A7A));
    F(sceNetInetAccept,accept_fn)=FN(sceNetInetAccept,INET(0xDB094E1B));
    transmit=FN(sceNetInetSend,INET(0x7AA671BC));
    receive=FN(sceNetInetRecv,INET(0xCDA85C99));
    if (!listen_fn || !accept_fn || !transmit || !receive || listen_fn(net.fd,2)<0)
        return "Listen failed";
    status="HTTP :8080";
    nx_toast("Cloud :8080",ip,0xff55dd88);
    while (ready()) {
        net.w->len=sizeof(net.w->peer);
        client=accept_fn(net.fd,(struct sockaddr *)&net.w->peer,&net.w->len);
        if (client>=0) {
            if (!nonblocking(client)) serve();
            if (net_present()) net.close_fn(client);
        } else {
            int e=net.err();
            if (e!=11 && e!=35) return "Accept failed";
            sceKernelDelayThread(20000);
        }
    }
    return enabled?"Wi-Fi / RAM":"OFF";
}
static int cloud_thread(SceSize size,void *arg) {
    (void)size; (void)arg;
    while (!quitting) {
        if (!enabled || nx_paused()) { sceKernelDelayThread(50000); continue; }
        unsigned k1=pspSdkSetK1(0);
        const char *result=run_cloud();
        net_end();
        pspSdkSetK1(k1);
        enabled=0; status=result;
    }
    return 0;
}
static int plugin_start(void) { return start_worker("NexusHTTP",cloud_thread,0x3000); }
static int plugin_stop(void) { return stop_worker(); }
static int panel_action(int row,int action,int lang,char *label,unsigned ls,char *value,unsigned vs) {
    if (row<4) return network_row(row,action,lang,label,ls,value,vs);
    snprintf(label,ls,"%s",NX_TEXT(lang,"Downloads / uploads","Скачано / загружено","ダウン / アップ"));
    snprintf(value,vs,"%u / %u",downloads,uploads);
    return 0;
}
NX_PLUGIN("NexusCloud","Cloud",5,NX_VSH)

