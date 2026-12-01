#include "common.h"
#include "crt_mini.h"
#include "lang.h"

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#ifndef BCM_SETSHIELD
#define BCM_SETSHIELD 0x160C
#endif

#define EXIT_CODE_SELF_DELETED 2

#define IDC_HEADING          101
#define IDC_SUBHEADING       102
#define IDC_STATUS_USER      103
#define IDC_STATUS_SYSTEM    104
#define IDC_BTN_INSTALL_USER 201
#define IDC_BTN_UNINST_USER  202
#define IDC_BTN_INSTALL_SYS  203
#define IDC_BTN_UNINST_SYS   204

typedef enum {
    SCOPE_USER = 0,
    SCOPE_SYSTEM = 1
} InstallScope;

static LangStrings g_lang;
static HFONT g_font_regular = NULL;
static HFONT g_font_bold = NULL;
static HWND g_hwnd_main = NULL;
static HWND g_lbl_heading = NULL;
static HWND g_lbl_sub = NULL;
static HWND g_lbl_status_user = NULL;
static HWND g_lbl_status_sys = NULL;
static HWND g_btn_install_user = NULL;
static HWND g_btn_uninst_user = NULL;
static HWND g_btn_install_sys = NULL;
static HWND g_btn_uninst_sys = NULL;

static HKEY scope_root(InstallScope scope) {
    return (scope == SCOPE_SYSTEM) ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
}

static BOOL get_install_dir(InstallScope scope, wchar_t *out, DWORD cap) {
    int csidl = (scope == SCOPE_SYSTEM) ? CSIDL_PROGRAM_FILES : CSIDL_LOCAL_APPDATA;
    wchar_t base[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, csidl, NULL, SHGFP_TYPE_CURRENT, base))) {
        return FALSE;
    }
    wchar_t *joined = wstr_join_path(base, APP_NAME);
    if (!joined) return FALSE;
    wstr_copy(out, cap, joined);
    heap_free(joined);
    return out[0] != L'\0';
}

static BOOL is_scope_installed(InstallScope scope) {
    HKEY hKey = NULL;
    LONG rc = RegOpenKeyExW(
        scope_root(scope),
        L"Software\\Classes\\*\\shell\\" VERB_NAME L"\\DropTarget",
        0,
        KEY_READ,
        &hKey);
    if (rc == ERROR_SUCCESS) {
        RegCloseKey(hKey);
        return TRUE;
    }
    return FALSE;
}

static LONG reg_set_sz(HKEY root, const wchar_t *subkey, const wchar_t *val_name, const wchar_t *data) {
    HKEY hKey = NULL;
    LONG rc = RegCreateKeyExW(root, subkey, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &hKey, NULL);
    if (rc != ERROR_SUCCESS) return rc;
    DWORD cb = (DWORD)((wstr_len(data) + 1) * sizeof(wchar_t));
    rc = RegSetValueExW(hKey, val_name, 0, REG_SZ, (const BYTE *)data, cb);
    RegCloseKey(hKey);
    return rc;
}

static LONG reg_set_dword(HKEY root, const wchar_t *subkey, const wchar_t *val_name, DWORD val) {
    HKEY hKey = NULL;
    LONG rc = RegCreateKeyExW(root, subkey, 0, NULL, REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &hKey, NULL);
    if (rc != ERROR_SUCCESS) return rc;
    rc = RegSetValueExW(hKey, val_name, 0, REG_DWORD, (const BYTE *)&val, sizeof(val));
    RegCloseKey(hKey);
    return rc;
}

static DWORD reg_delete_tree_ignore_missing(HKEY root, const wchar_t *subkey) {
    LONG rc = RegDeleteTreeW(root, subkey);
    if (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND) {
        return ERROR_SUCCESS;
    }
    return (DWORD)rc;
}

static void delete_file_ignore_missing(const wchar_t *dir, const wchar_t *name) {
    wchar_t *path = wstr_join_path(dir, name);
    if (path) {
        DeleteFileW(path);
        heap_free(path);
    }
}

static DWORD cleanup_registry_only(InstallScope scope) {
    HKEY root = scope_root(scope);
    static const wchar_t * const keys[] = {
        L"Software\\Classes\\*\\shell\\" VERB_NAME,
        L"Software\\Classes\\Directory\\shell\\" VERB_NAME,
        L"Software\\Classes\\Directory\\Background\\shell\\" VERB_NAME,
        L"Software\\Classes\\CLSID\\" CLSID_COPYPATH_STR,
        L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME
    };
    DWORD first_err = ERROR_SUCCESS;
    for (SIZE_T i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        DWORD err = reg_delete_tree_ignore_missing(root, keys[i]);
        if (err != ERROR_SUCCESS && first_err == ERROR_SUCCESS) {
            first_err = err;
        }
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
    return first_err;
}

static DWORD ensure_dir_exists(const wchar_t *dir) {
    if (CreateDirectoryW(dir, NULL)) return ERROR_SUCCESS;
    DWORD err = GetLastError();
    return (err == ERROR_ALREADY_EXISTS) ? ERROR_SUCCESS : err;
}

static DWORD copy_payload_file(const wchar_t *src_dir, const wchar_t *dst_dir, const wchar_t *name, BOOL required) {
    wchar_t *src = wstr_join_path(src_dir, name);
    wchar_t *dst = wstr_join_path(dst_dir, name);
    if (!src || !dst) {
        heap_free(src);
        heap_free(dst);
        return ERROR_OUTOFMEMORY;
    }

    DWORD err = ERROR_SUCCESS;
    if (GetFileAttributesW(src) == INVALID_FILE_ATTRIBUTES) {
        err = required ? ERROR_FILE_NOT_FOUND : ERROR_SUCCESS;
    } else if (!CopyFileW(src, dst, FALSE)) {
        err = GetLastError();
    }

    heap_free(src);
    heap_free(dst);
    return err;
}

static wchar_t *quote_arg(const wchar_t *s) {
    SIZE_T len = wstr_len(s);
    wchar_t *out = (wchar_t *)heap_alloc((len + 3) * sizeof(wchar_t));
    if (!out) return NULL;
    out[0] = L'"';
    for (SIZE_T i = 0; i < len; i++) out[1 + i] = s[i];
    out[1 + len] = L'"';
    out[2 + len] = L'\0';
    return out;
}

static DWORD install_scope(InstallScope scope, const wchar_t *menu_text) {
    wchar_t exe_dir[MAX_PATH];
    wchar_t install_dir[MAX_PATH];
    if (!get_exe_dir(exe_dir, MAX_PATH) || !get_install_dir(scope, install_dir, MAX_PATH)) {
        return ERROR_PATH_NOT_FOUND;
    }

    BOOL same_dir = wstr_eq_i(exe_dir, install_dir);
    DWORD err = ensure_dir_exists(install_dir);
    if (err != ERROR_SUCCESS) return err;

    if (!same_dir) {
        err = copy_payload_file(exe_dir, install_dir, WORKER_EXE_NAME, TRUE);
        if (err != ERROR_SUCCESS) return err;

        err = copy_payload_file(exe_dir, install_dir, SETUP_EXE_NAME, TRUE);
        if (err != ERROR_SUCCESS) {
            delete_file_ignore_missing(install_dir, WORKER_EXE_NAME);
            return err;
        }

        err = copy_payload_file(exe_dir, install_dir, LANG_FILE_NAME, FALSE);
        if (err != ERROR_SUCCESS) {
            delete_file_ignore_missing(install_dir, WORKER_EXE_NAME);
            delete_file_ignore_missing(install_dir, SETUP_EXE_NAME);
            return err;
        }
    }

    wchar_t *worker_path = wstr_join_path(install_dir, WORKER_EXE_NAME);
    wchar_t *setup_path = wstr_join_path(install_dir, SETUP_EXE_NAME);
    wchar_t *worker_quoted = worker_path ? quote_arg(worker_path) : NULL;
    wchar_t *setup_quoted = setup_path ? quote_arg(setup_path) : NULL;
    wchar_t *bg_cmd = worker_quoted ? wstr_join2(worker_quoted, L" --bg \"%V\"") : NULL;
    wchar_t *uninst_cmd = setup_quoted
        ? wstr_join2(setup_quoted, (scope == SCOPE_SYSTEM) ? L" --uninstall-system-ui" : L" --uninstall-user-ui")
        : NULL;
    wchar_t *icon_val = setup_quoted ? wstr_join2(setup_quoted, L",0") : NULL;

    if (!worker_path || !setup_path || !worker_quoted || !setup_quoted || !bg_cmd || !uninst_cmd || !icon_val) {
        err = ERROR_OUTOFMEMORY;
        goto cleanup_strings;
    }

    HKEY root = scope_root(scope);
    LONG rc = reg_set_sz(root, L"Software\\Classes\\CLSID\\" CLSID_COPYPATH_STR, NULL, L"CopyFullPath DropTarget");
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\CLSID\\" CLSID_COPYPATH_STR L"\\LocalServer32", NULL, worker_quoted);

    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\*\\shell\\" VERB_NAME, NULL, menu_text);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\*\\shell\\" VERB_NAME, L"MUIVerb", menu_text);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\*\\shell\\" VERB_NAME, L"MultiSelectModel", L"Player");
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\*\\shell\\" VERB_NAME L"\\DropTarget", L"CLSID", CLSID_COPYPATH_STR);

    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\Directory\\shell\\" VERB_NAME, NULL, menu_text);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\Directory\\shell\\" VERB_NAME, L"MUIVerb", menu_text);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\Directory\\shell\\" VERB_NAME, L"MultiSelectModel", L"Player");
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\Directory\\shell\\" VERB_NAME L"\\DropTarget", L"CLSID", CLSID_COPYPATH_STR);

    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\Directory\\Background\\shell\\" VERB_NAME, NULL, menu_text);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\Directory\\Background\\shell\\" VERB_NAME, L"MUIVerb", menu_text);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Classes\\Directory\\Background\\shell\\" VERB_NAME L"\\command", NULL, bg_cmd);

    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"DisplayName", APP_NAME);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"DisplayVersion", APP_VERSION);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"Publisher", APP_NAME);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"InstallLocation", install_dir);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"UninstallString", uninst_cmd);
    if (rc == ERROR_SUCCESS) rc = reg_set_sz(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"DisplayIcon", icon_val);
    if (rc == ERROR_SUCCESS) rc = reg_set_dword(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"NoModify", 1);
    if (rc == ERROR_SUCCESS) rc = reg_set_dword(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\" APP_NAME, L"NoRepair", 1);

    if (rc != ERROR_SUCCESS) {
        cleanup_registry_only(scope);
        err = (DWORD)rc;
    } else {
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, NULL, NULL);
        err = ERROR_SUCCESS;
    }

cleanup_strings:
    heap_free(worker_path);
    heap_free(setup_path);
    heap_free(worker_quoted);
    heap_free(setup_quoted);
    heap_free(bg_cmd);
    heap_free(uninst_cmd);
    heap_free(icon_val);
    return err;
}

/* Launch hidden cmd.exe helper to remove setup.exe and install_dir after this process exits. */
static BOOL schedule_self_delete_dir(const wchar_t *install_dir) {
    wchar_t *setup_path = wstr_join_path(install_dir, SETUP_EXE_NAME);
    if (!setup_path) return FALSE;

    /* Build: cmd.exe /c "for /l %i in (1,1,15) do (del /f /q "<setup>" >nul 2>&1 & rmdir "<dir>" >nul 2>&1 & if not exist "<dir>" exit & ping -n 2 127.0.0.1 >nul)" */
    SIZE_T cap = 512 + wstr_len(setup_path) + 2 * wstr_len(install_dir);
    wchar_t *cmd = (wchar_t *)heap_alloc(cap * sizeof(wchar_t));
    if (!cmd) {
        heap_free(setup_path);
        return FALSE;
    }

    wchar_t comspec[MAX_PATH];
    if (GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH) == 0) {
        wstr_copy(comspec, MAX_PATH, L"cmd.exe");
    }

    /* Assemble safely without swprintf (no CRT); /S /C strips outer quotes while preserving inner quotes. */
    const wchar_t *parts[] = {
        L"/S /C \"for /l %i in (1,1,120) do (del /f /q \"",
        setup_path,
        L"\" >nul 2>&1 & rmdir \"",
        install_dir,
        L"\" >nul 2>&1 & if not exist \"",
        install_dir,
        L"\" exit & ping -n 2 127.0.0.1 >nul)\""
    };

    SIZE_T pos = 0;
    cmd[pos++] = L'"';
    for (SIZE_T i = 0; comspec[i] && pos + 2 < cap; i++) cmd[pos++] = comspec[i];
    cmd[pos++] = L'"';
    cmd[pos++] = L' ';
    for (SIZE_T p = 0; p < sizeof(parts) / sizeof(parts[0]); p++) {
        for (SIZE_T i = 0; parts[p][i] && pos + 1 < cap; i++) cmd[pos++] = parts[p][i];
    }
    cmd[pos] = L'\0';

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    for (SIZE_T i = 0; i < sizeof(si); i++) ((unsigned char *)&si)[i] = 0;
    for (SIZE_T i = 0; i < sizeof(pi); i++) ((unsigned char *)&pi)[i] = 0;
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    /* Run from System32 so cmd.exe itself does not hold a working-directory lock on install_dir */
    wchar_t sysdir[MAX_PATH];
    if (GetSystemDirectoryW(sysdir, MAX_PATH) == 0) {
        wstr_copy(sysdir, MAX_PATH, L"C:\\Windows\\System32");
    }

    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, sysdir, &si, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }

    heap_free(cmd);
    heap_free(setup_path);
    return ok;
}

static DWORD uninstall_scope(InstallScope scope, BOOL *self_delete_scheduled) {
    *self_delete_scheduled = FALSE;
    DWORD err = cleanup_registry_only(scope);
    if (err != ERROR_SUCCESS) return err;

    wchar_t exe_dir[MAX_PATH];
    wchar_t install_dir[MAX_PATH];
    if (!get_exe_dir(exe_dir, MAX_PATH) || !get_install_dir(scope, install_dir, MAX_PATH)) {
        return ERROR_SUCCESS;
    }

    if (GetFileAttributesW(install_dir) == INVALID_FILE_ATTRIBUTES) {
        return ERROR_SUCCESS;
    }

    delete_file_ignore_missing(install_dir, WORKER_EXE_NAME);
    delete_file_ignore_missing(install_dir, LANG_FILE_NAME);

    if (wstr_eq_i(exe_dir, install_dir)) {
        *self_delete_scheduled = schedule_self_delete_dir(install_dir);
    } else {
        delete_file_ignore_missing(install_dir, SETUP_EXE_NAME);
        RemoveDirectoryW(install_dir);
    }
    return ERROR_SUCCESS;
}

static void show_error_box(HWND owner, DWORD err) {
    if (err == ERROR_CANCELLED) {
        MessageBoxW(owner, g_lang.msg_uac_cancelled, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
        return;
    }

    static const wchar_t hex[] = L"0123456789ABCDEF";
    wchar_t code[12];
    for (int i = 0; i < 8; i++) {
        code[i] = hex[(err >> ((7 - i) * 4)) & 0xF];
    }
    code[8] = L')';
    code[9] = L'\0';

    wchar_t *msg = wstr_join2(g_lang.msg_error_prefix, code);
    MessageBoxW(owner, msg ? msg : g_lang.msg_error_prefix, g_lang.app_title, MB_OK | MB_ICONERROR);
    heap_free(msg);
}

static DWORD run_elevated_self(HWND owner, const wchar_t *args, DWORD *child_exit_code) {
    wchar_t exe_path[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return ERROR_PATH_NOT_FOUND;

    SHELLEXECUTEINFOW sei;
    for (SIZE_T i = 0; i < sizeof(sei); i++) ((unsigned char *)&sei)[i] = 0;
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = owner;
    sei.lpVerb = L"runas";
    sei.lpFile = exe_path;
    sei.lpParameters = args;
    sei.nShow = SW_SHOWNORMAL;

    if (!ShellExecuteExW(&sei)) {
        return GetLastError();
    }

    if (sei.hProcess) {
        if (owner) {
            for (;;) {
                DWORD w = MsgWaitForMultipleObjects(1, &sei.hProcess, FALSE, INFINITE, QS_ALLINPUT);
                if (w == WAIT_OBJECT_0) break;
                MSG msg;
                while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
        } else {
            WaitForSingleObject(sei.hProcess, INFINITE);
        }
        DWORD code = 1;
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
        if (child_exit_code) *child_exit_code = code;
    } else if (child_exit_code) {
        *child_exit_code = 0;
    }

    return ERROR_SUCCESS;
}

static void refresh_status_ui(void) {
    BOOL user_inst = is_scope_installed(SCOPE_USER);
    BOOL sys_inst = is_scope_installed(SCOPE_SYSTEM);

    wchar_t *u_mid = wstr_join2(g_lang.status_user_label, L" ");
    wchar_t *u_txt = u_mid ? wstr_join2(u_mid, user_inst ? g_lang.status_installed : g_lang.status_not_installed) : NULL;
    if (u_txt) SetWindowTextW(g_lbl_status_user, u_txt);
    heap_free(u_mid);
    heap_free(u_txt);

    wchar_t *s_mid = wstr_join2(g_lang.status_system_label, L" ");
    wchar_t *s_txt = s_mid ? wstr_join2(s_mid, sys_inst ? g_lang.status_installed : g_lang.status_not_installed) : NULL;
    if (s_txt) SetWindowTextW(g_lbl_status_sys, s_txt);
    heap_free(s_mid);
    heap_free(s_txt);
}

static void set_buttons_enabled(BOOL enabled) {
    EnableWindow(g_btn_install_user, enabled);
    EnableWindow(g_btn_uninst_user, enabled);
    EnableWindow(g_btn_install_sys, enabled);
    EnableWindow(g_btn_uninst_sys, enabled);
}

static UINT get_dpi_compat(HWND hwnd) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
        GetDpiForWindowFn fn = (GetDpiForWindowFn)(void *)GetProcAddress(hUser32, "GetDpiForWindow");
        if (fn && hwnd) {
            UINT d = fn(hwnd);
            if (d > 0) return d;
        }
    }
    HDC hdc = GetDC(hwnd);
    UINT dpi = hdc ? (UINT)GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi > 0 ? dpi : 96;
}

static int scale_px(int px, UINT dpi) {
    return MulDiv(px, (int)dpi, 96);
}

static void create_ui_fonts(UINT dpi) {
    NONCLIENTMETRICSW ncm;
    for (SIZE_T i = 0; i < sizeof(ncm); i++) ((unsigned char *)&ncm)[i] = 0;
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        LOGFONTW lf = ncm.lfMessageFont;
        lf.lfHeight = -MulDiv(9, (int)dpi, 72);
        g_font_regular = CreateFontIndirectW(&lf);
        lf.lfWeight = FW_SEMIBOLD;
        lf.lfHeight = -MulDiv(11, (int)dpi, 72);
        g_font_bold = CreateFontIndirectW(&lf);
    }
}

static LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        UINT dpi = get_dpi_compat(hwnd);
        create_ui_fonts(dpi);

        int m = scale_px(18, dpi);
        int w = scale_px(404, dpi);
        int half = (w - scale_px(12, dpi)) / 2;
        int btn_h = scale_px(32, dpi);

        g_lbl_heading = CreateWindowExW(0, L"STATIC", g_lang.heading, WS_CHILD | WS_VISIBLE,
            m, scale_px(16, dpi), w, scale_px(24, dpi), hwnd, (HMENU)IDC_HEADING, NULL, NULL);
        g_lbl_sub = CreateWindowExW(0, L"STATIC", g_lang.sub_heading, WS_CHILD | WS_VISIBLE,
            m, scale_px(44, dpi), w, scale_px(20, dpi), hwnd, (HMENU)IDC_SUBHEADING, NULL, NULL);

        g_lbl_status_user = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
            m, scale_px(76, dpi), w, scale_px(20, dpi), hwnd, (HMENU)IDC_STATUS_USER, NULL, NULL);
        g_lbl_status_sys = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
            m, scale_px(100, dpi), w, scale_px(20, dpi), hwnd, (HMENU)IDC_STATUS_SYSTEM, NULL, NULL);

        g_btn_install_user = CreateWindowExW(0, L"BUTTON", g_lang.btn_install_user,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            m, scale_px(136, dpi), half, btn_h, hwnd, (HMENU)IDC_BTN_INSTALL_USER, NULL, NULL);
        g_btn_uninst_user = CreateWindowExW(0, L"BUTTON", g_lang.btn_uninstall_user,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            m + half + scale_px(12, dpi), scale_px(136, dpi), half, btn_h, hwnd, (HMENU)IDC_BTN_UNINST_USER, NULL, NULL);

        g_btn_install_sys = CreateWindowExW(0, L"BUTTON", g_lang.btn_install_system,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            m, scale_px(178, dpi), half, btn_h, hwnd, (HMENU)IDC_BTN_INSTALL_SYS, NULL, NULL);
        g_btn_uninst_sys = CreateWindowExW(0, L"BUTTON", g_lang.btn_uninstall_system,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            m + half + scale_px(12, dpi), scale_px(178, dpi), half, btn_h, hwnd, (HMENU)IDC_BTN_UNINST_SYS, NULL, NULL);

        SendMessageW(g_btn_install_sys, BCM_SETSHIELD, 0, TRUE);
        SendMessageW(g_btn_uninst_sys, BCM_SETSHIELD, 0, TRUE);

        if (g_font_bold) SendMessageW(g_lbl_heading, WM_SETFONT, (WPARAM)g_font_bold, TRUE);
        if (g_font_regular) {
            HWND ctrls[] = {
                g_lbl_sub, g_lbl_status_user, g_lbl_status_sys,
                g_btn_install_user, g_btn_uninst_user, g_btn_install_sys, g_btn_uninst_sys
            };
            for (SIZE_T i = 0; i < sizeof(ctrls) / sizeof(ctrls[0]); i++) {
                SendMessageW(ctrls[i], WM_SETFONT, (WPARAM)g_font_regular, TRUE);
            }
        }

        refresh_status_ui();
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        HDC hdc = (HDC)wParam;
        SetBkMode(hdc, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }

    case WM_COMMAND: {
        WORD id = LOWORD(wParam);
        if (HIWORD(wParam) != BN_CLICKED) break;

        set_buttons_enabled(FALSE);
        if (id == IDC_BTN_INSTALL_USER) {
            DWORD err = install_scope(SCOPE_USER, g_lang.menu_text);
            refresh_status_ui();
            if (err == ERROR_SUCCESS) {
                MessageBoxW(hwnd, g_lang.msg_install_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
            } else {
                show_error_box(hwnd, err);
            }
        } else if (id == IDC_BTN_UNINST_USER) {
            BOOL self_del = FALSE;
            DWORD err = uninstall_scope(SCOPE_USER, &self_del);
            if (err == ERROR_SUCCESS) {
                if (self_del) {
                    MessageBoxW(hwnd, g_lang.msg_uninstall_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
                    DestroyWindow(hwnd);
                    return 0;
                }
                refresh_status_ui();
                MessageBoxW(hwnd, g_lang.msg_uninstall_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
            } else {
                refresh_status_ui();
                show_error_box(hwnd, err);
            }
        } else if (id == IDC_BTN_INSTALL_SYS) {
            DWORD child_rc = 0;
            DWORD err = IsUserAnAdmin()
                ? install_scope(SCOPE_SYSTEM, g_lang.menu_text)
                : run_elevated_self(hwnd, L"--install-system", &child_rc);
            DWORD final_err = (err != ERROR_SUCCESS) ? err : child_rc;
            refresh_status_ui();
            if (final_err == ERROR_SUCCESS) {
                MessageBoxW(hwnd, g_lang.msg_install_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
            } else {
                show_error_box(hwnd, final_err);
            }
        } else if (id == IDC_BTN_UNINST_SYS) {
            DWORD child_rc = 0;
            BOOL self_del = FALSE;
            DWORD err = ERROR_SUCCESS;
            if (IsUserAnAdmin()) {
                err = uninstall_scope(SCOPE_SYSTEM, &self_del);
                child_rc = self_del ? EXIT_CODE_SELF_DELETED : err;
            } else {
                err = run_elevated_self(hwnd, L"--uninstall-system", &child_rc);
            }
            if (err != ERROR_SUCCESS) {
                refresh_status_ui();
                show_error_box(hwnd, err);
            } else if (child_rc == EXIT_CODE_SELF_DELETED) {
                MessageBoxW(hwnd, g_lang.msg_uninstall_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
                DestroyWindow(hwnd);
                return 0;
            } else if (child_rc == ERROR_SUCCESS) {
                refresh_status_ui();
                MessageBoxW(hwnd, g_lang.msg_uninstall_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
            } else {
                refresh_status_ui();
                show_error_box(hwnd, child_rc);
            }
        }
        set_buttons_enabled(TRUE);
        return 0;
    }

    case WM_DESTROY:
        if (g_font_regular) DeleteObject(g_font_regular);
        if (g_font_bold) DeleteObject(g_font_bold);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static int run_gui(void) {
    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc;
    for (SIZE_T i = 0; i < sizeof(wc); i++) ((unsigned char *)&wc)[i] = 0;
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"CopyFullPathSetupWnd";

    if (!RegisterClassExW(&wc)) return 1;

    UINT dpi = get_dpi_compat(NULL);
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT rc = { 0, 0, scale_px(440, dpi), scale_px(230, dpi) };
    AdjustWindowRectEx(&rc, style, FALSE, 0);

    int win_w = rc.right - rc.left;
    int win_h = rc.bottom - rc.top;
    int scr_w = GetSystemMetrics(SM_CXSCREEN);
    int scr_h = GetSystemMetrics(SM_CYSCREEN);
    int x = (scr_w - win_w) / 2;
    int y = (scr_h - win_h) / 2;

    g_hwnd_main = CreateWindowExW(
        0, wc.lpszClassName, g_lang.app_title, style,
        x, y, win_w, win_h, NULL, NULL, wc.hInstance, NULL);
    if (!g_hwnd_main) return 1;

    ShowWindow(g_hwnd_main, SW_SHOW);
    UpdateWindow(g_hwnd_main);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(g_hwnd_main, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return (int)msg.wParam;
}

void wWinMainCRTStartup(void) {
    wchar_t exe_dir[MAX_PATH];
    wchar_t *ini_path = NULL;
    if (get_exe_dir(exe_dir, MAX_PATH)) {
        ini_path = wstr_join_path(exe_dir, LANG_FILE_NAME);
    }
    lang_load(&g_lang, ini_path);
    heap_free(ini_path);

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int exit_code = 0;

    if (argv && argc >= 2) {
        const wchar_t *arg = argv[1];
        if (wstr_eq_i(arg, L"--install-system")) {
            exit_code = (int)install_scope(SCOPE_SYSTEM, g_lang.menu_text);
        } else if (wstr_eq_i(arg, L"--uninstall-system")) {
            BOOL self_del = FALSE;
            DWORD err = uninstall_scope(SCOPE_SYSTEM, &self_del);
            exit_code = (err == ERROR_SUCCESS && self_del) ? EXIT_CODE_SELF_DELETED : (int)err;
        } else if (wstr_eq_i(arg, L"--uninstall-user-ui")) {
            if (MessageBoxW(NULL, g_lang.msg_uninstall_confirm, g_lang.app_title, MB_YESNO | MB_ICONQUESTION) == IDYES) {
                BOOL self_del = FALSE;
                DWORD err = uninstall_scope(SCOPE_USER, &self_del);
                if (err == ERROR_SUCCESS) {
                    MessageBoxW(NULL, g_lang.msg_uninstall_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
                } else {
                    show_error_box(NULL, err);
                }
                exit_code = (int)err;
            }
        } else if (wstr_eq_i(arg, L"--uninstall-system-ui")) {
            if (IsUserAnAdmin()) {
                if (MessageBoxW(NULL, g_lang.msg_uninstall_confirm, g_lang.app_title, MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    BOOL self_del = FALSE;
                    DWORD err = uninstall_scope(SCOPE_SYSTEM, &self_del);
                    if (err == ERROR_SUCCESS) {
                        MessageBoxW(NULL, g_lang.msg_uninstall_success, g_lang.app_title, MB_OK | MB_ICONINFORMATION);
                    } else {
                        show_error_box(NULL, err);
                    }
                    exit_code = (int)err;
                }
            } else {
                DWORD child_rc = 0;
                DWORD err = run_elevated_self(NULL, L"--uninstall-system-ui", &child_rc);
                if (err != ERROR_SUCCESS) show_error_box(NULL, err);
                exit_code = (err != ERROR_SUCCESS) ? (int)err : (int)child_rc;
            }
        } else {
            exit_code = run_gui();
        }
    } else {
        exit_code = run_gui();
    }

    if (argv) LocalFree(argv);
    lang_free(&g_lang);
    ExitProcess((UINT)exit_code);
}
