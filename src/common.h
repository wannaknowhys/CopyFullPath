#ifndef COPYFULLPATH_COMMON_H
#define COPYFULLPATH_COMMON_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>

#define APP_NAME             L"CopyFullPath"
#define APP_VERSION          L"0.0.1"
#define VERB_NAME            L"CopyFullPath"
#define WORKER_EXE_NAME      L"copypath.exe"
#define SETUP_EXE_NAME       L"setup.exe"
#define LANG_FILE_NAME       L"lang.ini"
#define CLSID_COPYPATH_STR   L"{25C2DA95-70FA-460D-8738-E7B6CED367ED}"

/* {25C2DA95-70FA-460D-8738-E7B6CED367ED} */
static const GUID CLSID_CopyFullPath = {
    0x25c2da95, 0x70fa, 0x460d,
    { 0x87, 0x38, 0xe7, 0xb6, 0xce, 0xd3, 0x67, 0xed }
};

/* Minimal zero-CRT memory and wide-string helpers */
static inline void *heap_alloc(SIZE_T bytes) {
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
}

static inline void *heap_realloc(void *ptr, SIZE_T bytes) {
    if (!ptr) return heap_alloc(bytes);
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ptr, bytes);
}

static inline void heap_free(void *ptr) {
    if (ptr) HeapFree(GetProcessHeap(), 0, ptr);
}

static inline SIZE_T wstr_len(const wchar_t *s) {
    SIZE_T n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static inline void wstr_copy(wchar_t *dst, SIZE_T dst_cap, const wchar_t *src) {
    SIZE_T i = 0;
    if (!dst || dst_cap == 0) return;
    if (!src) {
        dst[0] = L'\0';
        return;
    }
    while (i + 1 < dst_cap && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = L'\0';
}

static inline int wstr_icmp(const wchar_t *a, const wchar_t *b) {
    return CompareStringOrdinal(a ? a : L"", -1, b ? b : L"", -1, TRUE) - CSTR_EQUAL;
}

static inline int wstr_eq_i(const wchar_t *a, const wchar_t *b) {
    return CompareStringOrdinal(a ? a : L"", -1, b ? b : L"", -1, TRUE) == CSTR_EQUAL;
}

/* Format a wide string into a newly heap-allocated buffer; caller must heap_free(). */
static inline wchar_t *wstr_join2(const wchar_t *a, const wchar_t *b) {
    SIZE_T la = wstr_len(a);
    SIZE_T lb = wstr_len(b);
    wchar_t *out = (wchar_t *)heap_alloc((la + lb + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    for (SIZE_T i = 0; i < la; i++) out[i] = a[i];
    for (SIZE_T i = 0; i < lb; i++) out[la + i] = b[i];
    out[la + lb] = L'\0';
    return out;
}

static inline wchar_t *wstr_join_path(const wchar_t *dir, const wchar_t *file) {
    SIZE_T ld = wstr_len(dir);
    SIZE_T lf = wstr_len(file);
    int need_sep = (ld > 0 && dir[ld - 1] != L'\\' && dir[ld - 1] != L'/') ? 1 : 0;
    wchar_t *out = (wchar_t *)heap_alloc((ld + (SIZE_T)need_sep + lf + 1) * sizeof(wchar_t));
    if (!out) return NULL;
    for (SIZE_T i = 0; i < ld; i++) out[i] = dir[i];
    if (need_sep) out[ld] = L'\\';
    for (SIZE_T i = 0; i < lf; i++) out[ld + (SIZE_T)need_sep + i] = file[i];
    out[ld + (SIZE_T)need_sep + lf] = L'\0';
    return out;
}

static inline BOOL get_exe_dir(wchar_t *buf, DWORD cap) {
    DWORD len = GetModuleFileNameW(NULL, buf, cap);
    if (len == 0 || len >= cap) return FALSE;
    while (len > 0 && buf[len - 1] != L'\\' && buf[len - 1] != L'/') {
        len--;
    }
    if (len > 1 && (buf[len - 1] == L'\\' || buf[len - 1] == L'/')) {
        len--;
    }
    buf[len] = L'\0';
    return TRUE;
}

#endif /* COPYFULLPATH_COMMON_H */
