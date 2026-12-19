#include "i18n.h"
#include "lang_en.h"
#include "lang_ru.h"
#include "lang_jp.h"

static NexusLanguage s_current_language = NEXUS_LANG_EN;

void i18n_init(void) {
    s_current_language = NEXUS_LANG_EN;
}

void i18n_set_language(NexusLanguage lang) {
    if ((unsigned)lang < NEXUS_LANG_COUNT) {
        s_current_language = lang;
    }
}

NexusLanguage i18n_get_language(void) {
    return s_current_language;
}

void i18n_toggle_language(void) {
    s_current_language = (NexusLanguage)((s_current_language + 1) % NEXUS_LANG_COUNT);
}

const char* i18n_get_language_name(NexusLanguage lang) {
    return NX_TEXT(lang, "English", "Русский", "日本語");
}

const char* i18n_get(NexusStringId id) {
    if ((unsigned)id >= STR_I18N_COUNT) return "";
    const char *s = NX_TEXT(s_current_language, g_nexus_strings_en[id],
                            g_nexus_strings_ru[id], g_nexus_strings_jp[id]);
    if (!s || !*s) s = g_nexus_strings_en[id];
    return s ? s : "";
}

const char* i18n_get_string(NexusStringId id) {
    return i18n_get(id);
}
