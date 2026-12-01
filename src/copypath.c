#include "common.h"
#include "crt_mini.h"

#ifdef _MSC_VER
#include <intrin.h>
#endif
#include <objbase.h>
#include <shellapi.h>

/* Standard COM IIDs embedded directly to avoid extra library bloat */
static const GUID MY_IID_IUnknown = {
    0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 }
};
static const GUID MY_IID_IClassFactory = {
    0x00000001, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 }
};
static const GUID MY_IID_IDropTarget = {
    0x00000122, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 }
};

static BOOL guid_eq(const GUID *a, const GUID *b) {
    const DWORD *da = (const DWORD *)a;
    const DWORD *db = (const DWORD *)b;
    return da[0] == db[0] && da[1] == db[1] && da[2] == db[2] && da[3] == db[3];
}

/* Return TRUE if path contains whitespace or ASCII shell metacharacters across CMD/PowerShell/Bash. */
static BOOL path_needs_quotes(const wchar_t *path) {
    if (!path || path[0] == L'\0') return TRUE;
    for (SIZE_T i = 0; path[i]; i++) {
        wchar_t c = path[i];
        if (c >= 0x80) continue; /* Non-ASCII characters do not require quoting */
        if ((c >= L'A' && c <= L'Z') ||
            (c >= L'a' && c <= L'z') ||
            (c >= L'0' && c <= L'9') ||
            c == L':' || c == L'\\' || c == L'/' ||
            c == L'.' || c == L'_' || c == L'-') {
            continue;
        }
        return TRUE;
    }
    return FALSE;
}

static BOOL copy_wide_to_clipboard(const wchar_t *text, SIZE_T char_len) {
    SIZE_T bytes = (char_len + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) return FALSE;

    wchar_t *locked = (wchar_t *)GlobalLock(hMem);
    if (!locked) {
        GlobalFree(hMem);
        return FALSE;
    }
    for (SIZE_T i = 0; i < char_len; i++) locked[i] = text[i];
    locked[char_len] = L'\0';
    GlobalUnlock(hMem);

    BOOL opened = FALSE;
    for (int attempt = 0; attempt < 15; attempt++) {
        if (OpenClipboard(NULL)) {
            opened = TRUE;
            break;
        }
        Sleep(10);
    }
    if (!opened) {
        GlobalFree(hMem);
        return FALSE;
    }

    if (!EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, hMem)) {
        CloseClipboard();
        GlobalFree(hMem);
        return FALSE;
    }

    CloseClipboard();
    /* Clipboard now owns hMem */
    return TRUE;
}

/* Format paths into one line separated by single spaces, quoting on demand, without trailing newline. */
static BOOL copy_path_list(const wchar_t * const *paths, UINT count) {
    if (!paths || count == 0) return FALSE;

    SIZE_T total_chars = 0;
    for (UINT i = 0; i < count; i++) {
        SIZE_T len = wstr_len(paths[i]);
        BOOL q = path_needs_quotes(paths[i]);
        total_chars += len + (q ? 2 : 0) + (i + 1 < count ? 1 : 0);
    }

    wchar_t *buf = (wchar_t *)heap_alloc((total_chars + 1) * sizeof(wchar_t));
    if (!buf) return FALSE;

    SIZE_T pos = 0;
    for (UINT i = 0; i < count; i++) {
        const wchar_t *p = paths[i];
        SIZE_T len = wstr_len(p);
        BOOL q = path_needs_quotes(p);

        if (q) buf[pos++] = L'"';
        for (SIZE_T k = 0; k < len; k++) buf[pos++] = p[k];
        if (q) buf[pos++] = L'"';
        if (i + 1 < count) buf[pos++] = L' ';
    }
    buf[pos] = L'\0';

    BOOL ok = copy_wide_to_clipboard(buf, pos);
    heap_free(buf);
    return ok;
}

/* ---------------- Out-of-process COM IDropTarget LocalServer ---------------- */

static DWORD g_main_tid = 0;
static LONG g_server_locks = 0;

typedef struct {
    IDropTarget iface;
    LONG ref_count;
} CopyDropTarget;

static HRESULT STDMETHODCALLTYPE DropTarget_QueryInterface(IDropTarget *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    if (guid_eq(riid, &MY_IID_IUnknown) || guid_eq(riid, &MY_IID_IDropTarget)) {
        *ppv = This;
        This->lpVtbl->AddRef(This);
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE DropTarget_AddRef(IDropTarget *This) {
    CopyDropTarget *self = (CopyDropTarget *)This;
    return (ULONG)InterlockedIncrement(&self->ref_count);
}

static ULONG STDMETHODCALLTYPE DropTarget_Release(IDropTarget *This) {
    CopyDropTarget *self = (CopyDropTarget *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&self->ref_count);
    if (ref == 0) {
        heap_free(self);
        if (InterlockedDecrement(&g_server_locks) <= 0 && g_main_tid != 0) {
            PostThreadMessageW(g_main_tid, WM_QUIT, 0, 0);
        }
    }
    return ref;
}

static HRESULT STDMETHODCALLTYPE DropTarget_DragEnter(
    IDropTarget *This, IDataObject *pDataObj, DWORD grfKeyState, POINTL pt, DWORD *pdwEffect) {
    (void)This; (void)pDataObj; (void)grfKeyState; (void)pt;
    if (pdwEffect) *pdwEffect = DROPEFFECT_COPY;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropTarget_DragOver(
    IDropTarget *This, DWORD grfKeyState, POINTL pt, DWORD *pdwEffect) {
    (void)This; (void)grfKeyState; (void)pt;
    if (pdwEffect) *pdwEffect = DROPEFFECT_COPY;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropTarget_DragLeave(IDropTarget *This) {
    (void)This;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE DropTarget_Drop(
    IDropTarget *This, IDataObject *pDataObj, DWORD grfKeyState, POINTL pt, DWORD *pdwEffect) {
    (void)This; (void)grfKeyState; (void)pt;
    if (pdwEffect) *pdwEffect = DROPEFFECT_NONE;
    if (!pDataObj) return E_INVALIDARG;

    FORMATETC fmt;
    fmt.cfFormat = CF_HDROP;
    fmt.ptd = NULL;
    fmt.dwAspect = DVASPECT_CONTENT;
    fmt.lindex = -1;
    fmt.tymed = TYMED_HGLOBAL;

    STGMEDIUM stg;
    stg.tymed = TYMED_NULL;
    stg.hGlobal = NULL;
    stg.pUnkForRelease = NULL;

    HRESULT hr = pDataObj->lpVtbl->GetData(pDataObj, &fmt, &stg);
    if (FAILED(hr)) return hr;

    HDROP hDrop = (HDROP)GlobalLock(stg.hGlobal);
    if (!hDrop) {
        ReleaseStgMedium(&stg);
        return E_FAIL;
    }

    UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, NULL, 0);
    if (count == 0) {
        GlobalUnlock(stg.hGlobal);
        ReleaseStgMedium(&stg);
        return E_FAIL;
    }

    wchar_t **paths = (wchar_t **)heap_alloc((SIZE_T)count * sizeof(wchar_t *));
    if (!paths) {
        GlobalUnlock(stg.hGlobal);
        ReleaseStgMedium(&stg);
        return E_OUTOFMEMORY;
    }

    UINT valid = 0;
    for (UINT i = 0; i < count; i++) {
        UINT chars = DragQueryFileW(hDrop, i, NULL, 0);
        if (chars == 0) continue;
        wchar_t *item = (wchar_t *)heap_alloc(((SIZE_T)chars + 1) * sizeof(wchar_t));
        if (!item) {
            for (UINT k = 0; k < valid; k++) heap_free(paths[k]);
            heap_free(paths);
            GlobalUnlock(stg.hGlobal);
            ReleaseStgMedium(&stg);
            return E_OUTOFMEMORY;
        }
        DragQueryFileW(hDrop, i, item, chars + 1);
        paths[valid++] = item;
    }

    GlobalUnlock(stg.hGlobal);
    ReleaseStgMedium(&stg);

    BOOL copied = copy_path_list((const wchar_t * const *)paths, valid);
    for (UINT k = 0; k < valid; k++) heap_free(paths[k]);
    heap_free(paths);

    if (!copied) return E_FAIL;
    if (pdwEffect) *pdwEffect = DROPEFFECT_COPY;
    return S_OK;
}

static IDropTargetVtbl g_drop_target_vtbl = {
    DropTarget_QueryInterface,
    DropTarget_AddRef,
    DropTarget_Release,
    DropTarget_DragEnter,
    DropTarget_DragOver,
    DropTarget_DragLeave,
    DropTarget_Drop
};

typedef struct {
    IClassFactory iface;
} CopyClassFactory;

static HRESULT STDMETHODCALLTYPE Factory_QueryInterface(IClassFactory *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    if (guid_eq(riid, &MY_IID_IUnknown) || guid_eq(riid, &MY_IID_IClassFactory)) {
        *ppv = This;
        return S_OK;
    }
    *ppv = NULL;
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE Factory_AddRef(IClassFactory *This) {
    (void)This;
    return 2;
}

static ULONG STDMETHODCALLTYPE Factory_Release(IClassFactory *This) {
    (void)This;
    return 1;
}

static HRESULT STDMETHODCALLTYPE Factory_CreateInstance(
    IClassFactory *This, IUnknown *pUnkOuter, REFIID riid, void **ppv) {
    (void)This;
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (pUnkOuter) return CLASS_E_NOAGGREGATION;

    CopyDropTarget *obj = (CopyDropTarget *)heap_alloc(sizeof(CopyDropTarget));
    if (!obj) return E_OUTOFMEMORY;

    obj->iface.lpVtbl = &g_drop_target_vtbl;
    obj->ref_count = 1;
    InterlockedIncrement(&g_server_locks);

    HRESULT hr = obj->iface.lpVtbl->QueryInterface(&obj->iface, riid, ppv);
    obj->iface.lpVtbl->Release(&obj->iface);
    return hr;
}

static HRESULT STDMETHODCALLTYPE Factory_LockServer(IClassFactory *This, BOOL fLock) {
    (void)This;
    if (fLock) {
        InterlockedIncrement(&g_server_locks);
    } else if (InterlockedDecrement(&g_server_locks) <= 0 && g_main_tid != 0) {
        PostThreadMessageW(g_main_tid, WM_QUIT, 0, 0);
    }
    return S_OK;
}

static IClassFactoryVtbl g_factory_vtbl = {
    Factory_QueryInterface,
    Factory_AddRef,
    Factory_Release,
    Factory_CreateInstance,
    Factory_LockServer
};

static CopyClassFactory g_factory = { { &g_factory_vtbl } };

static int run_com_server(void) {
    g_main_tid = GetCurrentThreadId();
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) return 1;

    DWORD reg_cookie = 0;
    hr = CoRegisterClassObject(
        &CLSID_CopyFullPath,
        (IUnknown *)&g_factory.iface,
        CLSCTX_LOCAL_SERVER,
        REGCLS_SINGLEUSE,
        &reg_cookie);
    if (FAILED(hr)) {
        CoUninitialize();
        return 1;
    }

    /* Safety timeout (15s) in case COM activation is aborted before object creation */
    UINT_PTR timer_id = SetTimer(NULL, 0, 15000, NULL);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (msg.message == WM_TIMER && msg.wParam == timer_id) {
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (timer_id) KillTimer(NULL, timer_id);
    CoRevokeClassObject(reg_cookie);
    CoUninitialize();
    return 0;
}

/* Parse raw command line to avoid CommandLineToArgvW backslash-quote pitfalls on drive roots (e.g. "C:\"). */
static const wchar_t *skip_exe_name(const wchar_t *cmd) {
    const wchar_t *p = cmd;
    if (!p) return L"";
    if (*p == L'"') {
        p++;
        while (*p && *p != L'"') p++;
        if (*p == L'"') p++;
    } else {
        while (*p && *p != L' ' && *p != L'\t') p++;
    }
    while (*p == L' ' || *p == L'\t') p++;
    return p;
}

static BOOL starts_with_token_i(const wchar_t *s, const wchar_t *tok, const wchar_t **after) {
    SIZE_T tlen = wstr_len(tok);
    if (wstr_len(s) < tlen) return FALSE;
    if (CompareStringOrdinal(s, (int)tlen, tok, (int)tlen, TRUE) != CSTR_EQUAL) return FALSE;
    if (s[tlen] != L'\0' && s[tlen] != L' ' && s[tlen] != L'\t') return FALSE;
    const wchar_t *rest = s + tlen;
    while (*rest == L' ' || *rest == L'\t') rest++;
    if (after) *after = rest;
    return TRUE;
}

static int handle_background_arg(const wchar_t *rest) {
    SIZE_T len = wstr_len(rest);
    while (len > 0 && (rest[len - 1] == L' ' || rest[len - 1] == L'\t')) len--;
    if (len == 0) return 1;

    SIZE_T start = 0;
    if (len >= 2 && rest[0] == L'"' && rest[len - 1] == L'"') {
        start = 1;
        len -= 2;
    }
    if (len == 0) return 1;

    wchar_t *path = (wchar_t *)heap_alloc((len + 1) * sizeof(wchar_t));
    if (!path) return 1;
    for (SIZE_T i = 0; i < len; i++) path[i] = rest[start + i];
    path[len] = L'\0';

    const wchar_t *arr[1] = { path };
    BOOL ok = copy_path_list(arr, 1);
    heap_free(path);
    return ok ? 0 : 1;
}

void wWinMainCRTStartup(void) {
    const wchar_t *args = skip_exe_name(GetCommandLineW());
    const wchar_t *rest = NULL;
    int rc = 0;

    if (starts_with_token_i(args, L"-Embedding", &rest) ||
        starts_with_token_i(args, L"/Embedding", &rest)) {
        rc = run_com_server();
    } else if (starts_with_token_i(args, L"--bg", &rest)) {
        rc = handle_background_arg(rest);
    } else {
        int argc = 0;
        LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv && argc > 1) {
            rc = copy_path_list((const wchar_t * const *)(argv + 1), (UINT)(argc - 1)) ? 0 : 1;
        } else {
            rc = 1;
        }
        if (argv) LocalFree(argv);
    }

    ExitProcess((UINT)rc);
}
