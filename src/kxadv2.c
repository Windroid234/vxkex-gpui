///////////////////////////////////////////////////////////////////////////////
//
// kxadv2.c - Thin wrapper over VxKex KxAdvapi.dll adding TraceQueryInformation
// (Windows 8+) for DiscordSystemHelper.exe on Windows 7 (x64).
//
///////////////////////////////////////////////////////////////////////////////

typedef int                 BOOL;
typedef unsigned long       DWORD;
typedef unsigned long       ULONG;
typedef unsigned long long  TRACEHANDLE;
typedef void               *HMODULE;
typedef void               *PVOID;

#define WINAPI              __stdcall
#define TRUE                1
#define DLL_PROCESS_ATTACH  1
#define ERROR_NOT_SUPPORTED 50UL

#include "kx_diag.h"

__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE Module);

ULONG WINAPI Ext_TraceQueryInformation(
    TRACEHANDLE SessionHandle,
    int         InformationClass,
    PVOID       TraceInformation,
    ULONG       InformationLength,
    ULONG      *ReturnLength)
{
    (void) SessionHandle;
    (void) InformationClass;
    (void) TraceInformation;
    (void) InformationLength;
    if (ReturnLength) *ReturnLength = 0;
    if (KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxadv2");
        KxDiagAscii(&b, "TraceQueryInformation stub called -> ERROR_NOT_SUPPORTED");
        KxDiagEmit(&b);
    }
    return ERROR_NOT_SUPPORTED;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID Reserved) {
    (void) Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}
