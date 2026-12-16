///////////////////////////////////////////////////////////////////////////////
//
// kxcr2.c - Extension DLL for crypt32.dll on Windows 7 (x64).
//
// Clamps CERT_CHAIN_ENGINE_CONFIG.cbSize from 88 (Windows 8+ SDK, includes
// dwExclusiveFlags) to 80 (Windows 7 maximum) in CertCreateCertificateChainEngine
// so rustls-platform-verifier / reqwest succeeds on Windows 7.
//
///////////////////////////////////////////////////////////////////////////////

typedef int                 BOOL;
typedef unsigned char       BYTE;
typedef unsigned long       DWORD;
typedef void               *HANDLE;
typedef void               *HMODULE;
typedef void               *PVOID;
typedef unsigned long long  SIZE_T;

#define WINAPI              __stdcall
#define TRUE                1
#define DLL_PROCESS_ATTACH  1

#include "kx_diag.h"

__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE Module);
__declspec(dllimport) BOOL WINAPI CertCreateCertificateChainEngine(const void *pConfig, HANDLE *phChainEngine);

void *memcpy(void *dst, const void *src, SIZE_T n) {
    volatile BYTE *d = (volatile BYTE *)dst;
    const BYTE *s = (const BYTE *)src;
    while (n--) *d++ = *s++;
    return dst;
}

BOOL WINAPI Ext_CertCreateCertificateChainEngine(const void *pConfig, HANDLE *phChainEngine) {
    DWORD origSize = pConfig ? *(const DWORD *)pConfig : 0;
    BOOL ok;
    if (pConfig && origSize > 80) {
        BYTE copy[80];
        memcpy(copy, pConfig, 80);
        *(DWORD *)copy = 80;
        ok = CertCreateCertificateChainEngine(copy, phChainEngine);
    } else {
        ok = CertCreateCertificateChainEngine(pConfig, phChainEngine);
    }
    if (!ok && KxDiagEnabled()) {
        DWORD err = GetLastError();
        KxDiagBuf b; KxDiagInit(&b, "kxcr2");
        KxDiagAscii(&b, "CertCreateCertificateChainEngine FAILED cbSize="); KxDiagDec(&b, origSize);
        KxDiagAscii(&b, " err="); KxDiagDec(&b, err);
        KxDiagEmit(&b);
    }
    return ok;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID Reserved) {
    (void) Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}
