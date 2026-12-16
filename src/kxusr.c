///////////////////////////////////////////////////////////////////////////////
//
// kxusr.c - Thin wrapper over VxKex KxUser.dll that strips the Windows 8+
// WS_EX_NOREDIRECTIONBITMAP (0x00200000) extended window style on Windows 7.
//
///////////////////////////////////////////////////////////////////////////////

typedef unsigned long   DWORD;
typedef const unsigned short *PCWSTR;
typedef const char     *PCSTR;
typedef void           *HWND;
typedef void           *HMENU;
typedef void           *HINSTANCE;
typedef void           *HMODULE;
typedef void           *PVOID;
typedef int             BOOL;

#define WINAPI                      __stdcall
#define TRUE                        1
#define DLL_PROCESS_ATTACH          1
#define WS_EX_NOREDIRECTIONBITMAP   0x00200000UL

#include "kx_diag.h"

__declspec(dllimport) BOOL WINAPI DisableThreadLibraryCalls(HMODULE Module);

__declspec(dllimport) HWND WINAPI CreateWindowExW(
    DWORD dwExStyle, PCWSTR lpClassName, PCWSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight,
    HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, PVOID lpParam);

__declspec(dllimport) HWND WINAPI CreateWindowExA(
    DWORD dwExStyle, PCSTR lpClassName, PCSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight,
    HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, PVOID lpParam);

HWND WINAPI Ext_CreateWindowExW(
    DWORD dwExStyle, PCWSTR lpClassName, PCWSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight,
    HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, PVOID lpParam)
{
    DWORD origEx = dwExStyle;
    dwExStyle &= ~WS_EX_NOREDIRECTIONBITMAP;
    HWND hwnd = CreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle,
                                X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
    if (!hwnd && KxDiagEnabled()) {
        DWORD err = GetLastError();
        KxDiagBuf b; KxDiagInit(&b, "kxusr");
        KxDiagAscii(&b, "CreateWindowExW FAILED exStyle="); KxDiagHex32(&b, origEx);
        KxDiagAscii(&b, " style="); KxDiagHex32(&b, dwStyle);
        KxDiagAscii(&b, " err="); KxDiagDec(&b, err);
        KxDiagEmit(&b);
    }
    return hwnd;
}

HWND WINAPI Ext_CreateWindowExA(
    DWORD dwExStyle, PCSTR lpClassName, PCSTR lpWindowName, DWORD dwStyle,
    int X, int Y, int nWidth, int nHeight,
    HWND hWndParent, HMENU hMenu, HINSTANCE hInstance, PVOID lpParam)
{
    DWORD origEx = dwExStyle;
    dwExStyle &= ~WS_EX_NOREDIRECTIONBITMAP;
    HWND hwnd = CreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle,
                                X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam);
    if (!hwnd && KxDiagEnabled()) {
        DWORD err = GetLastError();
        KxDiagBuf b; KxDiagInit(&b, "kxusr");
        KxDiagAscii(&b, "CreateWindowExA FAILED exStyle="); KxDiagHex32(&b, origEx);
        KxDiagAscii(&b, " style="); KxDiagHex32(&b, dwStyle);
        KxDiagAscii(&b, " err="); KxDiagDec(&b, err);
        KxDiagEmit(&b);
    }
    return hwnd;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID Reserved)
{
    (void) Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}
