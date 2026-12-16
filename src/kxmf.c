///////////////////////////////////////////////////////////////////////////////
//
// kxmf.c - Standalone Media Foundation (mfplat.dll) VxKex extension for
// Windows 7 (x64).
//
// Forwards all Windows 7 MFPlat.dll exports and VxKex mfdevmgr/KxDx DXGI
// Media Foundation exports, and implements Windows 10's MFTEnum2 over
// native Windows 7 MFPlat!MFTEnumEx so modern apps (e.g. DiscordPhoenix)
// can enumerate H.264 / AAC Media Foundation transforms cleanly.
//
///////////////////////////////////////////////////////////////////////////////

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "kx_diag.h"

typedef HRESULT (WINAPI *PFN_MFTEnumEx)(
    GUID        guidCategory,
    UINT32      Flags,
    const void *pInputType,
    const void *pOutputType,
    void     ***pppMFTActivate,
    UINT32     *pnumMFTActivate);

static PFN_MFTEnumEx GetNativeMFTEnumEx(void) {
    static PFN_MFTEnumEx pFn = NULL;
    if (!pFn) {
        HMODULE h = GetModuleHandleW(L"MFPlat.dll");
        if (!h) h = LoadLibraryW(L"MFPlat.dll");
        if (h) pFn = (PFN_MFTEnumEx)(void *)GetProcAddress(h, "MFTEnumEx");
    }
    return pFn;
}

HRESULT WINAPI Ext_MFTEnum2(
    GUID        guidCategory,
    UINT32      Flags,
    const void *pInputType,
    const void *pOutputType,
    void       *pAttributes,
    void     ***pppMFTActivate,
    UINT32     *pnumMFTActivate)
{
    (void)pAttributes; /* Win10 adapter LUID filter not supported on Win7 */

    if (!pppMFTActivate || !pnumMFTActivate) {
        return E_POINTER;
    }
    *pppMFTActivate = NULL;
    *pnumMFTActivate = 0;

    PFN_MFTEnumEx pEnumEx = GetNativeMFTEnumEx();
    if (!pEnumEx) {
        return E_NOTIMPL;
    }

    /* Mask out Win10-only flags (keep Win7 MFT_ENUM_FLAG_* bits 0x000001FF). */
    UINT32 win7Flags = Flags & 0x000001FFU;
    HRESULT hr = pEnumEx(guidCategory, win7Flags, pInputType, pOutputType, pppMFTActivate, pnumMFTActivate);
    if (hr == E_INVALIDARG && (win7Flags & ~0x7FU) != 0) {
        hr = pEnumEx(guidCategory, win7Flags & 0x7FU, pInputType, pOutputType, pppMFTActivate, pnumMFTActivate);
    }

    if (KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxmf");
        KxDiagAscii(&b, "MFTEnum2 cat="); KxDiagGuid(&b, &guidCategory);
        KxDiagAscii(&b, " flags="); KxDiagHex32(&b, Flags);
        KxDiagAscii(&b, " count="); KxDiagDec(&b, *pnumMFTActivate);
        KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
        KxDiagEmit(&b);
    }
    return hr;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID Reserved) {
    (void)Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}
