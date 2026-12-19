#include <assert.h>
#include "http.h"
static const char k[]="1234567890ABCDEF";
static int parse(const char *s) {
    Request r;
    char h[1024];
    strcpy(h,s); return parse_http(h,k,&r);
}
#define AUTH "X-Nexus-Key: 1234567890ABCDEF\r\n\r\n"
int main(void) {
    assert(parse("GET / HTTP/1.1\r\n\r\n")==ROOT);
    assert(parse("GET /saves HTTP/1.1\r\n\r\n")==DENIED);
    assert(parse("GET /pictures HTTP/1.0\r\n" AUTH)==PICTURES);
    assert(parse("GET /backup/ULUS10353-00 HTTP/1.1\r\n" AUTH)==BACKUP);
    assert(parse("GET /picture/shot%201.BMP HTTP/1.1\r\n" AUTH)==PICTURE);
    assert(parse("GET /picture/../key.bmp HTTP/1.1\r\n" AUTH)==BAD);
    assert(parse("GET /backup/%2E%2E HTTP/1.1\r\n" AUTH)==BAD);
    assert(parse("GET /backup/abc% HTTP/1.1\r\n" AUTH)==BAD);
    assert(parse("GET /backup/ef0: HTTP/1.1\r\n" AUTH)==BAD);
    assert(parse("PUT /wall/a.bmp HTTP/1.1\r\nContent-Length: 391734\r\n" AUTH)==WALL);
    assert(parse("PUT /wall/a.bmp HTTP/1.1\r\nContent-Length: 522294\r\n" AUTH)==WALL);
    assert(parse("PUT /wall/a.bmp HTTP/1.1\r\nTransfer-Encoding: chunked\r\n" AUTH)==BAD);
    assert(parse("PUT /wall/a.bmp HTTP/1.1\r\nContent-Length: 391734\r\nContent-Length: 3\r\n" AUTH)==BAD);
    assert(parse("PUT /wall/a.prx HTTP/1.1\r\nContent-Length: 391734\r\n" AUTH)==BAD);
    assert(parse("PUT /wall/a.bmp HTTP/1.1\r\nContent-Length: 9999999999999999\r\n" AUTH)==BAD);
    unsigned char b[512]={'B','M',[2]=54,[3]=250,[4]=5,[10]=54,[14]=40,[18]=224,[19]=1,[22]=16,[23]=1,[26]=1,[28]=24};
    assert(valid_wall(b,391734));
    b[30]=1;
    assert(!valid_wall(b,391734));
    tar_header(b,"ULUS10000","DATA.BIN",42);
    assert(!strcmp((char *)b,"DATA.BIN")&&!strcmp((char *)b+345,"SAVEDATA/ULUS10000"));
    assert(!strcmp((char *)b+124,"00000000052"));
    unsigned chk=0,actual=0;
    for (int i=148;i<154;++i) chk=8*chk+b[i]-'0';
    memset(b+148,' ',8);
    for (int i=0;i<512;++i) actual+=b[i];
    assert(actual==chk);
    puts("Cloud request, BMP and ustar PASS");
}
