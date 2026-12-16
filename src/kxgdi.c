///////////////////////////////////////////////////////////////////////////////
//
// kxgdi.c - Standalone gdi32.dll VxKex extension for Windows 7 (x64).
//
// Implemented functions:
//   - D3DKMTGetMultiPlaneOverlayCaps (Windows 8.1+):
//       Zeroes output capabilities and returns STATUS_NOT_SUPPORTED.
//   - D3DKMTOpenAdapterFromLuid (Windows 8+):
//       Delegates to native gdi32!D3DKMTOpenAdapterFromLuid when present
//       (e.g. WDDM2Win7 / Windows 8+), or enumerates display adapters via
//       SetupAPI / EnumDisplayDevicesW on stock Windows 7 SP1.
//
///////////////////////////////////////////////////////////////////////////////

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef LONG NTSTATUS;
typedef UINT D3DKMT_HANDLE;

#define NT_SUCCESS(s)               (((NTSTATUS)(s)) >= 0)
#ifndef STATUS_SUCCESS
#define STATUS_SUCCESS              ((NTSTATUS)0x00000000L)
#endif
#ifndef STATUS_INVALID_PARAMETER
#define STATUS_INVALID_PARAMETER    ((NTSTATUS)0xC000000DL)
#endif
#ifndef STATUS_NOT_SUPPORTED
#define STATUS_NOT_SUPPORTED        ((NTSTATUS)0xC00000BBL)
#endif

typedef struct _D3DKMT_OPENADAPTERFROMLUID {
    LUID            AdapterLuid;
    D3DKMT_HANDLE   hAdapter;
} D3DKMT_OPENADAPTERFROMLUID;

typedef struct _D3DKMT_OPENADAPTERFROMDEVICENAME {
    PCWSTR          pDeviceName;
    D3DKMT_HANDLE   hAdapter;
    LUID            AdapterLuid;
} D3DKMT_OPENADAPTERFROMDEVICENAME;

typedef struct _D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME {
    WCHAR           DeviceName[32];
    D3DKMT_HANDLE   hAdapter;
    LUID            AdapterLuid;
    UINT            VidPnSourceId;
} D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME;

typedef struct _D3DKMT_CLOSEADAPTER {
    D3DKMT_HANDLE   hAdapter;
} D3DKMT_CLOSEADAPTER;

typedef struct _D3DKMT_GET_MULTIPLANE_OVERLAY_CAPS {
    D3DKMT_HANDLE   hAdapter;
    UINT            VidPnSourceId;
    UINT            MaxPlanes;
    UINT            MaxRGBPlanes;
    UINT            MaxYUVPlanes;
    UINT            OverlayCaps;
    float           MaxStretchFactor;
    float           MaxShrinkFactor;
} D3DKMT_GET_MULTIPLANE_OVERLAY_CAPS;

typedef struct _SP_DEVICE_INTERFACE_DATA_MIN {
    DWORD       cbSize;
    GUID        InterfaceClassGuid;
    DWORD       Flags;
    ULONG_PTR   Reserved;
} SP_DEVICE_INTERFACE_DATA_MIN;

#define DIGCF_PRESENT           0x00000002UL
#define DIGCF_DEVICEINTERFACE   0x00000010UL

static const GUID kGuidDisplayDeviceArrival = {
    0x1CA05180, 0xA699, 0x450A, {0x9A, 0x0C, 0xDE, 0x4F, 0xBE, 0x3D, 0xDD, 0x89}
};

typedef NTSTATUS (WINAPI *PFN_OpenAdapterFromLuid)(D3DKMT_OPENADAPTERFROMLUID *);
typedef NTSTATUS (WINAPI *PFN_OpenAdapterFromDeviceName)(D3DKMT_OPENADAPTERFROMDEVICENAME *);
typedef NTSTATUS (WINAPI *PFN_OpenAdapterFromGdiDisplayName)(D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME *);
typedef NTSTATUS (WINAPI *PFN_CloseAdapter)(const D3DKMT_CLOSEADAPTER *);

typedef HANDLE (WINAPI *PFN_SetupDiGetClassDevsW)(const GUID *, PCWSTR, HWND, DWORD);
typedef BOOL   (WINAPI *PFN_SetupDiEnumDeviceInterfaces)(HANDLE, PVOID, const GUID *, DWORD, SP_DEVICE_INTERFACE_DATA_MIN *);
typedef BOOL   (WINAPI *PFN_SetupDiGetDeviceInterfaceDetailW)(HANDLE, SP_DEVICE_INTERFACE_DATA_MIN *, PVOID, DWORD, DWORD *, PVOID);
typedef BOOL   (WINAPI *PFN_SetupDiDestroyDeviceInfoList)(HANDLE);
typedef BOOL   (WINAPI *PFN_EnumDisplayDevicesW)(PCWSTR, DWORD, DISPLAY_DEVICEW *, DWORD);

void *memset(void *dst, int val, size_t n) {
    volatile BYTE *p = (volatile BYTE *)dst;
    while (n--) *p++ = (BYTE)val;
    return dst;
}

static BOOL LuidEq(LUID a, LUID b) {
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}

static PFN_OpenAdapterFromLuid           pNativeOpenFromLuid;
static PFN_OpenAdapterFromDeviceName     pOpenFromDeviceName;
static PFN_OpenAdapterFromGdiDisplayName pOpenFromGdiName;
static PFN_CloseAdapter                  pCloseAdapter;
static PFN_SetupDiGetClassDevsW          pSetupDiGetClassDevsW;
static PFN_SetupDiEnumDeviceInterfaces   pSetupDiEnumDeviceInterfaces;
static PFN_SetupDiGetDeviceInterfaceDetailW pSetupDiGetDetailW;
static PFN_SetupDiDestroyDeviceInfoList  pSetupDiDestroyList;
static PFN_EnumDisplayDevicesW           pEnumDisplayDevicesW;
static volatile LONG                     gResolved;

static void ResolveOnce(void) {
    if (gResolved) return;

    HMODULE hGdi = GetModuleHandleW(L"gdi32.dll");
    if (!hGdi) hGdi = LoadLibraryW(L"gdi32.dll");
    if (hGdi) {
        pNativeOpenFromLuid = (PFN_OpenAdapterFromLuid)(void *)GetProcAddress(hGdi, "D3DKMTOpenAdapterFromLuid");
        pOpenFromDeviceName = (PFN_OpenAdapterFromDeviceName)(void *)GetProcAddress(hGdi, "D3DKMTOpenAdapterFromDeviceName");
        pOpenFromGdiName    = (PFN_OpenAdapterFromGdiDisplayName)(void *)GetProcAddress(hGdi, "D3DKMTOpenAdapterFromGdiDisplayName");
        pCloseAdapter       = (PFN_CloseAdapter)(void *)GetProcAddress(hGdi, "D3DKMTCloseAdapter");
    }

    if (!pNativeOpenFromLuid) {
        HMODULE hSetup = LoadLibraryW(L"setupapi.dll");
        if (hSetup) {
            pSetupDiGetClassDevsW        = (PFN_SetupDiGetClassDevsW)(void *)GetProcAddress(hSetup, "SetupDiGetClassDevsW");
            pSetupDiEnumDeviceInterfaces = (PFN_SetupDiEnumDeviceInterfaces)(void *)GetProcAddress(hSetup, "SetupDiEnumDeviceInterfaces");
            pSetupDiGetDetailW           = (PFN_SetupDiGetDeviceInterfaceDetailW)(void *)GetProcAddress(hSetup, "SetupDiGetDeviceInterfaceDetailW");
            pSetupDiDestroyList          = (PFN_SetupDiDestroyDeviceInfoList)(void *)GetProcAddress(hSetup, "SetupDiDestroyDeviceInfoList");
        }
        HMODULE hUser = LoadLibraryW(L"user32.dll");
        if (hUser) {
            pEnumDisplayDevicesW = (PFN_EnumDisplayDevicesW)(void *)GetProcAddress(hUser, "EnumDisplayDevicesW");
        }
    }

    InterlockedExchange(&gResolved, 1);
}

static void CloseKmt(D3DKMT_HANDLE h) {
    if (pCloseAdapter && h) {
        D3DKMT_CLOSEADAPTER c;
        c.hAdapter = h;
        pCloseAdapter(&c);
    }
}

NTSTATUS WINAPI Ext_D3DKMTOpenAdapterFromLuid(D3DKMT_OPENADAPTERFROMLUID *Args) {
    ResolveOnce();

    if (pNativeOpenFromLuid) {
        return pNativeOpenFromLuid(Args);
    }

    if (!Args || IsBadReadPtr(Args, sizeof(*Args)) || IsBadWritePtr(&Args->hAdapter, sizeof(Args->hAdapter))) {
        return STATUS_INVALID_PARAMETER;
    }

    LUID target = Args->AdapterLuid;

    // Strategy 1: SetupAPI display device interfaces (finds headless/render-only GPUs too)
    if (pOpenFromDeviceName && pSetupDiGetClassDevsW && pSetupDiEnumDeviceInterfaces &&
        pSetupDiGetDetailW && pSetupDiDestroyList) {
        HANDLE info = pSetupDiGetClassDevsW(&kGuidDisplayDeviceArrival, NULL, NULL,
                                            DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (info != INVALID_HANDLE_VALUE) {
            HANDLE heap = GetProcessHeap();
            for (DWORD i = 0; ; ++i) {
                SP_DEVICE_INTERFACE_DATA_MIN ifData;
                memset(&ifData, 0, sizeof(ifData));
                ifData.cbSize = sizeof(ifData);
                if (!pSetupDiEnumDeviceInterfaces(info, NULL, &kGuidDisplayDeviceArrival, i, &ifData)) {
                    break;
                }
                DWORD req = 0;
                pSetupDiGetDetailW(info, &ifData, NULL, 0, &req, NULL);
                if (req < 8 + sizeof(WCHAR)) continue;

                BYTE *detail = (BYTE *)HeapAlloc(heap, HEAP_ZERO_MEMORY, req);
                if (!detail) continue;
                *(DWORD *)detail = 8; // sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) on x64

                if (pSetupDiGetDetailW(info, &ifData, detail, req, NULL, NULL)) {
                    D3DKMT_OPENADAPTERFROMDEVICENAME openArgs;
                    memset(&openArgs, 0, sizeof(openArgs));
                    openArgs.pDeviceName = (PCWSTR)(detail + sizeof(DWORD));
                    if (NT_SUCCESS(pOpenFromDeviceName(&openArgs))) {
                        if (LuidEq(openArgs.AdapterLuid, target)) {
                            Args->hAdapter = openArgs.hAdapter;
                            HeapFree(heap, 0, detail);
                            pSetupDiDestroyList(info);
                            return STATUS_SUCCESS;
                        }
                        CloseKmt(openArgs.hAdapter);
                    }
                }
                HeapFree(heap, 0, detail);
            }
            pSetupDiDestroyList(info);
        }
    }

    // Strategy 2: GDI display names fallback
    if (pOpenFromGdiName && pEnumDisplayDevicesW) {
        for (DWORD i = 0; ; ++i) {
            DISPLAY_DEVICEW dd;
            memset(&dd, 0, sizeof(dd));
            dd.cb = sizeof(dd);
            if (!pEnumDisplayDevicesW(NULL, i, &dd, 0)) break;

            D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME openArgs;
            memset(&openArgs, 0, sizeof(openArgs));
            for (UINT c = 0; c < 31 && dd.DeviceName[c]; ++c) {
                openArgs.DeviceName[c] = dd.DeviceName[c];
            }
            if (NT_SUCCESS(pOpenFromGdiName(&openArgs))) {
                if (LuidEq(openArgs.AdapterLuid, target)) {
                    Args->hAdapter = openArgs.hAdapter;
                    return STATUS_SUCCESS;
                }
                CloseKmt(openArgs.hAdapter);
            }
        }
    }

    return STATUS_INVALID_PARAMETER;
}

NTSTATUS WINAPI Ext_D3DKMTGetMultiPlaneOverlayCaps(D3DKMT_GET_MULTIPLANE_OVERLAY_CAPS *Args) {
    if (!Args || IsBadWritePtr(Args, sizeof(*Args))) {
        return STATUS_INVALID_PARAMETER;
    }

    Args->MaxPlanes = 0;
    Args->MaxRGBPlanes = 0;
    Args->MaxYUVPlanes = 0;
    Args->OverlayCaps = 0;
    Args->MaxStretchFactor = 0.0f;
    Args->MaxShrinkFactor = 0.0f;

    return STATUS_NOT_SUPPORTED;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID Reserved) {
    (void)Reserved;
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}
