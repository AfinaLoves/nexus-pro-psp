#include "browser.h"
#include <assert.h>
int main(void) {
    assert(!valid_component("..") && !valid_component(".") && !valid_component(""));
    assert(!valid_component("foo/bar") && !valid_component("flash0:") && !valid_component("\\"));
    assert(valid_component("abc..ini") && is_ini("a.INI") && !is_ini("a.ini.txt"));
    char out[61];
    const char *line="foo\r\nbar";
    assert(text_row(out,line,8)==5 && !strcmp(out,"foo"));
    assert(text_row(out,line+5,3)==3 && !strcmp(out,"bar"));
    const char *jp="あいうえおあいうえおあいうえおあいうえおい";
    assert(text_row(out,jp,strlen(jp))==60 && strlen(out)==60);
    assert(text_row(out,"\xe3",1)==1 && !strcmp(out,"?"));
    assert(armed_now(1,UINT32_MAX-50,20) && !armed_now(0,20,20));
    assert(!armed_now(1,100,4000100));
    return 0;
}
