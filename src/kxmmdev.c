///////////////////////////////////////////////////////////////////////////////
//
// kxmmdev.c - Extension DLL for mmdevapi.dll on Windows 7 (x64).
//
// Forwards all Windows 7 mmdevapi.dll exports to the real mmdevapi.dll and
// provides a safe Windows 7 stub for ActivateAudioInterfaceAsync (Windows 8+).
//
///////////////////////////////////////////////////////////////////////////////

typedef int                 BOOL;
typedef unsigned char       BYTE;
typedef unsigned short      WORD;
typedef unsigned short      WCHAR;
typedef unsigned long       DWORD;
typedef long                LONG;
typedef long                HRESULT;
typedef void               *PVOID;
typedef void               *HMODULE;
typedef const WCHAR        *PCWSTR;

#define WINAPI              __stdcall
#define TRUE                1
#define NULL                ((void *) 0)
#define DLL_PROCESS_ATTACH  1
#define E_NOTIMPL           ((HRESULT) 0x80004001L)

#include "kx_diag.h"

__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE Module);

static volatile long Logged;

HRESULT WINAPI Ext_ActivateAudioInterfaceAsync(
    PCWSTR       deviceInterfacePath,
    const PVOID  riid,
    PVOID        activationParams,
    PVOID        completionHandler,
    PVOID       *activationOperation)
{
    (void) deviceInterfacePath;
    (void) riid;
    (void) activationParams;
    (void) completionHandler;

    if (activationOperation) {
        *activationOperation = NULL;
    }

    if (KxDiagEnabled() && __sync_add_and_fetch(&Logged, 1) == 1) {
        KxDiagBuf b; KxDiagInit(&b, "kxmmdev");
        KxDiagAscii(&b, "ActivateAudioInterfaceAsync stub called -> E_NOTIMPL");
        KxDiagEmit(&b);
    }

    return E_NOTIMPL;
}

BOOL WINAPI DllMain(
    HMODULE DllHandle,
    DWORD   Reason,
    PVOID   Reserved)
{
    (void) Reserved;

    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }

    return TRUE;
}
