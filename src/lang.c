#include "lang.h"

static wchar_t *wstr_dup(const wchar_t *src) {
    SIZE_T len = wstr_len(src);
    wchar_t *dst = (wchar_t *)heap_alloc((len + 1) * sizeof(wchar_t));
    if (!dst) return NULL;
    for (SIZE_T i = 0; i < len; i++) dst[i] = src[i];
    dst[len] = L'\0';
    return dst;
}

static void assign_str(wchar_t **slot, const wchar_t *val) {
    wchar_t *copy = wstr_dup(val);
    if (!copy) return;
    heap_free(*slot);
    *slot = copy;
}

static void set_english_defaults(LangStrings *out) {
    assign_str(&out->menu_text, L"Copy full path and filename");
    assign_str(&out->app_title, L"CopyFullPath Setup");
    assign_str(&out->heading, L"CopyFullPath Context Menu Setup");
    assign_str(&out->sub_heading, L"Right-click files, folders, or folder background to copy full paths.");
    assign_str(&out->status_user_label, L"Current User (HKCU):");
    assign_str(&out->status_system_label, L"System / All Users (HKLM):");
    assign_str(&out->status_installed, L"Installed");
    assign_str(&out->status_not_installed, L"Not installed");
    assign_str(&out->btn_install_user, L"Install for Current User");
    assign_str(&out->btn_uninstall_user, L"Uninstall (User)");
    assign_str(&out->btn_install_system, L"Install for System (All Users)");
    assign_str(&out->btn_uninstall_system, L"Uninstall (System)");
    assign_str(&out->msg_install_success, L"Installation completed successfully.");
    assign_str(&out->msg_uninstall_success, L"Uninstallation completed successfully.");
    assign_str(&out->msg_uninstall_confirm, L"Are you sure you want to uninstall CopyFullPath?");
    assign_str(&out->msg_uac_cancelled, L"Administrator elevation was cancelled.");
    assign_str(&out->msg_error_prefix, L"Operation failed (error code: 0x");
}

static void apply_kv(LangStrings *out, const wchar_t *key, const wchar_t *val) {
    if (wstr_eq_i(key, L"MenuText")) assign_str(&out->menu_text, val);
    else if (wstr_eq_i(key, L"AppTitle")) assign_str(&out->app_title, val);
    else if (wstr_eq_i(key, L"Heading")) assign_str(&out->heading, val);
    else if (wstr_eq_i(key, L"SubHeading")) assign_str(&out->sub_heading, val);
    else if (wstr_eq_i(key, L"StatusUserLabel")) assign_str(&out->status_user_label, val);
    else if (wstr_eq_i(key, L"StatusSystemLabel")) assign_str(&out->status_system_label, val);
    else if (wstr_eq_i(key, L"StatusInstalled")) assign_str(&out->status_installed, val);
    else if (wstr_eq_i(key, L"StatusNotInstalled")) assign_str(&out->status_not_installed, val);
    else if (wstr_eq_i(key, L"BtnInstallUser")) assign_str(&out->btn_install_user, val);
    else if (wstr_eq_i(key, L"BtnUninstallUser")) assign_str(&out->btn_uninstall_user, val);
    else if (wstr_eq_i(key, L"BtnInstallSystem")) assign_str(&out->btn_install_system, val);
    else if (wstr_eq_i(key, L"BtnUninstallSystem")) assign_str(&out->btn_uninstall_system, val);
    else if (wstr_eq_i(key, L"MsgInstallSuccess")) assign_str(&out->msg_install_success, val);
    else if (wstr_eq_i(key, L"MsgUninstallSuccess")) assign_str(&out->msg_uninstall_success, val);
    else if (wstr_eq_i(key, L"MsgUninstallConfirm")) assign_str(&out->msg_uninstall_confirm, val);
    else if (wstr_eq_i(key, L"MsgUacCancelled")) assign_str(&out->msg_uac_cancelled, val);
    else if (wstr_eq_i(key, L"MsgErrorPrefix")) assign_str(&out->msg_error_prefix, val);
}

static void detect_ui_locale(wchar_t *full_tag, DWORD cap, wchar_t *primary_tag, DWORD pcap) {
    LANGID lang_id = GetUserDefaultUILanguage();
    LCID lcid = MAKELCID(lang_id, SORT_DEFAULT);

    full_tag[0] = L'\0';
    primary_tag[0] = L'\0';

    if (LCIDToLocaleName(lcid, full_tag, (int)cap, 0) <= 0) {
        if (GetUserDefaultLocaleName(full_tag, (int)cap) <= 0) {
            wstr_copy(full_tag, cap, L"en");
        }
    }

    /* Map regional variants that share Simplified/Traditional Chinese scripts */
    if (wstr_eq_i(full_tag, L"zh-SG")) {
        wstr_copy(full_tag, cap, L"zh-CN");
    } else if (wstr_eq_i(full_tag, L"zh-HK") || wstr_eq_i(full_tag, L"zh-MO")) {
        wstr_copy(full_tag, cap, L"zh-TW");
    }

    DWORD i = 0;
    while (i + 1 < pcap && full_tag[i] && full_tag[i] != L'-') {
        primary_tag[i] = full_tag[i];
        i++;
    }
    primary_tag[i] = L'\0';
}

static wchar_t *trim_span(wchar_t *s) {
    while (*s == L' ' || *s == L'\t') s++;
    SIZE_T len = wstr_len(s);
    while (len > 0 && (s[len - 1] == L' ' || s[len - 1] == L'\t' || s[len - 1] == L'\r')) {
        s[--len] = L'\0';
    }
    return s;
}

static void parse_ini_section(wchar_t *text, const wchar_t *target_section, LangStrings *out, BOOL *found_section) {
    BOOL in_target = FALSE;
    wchar_t *p = text;

    *found_section = FALSE;
    while (*p) {
        wchar_t *line = p;
        while (*p && *p != L'\n') p++;
        if (*p == L'\n') {
            *p = L'\0';
            p++;
        }

        line = trim_span(line);
        if (line[0] == L'\0' || line[0] == L';' || line[0] == L'#') {
            continue;
        }

        if (line[0] == L'[') {
            SIZE_T len = wstr_len(line);
            if (len >= 2 && line[len - 1] == L']') {
                line[len - 1] = L'\0';
                wchar_t *sec = trim_span(line + 1);
                in_target = wstr_eq_i(sec, target_section);
                if (in_target) *found_section = TRUE;
            }
            continue;
        }

        if (!in_target) continue;

        wchar_t *eq = line;
        while (*eq && *eq != L'=') eq++;
        if (*eq != L'=') continue;
        *eq = L'\0';

        wchar_t *key = trim_span(line);
        wchar_t *val = eq + 1;
        /* Preserve trailing spaces in MsgErrorPrefix (e.g. "0x"), trim only CR. */
        SIZE_T vlen = wstr_len(val);
        while (vlen > 0 && val[vlen - 1] == L'\r') val[--vlen] = L'\0';
        apply_kv(out, key, val);
    }
}

static wchar_t *read_utf8_file_as_wide(const wchar_t *path) {
    HANDLE hFile = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (hFile == INVALID_HANDLE_VALUE) return NULL;

    LARGE_INTEGER fsize;
    if (!GetFileSizeEx(hFile, &fsize) || fsize.QuadPart <= 0 || fsize.QuadPart > (1024 * 1024)) {
        CloseHandle(hFile);
        return NULL;
    }

    DWORD bytes_total = (DWORD)fsize.QuadPart;
    char *raw = (char *)heap_alloc((SIZE_T)bytes_total + 1);
    if (!raw) {
        CloseHandle(hFile);
        return NULL;
    }

    DWORD bytes_read = 0;
    BOOL ok = ReadFile(hFile, raw, bytes_total, &bytes_read, NULL);
    CloseHandle(hFile);
    if (!ok || bytes_read == 0) {
        heap_free(raw);
        return NULL;
    }

    const char *utf8 = raw;
    int utf8_len = (int)bytes_read;
    if (utf8_len >= 3 && (unsigned char)utf8[0] == 0xEF && (unsigned char)utf8[1] == 0xBB && (unsigned char)utf8[2] == 0xBF) {
        utf8 += 3;
        utf8_len -= 3;
    }
    if (utf8_len <= 0) {
        heap_free(raw);
        return NULL;
    }

    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8, utf8_len, NULL, 0);
    if (wlen <= 0) {
        heap_free(raw);
        return NULL;
    }

    wchar_t *wbuf = (wchar_t *)heap_alloc(((SIZE_T)wlen + 1) * sizeof(wchar_t));
    if (wbuf) {
        MultiByteToWideChar(CP_UTF8, 0, utf8, utf8_len, wbuf, wlen);
        wbuf[wlen] = L'\0';
    }
    heap_free(raw);
    return wbuf;
}

void lang_load(LangStrings *out, const wchar_t *ini_path) {
    for (SIZE_T i = 0; i < sizeof(*out); i++) ((unsigned char *)out)[i] = 0;
    set_english_defaults(out);

    if (!ini_path) return;
    wchar_t *wtext = read_utf8_file_as_wide(ini_path);
    if (!wtext) return;

    wchar_t full_tag[LOCALE_NAME_MAX_LENGTH];
    wchar_t primary_tag[32];
    detect_ui_locale(full_tag, LOCALE_NAME_MAX_LENGTH, primary_tag, 32);

    /* Apply English overrides from lang.ini first as base */
    BOOL found = FALSE;
    wchar_t *copy_en = wstr_dup(wtext);
    if (copy_en) {
        parse_ini_section(copy_en, L"en", out, &found);
        heap_free(copy_en);
    }

    if (!wstr_eq_i(full_tag, L"en") && !wstr_eq_i(primary_tag, L"en")) {
        /* Try primary language first (e.g. zh), then full tag (e.g. zh-CN) */
        if (primary_tag[0] && !wstr_eq_i(primary_tag, full_tag)) {
            wchar_t *copy_p = wstr_dup(wtext);
            if (copy_p) {
                parse_ini_section(copy_p, primary_tag, out, &found);
                heap_free(copy_p);
            }
        }
        wchar_t *copy_f = wstr_dup(wtext);
        if (copy_f) {
            parse_ini_section(copy_f, full_tag, out, &found);
            heap_free(copy_f);
        }
        /* If zh-XX had neither exact match nor [zh], fall back to [zh-CN] for generic zh */
        if (!found && wstr_eq_i(primary_tag, L"zh")) {
            wchar_t *copy_zh = wstr_dup(wtext);
            if (copy_zh) {
                parse_ini_section(copy_zh, L"zh-CN", out, &found);
                heap_free(copy_zh);
            }
        }
    }

    heap_free(wtext);
}

void lang_free(LangStrings *s) {
    if (!s) return;
    heap_free(s->menu_text);
    heap_free(s->app_title);
    heap_free(s->heading);
    heap_free(s->sub_heading);
    heap_free(s->status_user_label);
    heap_free(s->status_system_label);
    heap_free(s->status_installed);
    heap_free(s->status_not_installed);
    heap_free(s->btn_install_user);
    heap_free(s->btn_uninstall_user);
    heap_free(s->btn_install_system);
    heap_free(s->btn_uninstall_system);
    heap_free(s->msg_install_success);
    heap_free(s->msg_uninstall_success);
    heap_free(s->msg_uninstall_confirm);
    heap_free(s->msg_uac_cancelled);
    heap_free(s->msg_error_prefix);
}
