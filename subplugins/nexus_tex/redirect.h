#pragma once
#include <string.h>
#include <stdio.h>

static int tex_prefix(const char *s, const char *lower) {
    while (*lower) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 'a' - 'A');
        if (c != *lower++) return 0;
    }
    return 1;
}

static int tex_game_id(const char *s) {
    if (!s || strlen(s) != 9) return 0;
    for (; *s; ++s) {
        if (!(*s >= 'A' && *s <= 'Z') && !(*s >= '0' && *s <= '9')) return 0;
    }
    return 1;
}

/* Mirror disc0:/PSP_GAME/USRDIR inside the per-game directory. Reject
 * device switches, FAT path aliases, dot components and executable files.
 * A missing replacement is retried against the original disc by the core. */
static int tex_redirect(const char *path, const char *root, char *out, unsigned cap) {
    static const char prefix[] = "disc0:/psp_game/usrdir/";
    if (!path || !tex_prefix(path, prefix)) return 0;
    const char *rel = path + sizeof(prefix)-1;
    const char *component = rel, *ext = NULL;
    for (const char *s = rel;; ++s) {
        unsigned char c = (unsigned char)*s;
        if (!c || c == '/') {
            if (s == component || *component == '.' || *component == ' ' ||
                s[-1] == '.' || s[-1] == ' ') return 0;
            if (!c) break;
            component = s+1;
            ext = NULL;
        } else if (c == '.') ext = s+1;
        else if (c < 32 || c == 127 || strchr(":\\*?<>|\";", c)) return 0;
    }
    if (!ext || tex_prefix(ext,"prx") || tex_prefix(ext,"elf") ||
        tex_prefix(ext,"pbp") || tex_prefix(ext,"psp") ||
        tex_prefix(component, "eboot.") || tex_prefix(component, "boot.")) return 0;
    size_t nr = strlen(root), np = strlen(rel);
    if (!cap || nr >= cap || np >= cap - nr) return 0;
    memcpy(out,root,nr);
    memcpy(out+nr,rel,np+1);
    return 1;
}
