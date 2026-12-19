#ifndef NEXUS_FONT_H
#define NEXUS_FONT_H

#include <psptypes.h>

/* Compact 8x8 bitmap font (ASCII 32..126 + Cyrillic uppercase/lowercase) */
extern const u8 nexus_font_basic[96][8];
extern const u8 nexus_font_cyrillic[64][8];

static inline const u8* nexus_get_glyph(u16 code) {
    if (code >= 32 && code <= 127) {
        return nexus_font_basic[code - 32];
    }
    /* Russian uppercase А..Я (Unicode 0x0410..0x042F) */
    if (code >= 0x0410 && code <= 0x042F) {
        return nexus_font_cyrillic[code - 0x0410];
    }
    /* Russian lowercase а..я (Unicode 0x0430..0x044F) */
    if (code >= 0x0430 && code <= 0x044F) {
        return nexus_font_cyrillic[32 + (code - 0x0430)];
    }
    /* Ё / ё mapping to E / e */
    if (code == 0x0401) return nexus_font_cyrillic[5];
    if (code == 0x0451) return nexus_font_cyrillic[32 + 5];

    /* CP1251 fallback if passed as raw 8-bit */
    if (code >= 0xC0 && code <= 0xDF) return nexus_font_cyrillic[code - 0xC0];
    if (code >= 0xE0 && code <= 0xFF) return nexus_font_cyrillic[32 + (code - 0xE0)];
    if (code == 0xA8) return nexus_font_cyrillic[5];
    if (code == 0xB8) return nexus_font_cyrillic[32 + 5];

    /* Default: glyph '?' */
    return nexus_font_basic['?' - 32];
}

#endif /* NEXUS_FONT_H */
