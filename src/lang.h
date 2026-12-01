#ifndef COPYFULLPATH_LANG_H
#define COPYFULLPATH_LANG_H

#include "common.h"

typedef struct {
    wchar_t *menu_text;
    wchar_t *app_title;
    wchar_t *heading;
    wchar_t *sub_heading;
    wchar_t *status_user_label;
    wchar_t *status_system_label;
    wchar_t *status_installed;
    wchar_t *status_not_installed;
    wchar_t *btn_install_user;
    wchar_t *btn_uninstall_user;
    wchar_t *btn_install_system;
    wchar_t *btn_uninstall_system;
    wchar_t *msg_install_success;
    wchar_t *msg_uninstall_success;
    wchar_t *msg_uninstall_confirm;
    wchar_t *msg_uac_cancelled;
    wchar_t *msg_error_prefix;
} LangStrings;

/* Load localized strings from lang.ini near the executable, falling back to English. */
void lang_load(LangStrings *out, const wchar_t *ini_path);
void lang_free(LangStrings *s);

#endif /* COPYFULLPATH_LANG_H */
