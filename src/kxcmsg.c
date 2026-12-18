///////////////////////////////////////////////////////////////////////////////
//
// kxcmsg.c - Extension DLL for coremessaging.dll on Windows 7 (x64).
//
// Provides CreateDispatcherQueueController (Windows 10 1709+) returning
// E_NOTIMPL so Rust / GPUI applications that statically link CoreMessaging.dll
// for optional WinRT/GraphicsCapture features start cleanly on Windows 7.
//
///////////////////////////////////////////////////////////////////////////////

typedef int             BOOL;
typedef unsigned long   DWORD;
typedef long            HRESULT;
typedef void           *HMODULE;
typedef void           *PVOID;

#define WINAPI              __stdcall
#define TRUE                1
#define NULL                ((void *)0)
#define DLL_PROCESS_ATTACH  1
#define E_NOTIMPL           ((HRESULT)0x80004001L)

typedef struct _DispatcherQueueOptions {
    DWORD   dwSize;
    int     threadType;
    int     apartmentType;
} DispatcherQueueOptions;

#include "kx_diag.h"

__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE Module);

HRESULT WINAPI Ext_CreateDispatcherQueueController(
    DispatcherQueueOptions  options,
    PVOID                  *dispatcherQueueController)
{
    (void)options;
    if (dispatcherQueueController) {
        *dispatcherQueueController = NULL;
    }
    if (KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxcmsg");
        KxDiagAscii(&b, "CreateDispatcherQueueController stub called -> E_NOTIMPL");
        KxDiagEmit(&b);
    }
    return E_NOTIMPL;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID Reserved) {
    (void)Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}
