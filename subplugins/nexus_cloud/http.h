#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { BAD=400, DENIED=403, ROOT=1, PICTURES, SAVES, PICTURE, BACKUP, WALL };
typedef struct { char leaf[97]; unsigned size; int route; } Request;

static int name_ok(const char *s) {
    unsigned n=0;
    for (; s[n]; ++n) {
        unsigned c=(unsigned char)s[n];
        if (n>=96 || !((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
          c=='_'||c=='-'||c=='.'||c==' ')) return 0;
    }
    return n && s[0]!='.' && s[0]!=' ' && s[n-1]!=' ' && s[n-1]!='.' && !strstr(s,"..");
}
static int same(const char *s,const char *t) {
    while (*s&&*t) {
        int a=*s++, b=*t++;
        if (a>='A'&&a<='Z') a+=32;
        if (b>='A'&&b<='Z') b+=32;
        if (a!=b) return 0;
    }
    return *s==*t;
}
static int image(const char *s,int bmp_only) {
    const char *ext=strrchr(s,'.');
    return ext && (same(ext,".bmp") || (!bmp_only &&
        (same(ext,".jpg") || same(ext,".png") || same(ext,".jpeg"))));
}
static int leaf_decode(const char *s,char leaf[97]) {
    int pos=0;
    while (*s) {
        if (pos>=96) return 0;
        if (*s=='%') {
            if (s[1]!='2'||s[2]!='0') return 0;
            leaf[pos++]=' '; s+=3;
        } else leaf[pos++]=*s++;
    }
    leaf[pos]=0;
    return name_ok(leaf);
}
static uint32_t le32(const unsigned char *p) {
    return p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static int valid_wall(const unsigned char *p, unsigned bytes) {
    uint32_t h=le32(p+22);
    return p[0]=='B' && p[1]=='M' && le32(p+2)==bytes && le32(p+10)==54 &&
        le32(p+14)==40 && le32(p+18)==480 && (h==272 || h==0u-272u) &&
        p[26]==1 && !p[27] && (p[28]==24 || p[28]==32) && !p[29] &&
        !le32(p+30) && bytes==54u+480u*272u*(p[28]/8u);
}

/* Caller passes one complete, NUL-terminated header, never the body. */
static int parse_http(char *header,const char *secret,Request *r) {
    char *end=strstr(header,"\r\n");
    if (!end) return BAD;
    *end=0;
    int put=!strncmp(header,"PUT ",4);
    if (!put && strncmp(header,"GET ",4)) return BAD;
    char *path=header+4, *version=strchr(path,' ');
    if (!version) return BAD;
    *version++=0;
    if (strcmp(version,"HTTP/1.1") && strcmp(version,"HTTP/1.0")) return BAD;
    int seen_key=0, seen_len=0;
    r->size=0;
    for (char *h=end+2; *h && *h!='\r'; h=end+2) {
        end=strstr(h,"\r\n");
        if (!end) return BAD;
        *end=0;
        char *v=strchr(h,':');
        if (!v) return BAD;
        *v++=0;
        while (*v==' '||*v=='\t') ++v;
        if (same(h,"transfer-encoding") || same(h,"expect")) return BAD;
        if (same(h,"x-nexus-key")) {
            if (seen_key++ || strlen(v)!=16) return DENIED;
            unsigned bad=0;
            for (int i=0;i<16;++i) bad|=(unsigned)(v[i]^secret[i]);
            if (bad) return DENIED;
        }
        if (same(h,"content-length")) {
            if (seen_len++ || !*v) return BAD;
            while (*v) {
                unsigned d=(unsigned)(*v++-'0');
                if (d>9 || r->size>60000) return BAD;
                r->size=r->size*10+d;
            }
        }
    }
    if (!put && r->size) return BAD;
    if (!put && !strcmp(path,"/")) return ROOT;
    if (!seen_key) return DENIED;
    if (put) {
        if (strncmp(path,"/wall/",6) || !leaf_decode(path+6,r->leaf) || !image(r->leaf,1)) return BAD;
        return r->size==391734 || r->size==522294 ? WALL:BAD;
    }
    if (!strcmp(path,"/pictures")) return PICTURES;
    if (!strcmp(path,"/saves")) return SAVES;
    if (!strncmp(path,"/picture/",9) && leaf_decode(path+9,r->leaf) && image(r->leaf,0)) return PICTURE;
    if (!strncmp(path,"/backup/",8) && leaf_decode(path+8,r->leaf)) return BACKUP;
    return BAD;
}

/* POSIX ustar. Keep the savedata directory as the prefix, so a PC extraction
 * produces exactly SAVEDATA/<title>/<file> beneath the chosen destination. */
static void octal(unsigned char *p, unsigned width, unsigned n) {
    p[--width]=0;
    while (width) { p[--width]=(unsigned char)('0'+(n&7)); n>>=3; }
}
static void tar_header(unsigned char *p,const char *folder,const char *file,unsigned size) {
    memset(p,0,512);
    memcpy(p,file,strlen(file));
    octal(p+100,8,0644); octal(p+108,8,0); octal(p+116,8,0);
    octal(p+124,12,size); octal(p+136,12,0);
    memset(p+148,' ',8); p[156]='0';
    memcpy(p+257,"ustar",5); memcpy(p+263,"00",2);
    memcpy(p+345,"SAVEDATA/",9); memcpy(p+354,folder,strlen(folder));
    unsigned sum=0;
    for (int i=0;i<512;++i) sum+=p[i];
    octal(p+148,7,sum);
}
