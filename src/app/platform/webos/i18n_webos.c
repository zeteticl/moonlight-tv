#include "util/i18n.h"

// English-only Lab build. Never overwrite a saved language preference
// merely because the current webOS font lacks glyphs for that language.
const char *locstr(const char *msgid) {
    return msgid;
}

const char *i18n_locale(void) {
    return "en-US";
}

void i18n_setlocale(const char *locale) {
    (void)locale;
}

const char *app_get_locale_lang(void) {
    return "en";
}
