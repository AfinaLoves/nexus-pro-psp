#include "mod_loader.h"
#include "hot_reload.h"
#include "bridge_internal.h"
#include "ram_budget.h"
#include <pspkernel.h>
#include <pspsysmem_kernel.h>
#include <pspsdk.h>
#include <pspiofilemgr.h>
#include <string.h>
#include <stdio.h>

typedef struct {
    char name[MODLOADER_NAME_LEN+1];
    char path[sizeof(MODLOADER_DIR)+1+MODLOADER_NAME_LEN+4];
    int uid, stopped;
} ModEntry;
static ModEntry mods[MODLOADER_MAX];
static int count;

static int valid(int i) { return (unsigned)i < (unsigned)count; }
int mod_loader_count(void) { return count; }
const char *mod_loader_name(int i) { return valid(i) ? mods[i].name : ""; }
const char *mod_loader_path(int i) { return valid(i) ? mods[i].path : ""; }
int mod_loader_uid(int i) { return valid(i) && !mods[i].stopped ? mods[i].uid : -1; }
int mod_loader_loaded(int i) { return mod_loader_uid(i) >= 0; }

static int equal_name(const char *a, const char *b) {
    for (;;) {
        unsigned char x=*a++, y=*b++;
        if (x>='A' && x<='Z') x+=32;
        if (y>='A' && y<='Z') y+=32;
        if (x!=y) return 0;
        if (!x) return 1;
    }
}

static int add_file(const char *dir, const char *file) {
    size_t len = strlen(file);
    if (len < 5 || len > MODLOADER_NAME_LEN+4 || !equal_name(file+len-4, ".prx")) return -1;
    char name[MODLOADER_NAME_LEN+1];
    memcpy(name, file, len-4);
    name[len-4]=0;
    for (int i=0; i<count; i++)
        if (equal_name(name,mods[i].name)) return i; /* preferred device wins */
    if (count == MODLOADER_MAX) return -1;
    ModEntry *m = &mods[count];
    memcpy(m->name, name, len - 4);
    m->name[len - 4] = 0;
    snprintf(m->path,sizeof(m->path),"%s/%s",dir,file);
    m->uid = -1;
    m->stopped = 0;
    if (equal_name(name,"ambient_fx")) {
        SceModule *wm = sceKernelFindModuleByName("NexusAmbientFX");
        if (wm) m->uid = wm->modid;
    }
    return count++;
}

static const char *directory(int second) {
    return ((nexus_storage()[0]=='e') != second) ? "ef0:/seplugins/nexus_mods" : MODLOADER_DIR;
}

static int policy_id(const char *name);
static int mod_order_less(const ModEntry *a, const ModEntry *b) {
    int pa = policy_id(a->name), pb = policy_id(b->name);
    if (pa >= 0 && pb >= 0) return pa < pb;
    if (pa >= 0) return 1;
    if (pb >= 0) return 0;
    const char *sa = a->name, *sb = b->name;
    for (;;) {
        unsigned char ca = (unsigned char)*sa++, cb = (unsigned char)*sb++;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return ca < cb;
        if (!ca) return 0;
    }
}

void mod_loader_scan(void) {
    unsigned k1=pspSdkSetK1(0);
    int kept=0;
    for (int i=0;i<count;i++) {
        if (mods[i].uid >= 0 && sceKernelFindModuleByUID(mods[i].uid))
            mods[kept++]=mods[i];
    }
    count=kept;
    for (int d=0;d<1+(ram_budget_model()==5);d++) {
        const char *dir=directory(d);
        SceUID fd=sceIoDopen(dir);
        if (fd<0) continue;
        while (count<MODLOADER_MAX) {
            SceIoDirent de;
            memset(&de,0,sizeof(de));
            if (sceIoDread(fd,&de)<=0) break;
            if (!FIO_S_ISDIR(de.d_stat.st_mode)) add_file(dir,de.d_name);
        }
        sceIoDclose(fd);
    }
    /* Keep stable order so unloading a module never shifts indices under cursor */
    for (int i = 1; i < count; i++) {
        ModEntry key = mods[i];
        int j = i - 1;
        while (j >= 0 && mod_order_less(&key, &mods[j])) {
            mods[j + 1] = mods[j];
            j--;
        }
        mods[j + 1] = key;
    }
    pspSdkSetK1(k1);
}

static int switch_prx(int i) {
    if (!valid(i) || hot_reload_begin()<0) return 0;
    ModEntry *m=&mods[i];
    int rc=-1;
    if (m->uid>=0) {
        rc=hot_reload_stop(&m->uid,&m->stopped);
    } else if (!ram_budget_low()) {
        unsigned largest=sceKernelPartitionMaxFreeMemSize(1);
        unsigned reserve=(ram_budget_model()==1 ? 8u : 4u)*1024u;
        if (largest>64u*1024u*1024u || largest<reserve) ram_budget_fail(1);
        else if (ram_fits(largest,16384u,reserve)) rc=hot_reload_start(m->path,&m->uid,&m->stopped);
    }
    hot_reload_end();
    return rc==0;
}

enum { GAME=1, VSH=2 };
static const struct {
    const char *name;
    unsigned char scope,min_mb;
    const char *en, *ru, *jp;
} policy[]={
    {"ambient_fx",VSH,32,
     "Screen FX & patterns (Lite/Med/Ultra)",
     "Эффекты/узоры экрана (Lite/Med/Ultra)",
     "画面エフェクト・模様(3段階品質)"},
    {"nexus_bgm",GAME|VSH,32,
     "MP3/WAV player (NOTE+SELECT, GAME/VSH)",
     "Плеер MP3/WAV (NOTE+SELECT, XMB/Игра)",
     "MP3/WAV再生 (NOTE+SELECT, 両対応)"},
    {"nexus_cloud",VSH,32,
     "Local Wi-Fi HTTP server (walls & saves)",
     "Wi-Fi HTTP сервер в XMB (обои/сейвы)",
     "XMB用Wi-Fi HTTPサーバー(壁紙/セーブ)"},
    {"nexus_xmb",VSH,32,
     "File manager for ms0:/ISO/GAME in XMB",
     "Файловый менеджер ms0:/ISO в XMB",
     "XMB内のファイル管理(ms0:/ISO/GAME)"},
    {"nexus_fastio",GAME,64,
     "UMD/ISO read cache in P8/P9 (64MB PSP)",
     "Кэш чтения UMD/ISO в P8/P9 (64МБ PSP)",
     "P8/P9 UMD/ISO読込キャッシュ(64MB)"},
    {"nexus_tex",GAME,32,
     "Replace disc0 files from nexus_mods/tex",
     "Подмена файлов/текстур disc0 с карты",
     "disc0ファイル・テクスチャ差替え"},
    {"nexus_net",GAME|VSH,32,
     "Ad-Hoc peers, PDP loss test & Wi-Fi %",
     "Ad-Hoc пиры, тест потерь и Wi-Fi %",
     "Ad-Hoc通信状態とWi-Fi電波表示"},
    {"nexus_joy",GAME,32,
     "Use PC DualShock/pad over Wi-Fi or USB",
     "Геймпад с ПК по Wi-Fi или USBHostFS",
     "PCゲームパッド入力(Wi-Fi/USB接続)"},
    {"nexus_state",GAME,64,
     "Experimental LZ4 memory dump (64MB)",
     "Диагностический дамп ОЗУ LZ4 (64МБ)",
     "実験用LZ4メモリダンプ(64MB必須)"},
    {"nexus_compat",GAME,32,
     "Per-GameID compatibility hints DB",
     "Подсказки совместимости по GameID",
     "GameID別の互換性ヒント表示"},
    {"nexus_dev",GAME,32,
     "RAM partitions, threads, GE & 60Hz sites",
     "Монитор ОЗУ, потоков, GE и 60Hz точек",
     "メモリ/スレッド/GE/60Hz計測ツール"},
    {"nexus_audio3d",GAME,32,
     "Q15 3D spatial audio DSP (no reboot)",
     "3D звук Q15 в играх (без ребута)",
     "Q15立体音響DSP(再起動不要)"},
    {"nexus_shaders",GAME,32,
     "7 GE post-shaders & AA (frees on stop)",
     "7 GE пост-шейдеров и сглаживание",
     "7種GEポストシェーダー・AA補正"},
    {"nexus_saves",GAME,32,
     "Auto CRC save backups (3 slots) & restore",
     "Автобэкап сейвов по CRC (3 слота) и откат",
     "セーブ自動CRC保護(3枠)と復元"},
    {"nexus_macro",GAME,32,
     "Record & replay 4 combo macro slots",
     "Запись и повтор комбо-макросов (4 слота)",
     "マクロ記録・再生(4スロット)"}
};
#define NPOL ((int)(sizeof(policy)/sizeof(*policy)))
static unsigned enabled=1;
static int policy_id(const char *name) {
    for (int j=0;j<NPOL;j++) if (equal_name(name,policy[j].name)) return j;
    return -1;
}
const char *mod_loader_title(int i, int lang) {
    if (!valid(i)) return "";
    int j = policy_id(mods[i].name);
    if (j < 0) return mods[i].name;
    static const char *const en[] = {
        "Ambient Screen FX", "Background Music", "Wi-Fi Cloud (8080)", "XMB File Manager",
        "Disc Cache (64MB)", "Texture Replace", "Net / Ad-Hoc Monitor", "PC Gamepad (Joy)",
        "RAM Dump (LZ4)", "Compat Hints DB", "Dev Profiler", "3D Audio DSP",
        "GE Shaders & AA", "Save Backup (3x)", "Macro Recorder"
    };
    static const char *const ru[] = {
        "Эффекты экрана", "Фоновая музыка", "Wi-Fi Сервер", "Файлы (XMB)",
        "Кэш диска (64МБ)", "Подмена текстур", "Сеть и Wi-Fi", "Геймпад с ПК",
        "Снимок ОЗУ (LZ4)", "Советы игр", "Профилировщик", "3D Звук (DSP)",
        "GE Шейдеры / AA", "Бэкап сейвов", "Макросы (Комбо)"
    };
    static const char *const jp[] = {
        "画面エフェクト", "BGM プレイヤー", "Wi-Fi クラウド", "ファイル管理",
        "読込キャッシュ", "テクスチャ差替", "通信モニター", "PC ゲームパッド",
        "RAM ダンプ", "互換ヒント", "開発プロファイラ", "3D オーディオ",
        "GE シェーダー", "セーブ自動保存", "マクロ記録"
    };
    if ((unsigned)j >= sizeof(en) / sizeof(en[0])) return mods[i].name;
    return lang == 2 ? jp[j] : lang == 1 ? ru[j] : en[j];
}
const char *mod_loader_desc(int i, int lang) {
    if (!valid(i)) return "";
    int j=policy_id(mods[i].name);
    if (j<0) return lang==1 ? "Внешний PRX модуль (nexus_mods)" : lang==2 ? "外部PRXモジュール" : "External PRX module";
    return lang==2 ? policy[j].jp : lang==1 ? policy[j].ru : policy[j].en;
}
const char *mod_loader_restriction(int i) {
    if (!valid(i) || mods[i].uid>=0) return NULL;
    int j=policy_id(mods[i].name);
    if (j<=0) return NULL; /* Keep manual AmbientFX support in GAME. */
    if (!(policy[j].scope & (nexus_ext_is_vsh()?VSH:GAME)))
        return policy[j].scope==GAME ? "GAME only" : "VSH only";
    if (policy[j].min_mb==64 && ram_budget_model()==1) return "64 MB required";
    return NULL;
}

static int preferences(int save) {
    char path[48],tmp[48],bak[48],data[512];
    snprintf(path,sizeof(path),"%s/seplugins/nexus_mods.ini",nexus_storage());
    snprintf(tmp,sizeof(tmp),"%s/seplugins/nexus_mods.ini.tmp",nexus_storage());
    snprintf(bak,sizeof(bak),"%s/seplugins/nexus_mods.ini.bak",nexus_storage());
    if (!save) enabled=1;
    unsigned k1 = pspSdkSetK1(0);
    int rc = -1;
    int fd=sceIoOpen(save?tmp:path,save ? PSP_O_WRONLY|PSP_O_CREAT|PSP_O_TRUNC : PSP_O_RDONLY,0666);
    if (!save && fd<0) fd=sceIoOpen(bak,PSP_O_RDONLY,0);
    if (fd<0) goto done;
    int ok=0;
    if (save) {
        unsigned n=0;
        for (int j=0;j<NPOL;j++) {
            int k=snprintf(data+n,sizeof(data)-n,"%s=%u\r\n",policy[j].name,(enabled>>j)&1u);
            if (k<=0 || (unsigned)k>=sizeof(data)-n) { sceIoClose(fd); goto done; }
            n+=k;
        }
        ok=sceIoWrite(fd,data,n)==(int)n;
    } else {
        int n=sceIoRead(fd,data,sizeof(data));
        if (n>0 && n<(int)sizeof(data)) {
            data[n]=0;
            char *line=data;
            while (*line) {
                char *next=line;
                while (*next && *next!='\r' && *next!='\n') next++;
                if (*next) *next++=0;
                char *eq=line;
                while (*eq && *eq!='=') eq++;
                if (*eq && (eq[1]=='0' || eq[1]=='1') && !eq[2]) {
                    *eq=0;
                    int j=policy_id(line);
                    if (j>=0) enabled=(enabled & ~(1u<<j)) | ((unsigned)(eq[1]-'0')<<j);
                }
                line=next;
            }
            ok=1;
        }
    }
    if (sceIoClose(fd)<0 || !ok) {
        if (save) sceIoRemove(tmp);
        goto done;
    }
    if (save) {
        SceIoStat st;
        int previous=sceIoGetstat(path,&st)>=0;
        if (previous) {
            sceIoRemove(bak);
            if (sceIoRename(path,bak)<0) { sceIoRemove(tmp); goto done; }
        }
        if (sceIoRename(tmp,path)<0) {
            if (previous) sceIoRename(bak,path);
            sceIoRemove(tmp);
            goto done;
        }
        sceIoRemove(bak);
    }
    rc = 0;
done:
    pspSdkSetK1(k1);
    return rc;
}
int mod_loader_toggle_live(int i) {
    if (mod_loader_restriction(i) || !switch_prx(i)) return 0;
    return 1;
}
int mod_loader_autoload_enabled(int i) {
    if (!valid(i)) return 0;
    int j = policy_id(mods[i].name);
    if (j < 0) return 0;
    return ((enabled >> j) & 1u) != 0u;
}
int mod_loader_toggle_autoload(int i) {
    if (!valid(i)) return 0;
    int j = policy_id(mods[i].name);
    if (j < 0) return 0;
    enabled ^= (1u << j);
    return (preferences(1) < 0) ? 2 : 1;
}
int mod_loader_toggle(int i) {
    if (mod_loader_restriction(i) || !switch_prx(i)) return 0;
    int j=policy_id(mods[i].name);
    if (j>=0 && (j || nexus_ext_is_vsh())) {
        if (mod_loader_loaded(i)) enabled|=1u<<j;
        else enabled&=~(1u<<j);
        if (preferences(1)<0) return 2;
    }
    return 1;
}
void mod_loader_autoload(void) {
    preferences(0);
    mod_loader_scan();
    for (int j=0;j<NPOL;j++) {
        if (!(enabled&(1u<<j)) || !(policy[j].scope & (nexus_ext_is_vsh()?VSH:GAME))) continue;
        for (int i=0;i<count;i++) if (mods[i].uid<0 && equal_name(mods[i].name,policy[j].name)) {
            if (!mod_loader_restriction(i)) switch_prx(i);
            break;
        }
    }
}
void mod_loader_trim(int leaving_vsh) {
    for (int i=count-1;i>=0;i--) {
        int j=policy_id(mods[i].name);
        if (j>0 && mods[i].uid>=0 && (!leaving_vsh || policy[j].scope==VSH)) switch_prx(i);
    }
}

int mod_loader_unload_all(void) {
    if (hot_reload_begin()<0) return -1;
    int rc=0;
    for (int i=count-1;i>=0;i--)
        if (mods[i].uid>=0 && hot_reload_stop(&mods[i].uid,&mods[i].stopped)<0) rc=-1;
    hot_reload_end();
    return rc;
}

static volatile int s_req_toggle = -1;
static volatile int s_req_auto   = -1;
static volatile int s_req_scan   = 0;

void mod_loader_request_scan(void) {
    int irq = sceKernelCpuSuspendIntr();
    s_req_scan = 1;
    sceKernelCpuResumeIntr(irq);
}
int mod_loader_request_toggle(int i) {
    if (!valid(i) || mod_loader_restriction(i)) return -1;
    int irq = sceKernelCpuSuspendIntr();
    s_req_toggle = i;
    sceKernelCpuResumeIntr(irq);
    return 0;
}
int mod_loader_consume_toggle(int *out_idx) {
    int irq = sceKernelCpuSuspendIntr();
    int v = s_req_toggle;
    if (v >= 0) s_req_toggle = -1;
    sceKernelCpuResumeIntr(irq);
    if (v < 0) return 0;
    if (out_idx) *out_idx = v;
    return 1;
}
int mod_loader_request_autoload_toggle(int i) {
    if (!valid(i)) return -1;
    int irq = sceKernelCpuSuspendIntr();
    s_req_auto = i;
    sceKernelCpuResumeIntr(irq);
    return 0;
}
int mod_loader_consume_autoload_toggle(int *out_idx) {
    int irq = sceKernelCpuSuspendIntr();
    int v = s_req_auto;
    if (v >= 0) s_req_auto = -1;
    sceKernelCpuResumeIntr(irq);
    if (v < 0) return 0;
    if (out_idx) *out_idx = v;
    return 1;
}
int mod_loader_consume_scan(void) {
    int irq = sceKernelCpuSuspendIntr();
    int v = s_req_scan;
    s_req_scan = 0;
    sceKernelCpuResumeIntr(irq);
    return v;
}
