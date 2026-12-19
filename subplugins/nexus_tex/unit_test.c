#include <assert.h>
#include "redirect.h"

int main(void) {
    char out[160];
    const char root[]="ef0:/seplugins/nexus_mods/tex/ULUS12345/";
    assert(tex_game_id("ULUS12345") && !tex_game_id("ULUS12/45") &&
           !tex_game_id("UNKNOWN") && !tex_game_id(NULL));
    assert(tex_redirect("disc0:/PSP_GAME/USRDIR/Ui/menu.txt",root,out,sizeof(out)));
    assert(!strcmp(out,"ef0:/seplugins/nexus_mods/tex/ULUS12345/Ui/menu.txt"));
    assert(tex_redirect("DISC0:/PSP_GAME/USRDIR/A.GIM",root,out,sizeof(out)));
    assert(!tex_redirect("disc0:/PSP_GAME/USRDIR/A.GIM",root,out,strlen(out)));
    const char *bad[] = {
        "", "disc0:/", "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN", "ms0:/PSP_GAME/USRDIR/foo.txt",
        "disc0:/PSP_GAME/USRDIR/.. /a.bmp", "disc0:/PSP_GAME/USRDIR/../a.bmp",
        "disc0:/PSP_GAME/USRDIR/foo.PRX", "disc0:/PSP_GAME/USRDIR/A.elf ",
        "disc0:/PSP_GAME/USRDIR/music//1.wav", "disc0:/PSP_GAME/USRDIR/ef0:/test.dat",
        "disc0:/PSP_GAME/USRDIR/a\\..\\x.png", "disc0:/PSP_GAME/USRDIR/",
        "disc0:/PSP_GAME/USRDIR/eboot.bin", "disc0:/PSP_GAME/USRDIR/stage."
    };
    for (unsigned i=0; i<sizeof(bad)/sizeof(*bad); ++i)
        assert(!tex_redirect(bad[i],root,out,sizeof(out)));
    puts("nexus_tex: replacement path checks PASS");
    return 0;
}
