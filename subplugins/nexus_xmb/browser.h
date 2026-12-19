#ifndef NX_BROWSER_H
#define NX_BROWSER_H
#include <string.h>
#include <stdint.h>
static int valid_component(const char *s) {
    if (!*s || !strcmp(s,".") || !strcmp(s,"..")) return 0;
    for (;*s;s++) if ((unsigned char)*s<32 || *s=='/' || *s=='\\' || *s==':') return 0;
    return 1;
}
static int is_ini(const char *name) {
    size_t n=strlen(name);
    if (n<5) return 0;
    const char *s=name+n-4;
    return s[0]=='.' && (s[1]|32)=='i' && (s[2]|32)=='n' && (s[3]|32)=='i';
}
/* Take up to 20 glyphs, never split a multibyte sequence at a row edge.
 * Control characters cannot inject an additional menu line. */
static unsigned text_row(char out[61],const char *in,unsigned available) {
    unsigned used=0,pos=0,count=0;
    while (used<available && count<20) {
        unsigned char c=(unsigned char)in[used];
        if (c=='\n') { ++used; break; }
        if (c=='\r') {
            ++used;
            if (used<available && in[used]=='\n') ++used;
            break;
        }
        unsigned n=1;
        if (c>=0xc2 && c<=0xdf) n=2;
        else if (c>=0xe0 && c<=0xef) n=3;
        else if (c>=0xf0 && c<=0xf4) n=4;
        if (used+n>available) n=1;
        for (unsigned j=1;j<n;++j) if ((in[used+j]&0xc0)!=0x80) n=1;
        if (n==4 || (n==1 && c>=128)) out[pos++]='?';
        else if (c<32) out[pos++]=' ';
        else { memcpy(out+pos,in+used,n); pos+=n; }
        used+=n;
        ++count;
    }
    out[pos]=0;
    return used;
}
static int armed_now(int armed,uint32_t start,uint32_t now) {
    return armed && now-start<4000000u;
}
#endif
