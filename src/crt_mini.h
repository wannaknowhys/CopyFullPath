#ifndef COPYFULLPATH_CRT_MINI_H
#define COPYFULLPATH_CRT_MINI_H

#include <stddef.h>
#include <stdint.h>

#ifdef _MSC_VER
#pragma function(memset, memcpy, memmove, memcmp, wcslen)
#endif

#if defined(__clang__) || defined(__GNUC__)
#define CRT_USED __attribute__((used))
#else
#define CRT_USED
#endif

CRT_USED void * __cdecl memset(void *dst, int val, size_t len) {
    unsigned char *d = (unsigned char *)dst;
    unsigned char v = (unsigned char)val;
    while (len--) {
        *d++ = v;
    }
    return dst;
}

CRT_USED void * __cdecl memcpy(void *dst, const void *src, size_t len) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (len--) {
        *d++ = *s++;
    }
    return dst;
}

CRT_USED void * __cdecl memmove(void *dst, const void *src, size_t len) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d == s || len == 0) return dst;
    if (d < s) {
        while (len--) *d++ = *s++;
    } else {
        d += len;
        s += len;
        while (len--) *--d = *--s;
    }
    return dst;
}

CRT_USED int __cdecl memcmp(const void *a, const void *b, size_t len) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    while (len--) {
        if (*pa != *pb) return (*pa < *pb) ? -1 : 1;
        pa++;
        pb++;
    }
    return 0;
}

CRT_USED size_t __cdecl wcslen(const wchar_t *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

#ifdef _MSC_VER
int _fltused = 0;
#endif

#endif /* COPYFULLPATH_CRT_MINI_H */
