///////////////////////////////////////////////////////////////////////////////
//
// kxk32.c - Thin wrapper over VxKex KxBase.dll for Windows 7 (x64).
//
// Normalizes GetModuleFileNameW / GetModuleFileNameA for VxKex system DLL
// rewrites (kxbase.dll / kxk32.dll -> <System32>\kernel32.dll,
// kxmf.dll -> <System32>\mfplat.dll) so applications that verify system DLLs
// were loaded from System32 (such as Discord's NVDEC/CUDA and Media Foundation
// loaders) pass their System32 path checks on Windows 7 + VxKex.
//
///////////////////////////////////////////////////////////////////////////////

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "kx_diag.h"

static WCHAR ToLowerW(WCHAR c) {
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + (L'a' - L'A')) : c;
}

static char ToLowerA(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static BOOL EqIgnoreCaseW(const WCHAR *a, const WCHAR *b) {
    while (*a && *b) {
        if (ToLowerW(*a) != ToLowerW(*b)) return FALSE;
        ++a; ++b;
    }
    return *a == 0 && *b == 0;
}

static BOOL EqIgnoreCaseA(const char *a, const char *b) {
    while (*a && *b) {
        if (ToLowerA(*a) != ToLowerA(*b)) return FALSE;
        ++a; ++b;
    }
    return *a == 0 && *b == 0;
}

static BOOL ContainsSubstrIgnoreCaseW(const WCHAR *hay, const WCHAR *needle) {
    for (const WCHAR *h = hay; *h; ++h) {
        const WCHAR *a = h;
        const WCHAR *b = needle;
        while (*a && *b && ToLowerW(*a) == ToLowerW(*b)) { ++a; ++b; }
        if (*b == 0) return TRUE;
    }
    return FALSE;
}

static BOOL ContainsSubstrIgnoreCaseA(const char *hay, const char *needle) {
    for (const char *h = hay; *h; ++h) {
        const char *a = h;
        const char *b = needle;
        while (*a && *b && ToLowerA(*a) == ToLowerA(*b)) { ++a; ++b; }
        if (*b == 0) return TRUE;
    }
    return FALSE;
}

static const WCHAR *MapKexRewriteNameW(const WCHAR *baseName) {
    if (EqIgnoreCaseW(baseName, L"kxbase.dll") || EqIgnoreCaseW(baseName, L"kxk32.dll")) {
        return L"kernel32.dll";
    }
    if (EqIgnoreCaseW(baseName, L"kxmf.dll")) {
        return L"mfplat.dll";
    }
    return NULL;
}

static const char *MapKexRewriteNameA(const char *baseName) {
    if (EqIgnoreCaseA(baseName, "kxbase.dll") || EqIgnoreCaseA(baseName, "kxk32.dll")) {
        return "kernel32.dll";
    }
    if (EqIgnoreCaseA(baseName, "kxmf.dll")) {
        return "mfplat.dll";
    }
    return NULL;
}

DWORD WINAPI Ext_GetModuleFileNameW(HMODULE hModule, LPWSTR lpFilename, DWORD nSize) {
    DWORD ret = GetModuleFileNameW(hModule, lpFilename, nSize);
    if (!hModule || ret == 0 || !lpFilename || nSize == 0) {
        return ret;
    }
    /* Only rewrite when the call completed (not truncated) and resides in VxKex */
    if (ret < nSize && (ContainsSubstrIgnoreCaseW(lpFilename, L"\\kex64\\") ||
                        ContainsSubstrIgnoreCaseW(lpFilename, L"\\vxkex\\"))) {
        const WCHAR *base = lpFilename;
        for (const WCHAR *p = lpFilename; *p; ++p) {
            if (*p == L'\\' || *p == L'/') base = p + 1;
        }
        const WCHAR *mapped = MapKexRewriteNameW(base);
        if (mapped) {
            WCHAR sysDir[MAX_PATH];
            DWORD sysLen = GetSystemDirectoryW(sysDir, MAX_PATH);
            if (sysLen > 0 && sysLen < MAX_PATH - 32) {
                DWORD mappedLen = 0;
                while (mapped[mappedLen]) ++mappedLen;
                DWORD total = sysLen + 1 + mappedLen;
                if (total < nSize) {
                    for (DWORD i = 0; i < sysLen; ++i) lpFilename[i] = sysDir[i];
                    lpFilename[sysLen] = L'\\';
                    for (DWORD i = 0; i < mappedLen; ++i) lpFilename[sysLen + 1 + i] = mapped[i];
                    lpFilename[total] = 0;
                    SetLastError(ERROR_SUCCESS);
                    return total;
                } else {
                    WCHAR full[MAX_PATH];
                    for (DWORD i = 0; i < sysLen; ++i) full[i] = sysDir[i];
                    full[sysLen] = L'\\';
                    for (DWORD i = 0; i < mappedLen; ++i) full[sysLen + 1 + i] = mapped[i];
                    full[total] = 0;
                    for (DWORD i = 0; i + 1 < nSize; ++i) lpFilename[i] = full[i];
                    lpFilename[nSize - 1] = 0;
                    SetLastError(ERROR_INSUFFICIENT_BUFFER);
                    return nSize;
                }
            }
        }
    }
    return ret;
}

DWORD WINAPI Ext_GetModuleFileNameA(HMODULE hModule, LPSTR lpFilename, DWORD nSize) {
    DWORD ret = GetModuleFileNameA(hModule, lpFilename, nSize);
    if (!hModule || ret == 0 || !lpFilename || nSize == 0) {
        return ret;
    }
    if (ret < nSize && (ContainsSubstrIgnoreCaseA(lpFilename, "\\kex64\\") ||
                        ContainsSubstrIgnoreCaseA(lpFilename, "\\vxkex\\"))) {
        const char *base = lpFilename;
        for (const char *p = lpFilename; *p; ++p) {
            if (*p == '\\' || *p == '/') base = p + 1;
        }
        const char *mapped = MapKexRewriteNameA(base);
        if (mapped) {
            char sysDir[MAX_PATH];
            DWORD sysLen = GetSystemDirectoryA(sysDir, MAX_PATH);
            if (sysLen > 0 && sysLen < MAX_PATH - 32) {
                DWORD mappedLen = 0;
                while (mapped[mappedLen]) ++mappedLen;
                DWORD total = sysLen + 1 + mappedLen;
                if (total < nSize) {
                    for (DWORD i = 0; i < sysLen; ++i) lpFilename[i] = sysDir[i];
                    lpFilename[sysLen] = '\\';
                    for (DWORD i = 0; i < mappedLen; ++i) lpFilename[sysLen + 1 + i] = mapped[i];
                    lpFilename[total] = 0;
                    SetLastError(ERROR_SUCCESS);
                    return total;
                } else {
                    char full[MAX_PATH];
                    for (DWORD i = 0; i < sysLen; ++i) full[i] = sysDir[i];
                    full[sysLen] = '\\';
                    for (DWORD i = 0; i < mappedLen; ++i) full[sysLen + 1 + i] = mapped[i];
                    full[total] = 0;
                    for (DWORD i = 0; i + 1 < nSize; ++i) lpFilename[i] = full[i];
                    lpFilename[nSize - 1] = 0;
                    SetLastError(ERROR_INSUFFICIENT_BUFFER);
                    return nSize;
                }
            }
        }
    }
    return ret;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID Reserved) {
    (void)Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}
