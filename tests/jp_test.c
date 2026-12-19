#include "../src/i18n/lang_jp.h"
#include "../src/ui/renderer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check_glyph(const char *s, int advance) {
    u32 pixels[8 * 14] = {0}, missing[8 * 14] = {0};
    NexusDrawTarget t = {pixels, 8, 8, 14, PSP_DISPLAY_PIXEL_FORMAT_8888, 1};
    u32 col = COLOR_RGBA(255, 0, 0, 128);
    assert(renderer_get_text_width_font(s, NEXUS_FONT_MICRO) == advance);
    assert(renderer_get_text_width(s) == advance);
    renderer_t_draw_text_font(&t, 0, 0, s, col, NEXUS_FONT_BODY);
    t.vram = missing;
    renderer_t_draw_text_font(&t, 0, 0, "?", col, NEXUS_FONT_BODY);
    assert(memcmp(missing, pixels, sizeof pixels) != 0);
    int coverage = 0;
    for (unsigned i = 0; i < sizeof pixels / sizeof *pixels; i++) {
        if (!pixels[i]) continue;
        /* Premultiplied and confined to the glyph cell. */
        assert(pixels[i] == 0x80000080u && (int)(i % 8) < advance);
        ++coverage;
    }
    assert(coverage);
}

static void check_kana(int first, int last, int advance) {
    for (int c = first; c <= last; c++) {
        char s[] = {(char)(0xe0 | (c >> 12)), (char)(0x80 | ((c >> 6) & 63)),
                    (char)(0x80 | (c & 63)), 0};
        check_glyph(s, advance);
    }
}

int main(void) {
    i18n_init();
    assert(i18n_get_language() == NEXUS_LANG_EN);
    i18n_toggle_language();
    assert(i18n_get_language() == NEXUS_LANG_RU);
    i18n_toggle_language();
    assert(i18n_get_language() == 2);
    i18n_set_language(NEXUS_LANG_COUNT);
    assert(i18n_get_language() == NEXUS_LANG_JP);
    assert(!strcmp(i18n_get_language_name(NEXUS_LANG_JP), "日本語"));
    assert(!strcmp(TR(STR_SYS_LANGUAGE), "表示言語"));
    assert(!TR((NexusStringId)-1)[0] && !TR(STR_I18N_COUNT)[0]);
    int lang = 2;
    assert(!strcmp(NX_TEXT(lang++, "e", "r", "j"), "j") && lang == 3);

    check_kana(0xff61, 0xff9f, 4);
    check_kana(0x3041, 0x3096, 8);
    check_kana(0x30a1, 0x30f6, 8);
    for (int i = 0; i < STR_I18N_COUNT; ++i) {
        const char *s = i18n_get_string((NexusStringId)i);
        assert(*s && g_nexus_strings_jp[i] && !strcmp(s, g_nexus_strings_jp[i]));
        while (*s) {
            if ((unsigned char)*s < 128) { ++s; continue; }
            int bytes = (unsigned char)*s < 0xe0 ? 2 : 3;
            char glyph[4] = {0};
            assert(strlen(s) >= (size_t)bytes);
            memcpy(glyph, s, bytes);
            check_glyph(glyph, 8);
            s += bytes;
        }
    }
    i18n_toggle_language();
    assert(i18n_get_language() == NEXUS_LANG_EN);
    assert(renderer_get_text_width("ｶﾞあAЯ\n日本語") == 16 + renderer_get_text_width("AЯ"));
    assert(renderer_get_text_width("\xf0\x9f\x94\xa5") == renderer_get_text_width("?"));
    assert(renderer_get_text_width("\xe3\x81") == renderer_get_text_width("??"));

    /* All direct frame buffer formats and clipping at each edge. */
    for (int fmt = 0; fmt < 4; ++fmt) {
        u32 fb[8 * 8] = {0};
        NexusDrawTarget t = {fb, 8, 8, 8, fmt, 0};
        renderer_t_draw_text_font(&t, -3, -4, "日本", COLOR_WHITE, NEXUS_FONT_MICRO);
        renderer_t_draw_text_font(&t, 5, 4, "ｱ", COLOR_WHITE, NEXUS_FONT_TITLE);
        u32 ink = 0;
        for (int i = 0; i < 64; ++i) ink |= fb[i];
        assert(ink);
    }
    puts("JP dictionary, glyphs and rendering PASS");
    return 0;
}
