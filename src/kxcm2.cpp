///////////////////////////////////////////////////////////////////////////////
//
// kxcm2.cpp - Extension DLL over VxKex KxCom.dll for Windows 7 (x64).
//
// Intercepts CoCreateInstance / CoCreateInstanceEx for Windows 8+
// CLSID_DirectManipulationManager and provides a clean COM stub so GPUI /
// DiscordPhoenix initializes its window cleanly on Windows 7.
//
///////////////////////////////////////////////////////////////////////////////

#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000000
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <objbase.h>
#include <directmanipulation.h>
#include "kx_diag.h"

extern "C" {

void *memset(void *dst, int val, size_t n) {
    volatile unsigned char *p = (volatile unsigned char *)dst;
    while (n--) *p++ = (unsigned char)val;
    return dst;
}

void *memcpy(void *dst, const void *src, size_t n) {
    volatile unsigned char *d = (volatile unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) *d++ = *s++;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    while (n--) {
        if (*pa != *pb) return (int)*pa - (int)*pb;
        ++pa; ++pb;
    }
    return 0;
}

void __cxa_pure_virtual() {
    DebugBreak();
}

} // extern "C"

void *operator new(size_t n) noexcept {
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1);
}
void operator delete(void *p) noexcept {
    if (p) HeapFree(GetProcessHeap(), 0, p);
}
void operator delete(void *p, size_t) noexcept {
    if (p) HeapFree(GetProcessHeap(), 0, p);
}

static inline bool GuidEq(REFIID a, REFIID b) {
    return memcmp(&a, &b, sizeof(GUID)) == 0;
}

static const GUID kIID_IUnknown           = {0x00000000,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID kCLSID_DmManager        = {0x54e211b6,0x3650,0x4f75,{0x83,0x34,0xfa,0x35,0x95,0x98,0xe1,0xc5}};
static const GUID kCLSID_DmSharedManager  = {0x99793286,0x77cc,0x4b57,{0x96,0xdb,0x3b,0x35,0x4f,0x6f,0x9f,0xb5}};
static const GUID kIID_DmManager          = {0xfbf5d3b4,0x70c7,0x4163,{0x93,0x22,0x5a,0x6f,0x66,0x0d,0x6f,0xbc}};
static const GUID kIID_DmUpdateManager    = {0xb0ae62fd,0xbe34,0x46e7,{0x9c,0xaa,0xd3,0x61,0xfa,0xcb,0xb9,0xcc}};
static const GUID kIID_DmViewport         = {0x28b85a3d,0x60a0,0x48bd,{0x9b,0xa1,0x5c,0xe8,0xd9,0xea,0x3a,0x6d}};
static const GUID kIID_DmContent          = {0xb89962cb,0x3d89,0x442b,{0xbb,0x58,0x50,0x98,0xfa,0x0f,0x9f,0x16}};
static const GUID kIID_DmPrimaryContent   = {0xc12851e4,0x1698,0x4625,{0xb9,0xb1,0x7c,0xa3,0xec,0x18,0x63,0x0b}};

static void WriteIdentityMatrix(float *m, DWORD count) {
    if (!m || count < 6) return;
    m[0] = 1.0f; m[1] = 0.0f;
    m[2] = 0.0f; m[3] = 1.0f;
    m[4] = 0.0f; m[5] = 0.0f;
}

class DmViewport;

class DmContentCore {
    volatile LONG refCount_;
    DmViewport *vp_;
    RECT rect_;

    class ContentView : public IDirectManipulationContent {
        DmContentCore *c_;
    public:
        ContentView(DmContentCore *c) : c_(c) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void **p) override { return c_->QI(r, p); }
        ULONG STDMETHODCALLTYPE AddRef() override { return c_->AddRef(); }
        ULONG STDMETHODCALLTYPE Release() override { return c_->Release(); }
        HRESULT STDMETHODCALLTYPE GetContentRect(RECT *s) override { if (s) *s = c_->rect_; return S_OK; }
        HRESULT STDMETHODCALLTYPE SetContentRect(const RECT *s) override { if (s) c_->rect_ = *s; return S_OK; }
        HRESULT STDMETHODCALLTYPE GetViewport(REFIID r, void **o) override;
        HRESULT STDMETHODCALLTYPE GetTag(REFIID, void **o, UINT32 *id) override { if (o) *o = nullptr; if (id) *id = 0; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE SetTag(IUnknown *, UINT32) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE GetOutputTransform(float *m, DWORD n) override { WriteIdentityMatrix(m, n); return S_OK; }
        HRESULT STDMETHODCALLTYPE GetContentTransform(float *m, DWORD n) override { WriteIdentityMatrix(m, n); return S_OK; }
        HRESULT STDMETHODCALLTYPE SyncContentTransform(const float *, DWORD) override { return S_OK; }
    };

    class PrimaryView : public IDirectManipulationPrimaryContent {
        DmContentCore *c_;
    public:
        PrimaryView(DmContentCore *c) : c_(c) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void **p) override { return c_->QI(r, p); }
        ULONG STDMETHODCALLTYPE AddRef() override { return c_->AddRef(); }
        ULONG STDMETHODCALLTYPE Release() override { return c_->Release(); }
        HRESULT STDMETHODCALLTYPE SetSnapInterval(DIRECTMANIPULATION_MOTION_TYPES, float, float) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE SetSnapPoints(DIRECTMANIPULATION_MOTION_TYPES, const float *, DWORD) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE SetSnapType(DIRECTMANIPULATION_MOTION_TYPES, DIRECTMANIPULATION_SNAPPOINT_TYPE) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE SetSnapCoordinate(DIRECTMANIPULATION_MOTION_TYPES, DIRECTMANIPULATION_SNAPPOINT_COORDINATE, float) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE SetZoomBoundaries(float, float) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE SetHorizontalAlignment(DIRECTMANIPULATION_HORIZONTALALIGNMENT) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE SetVerticalAlignment(DIRECTMANIPULATION_VERTICALALIGNMENT) override { return S_OK; }
        HRESULT STDMETHODCALLTYPE GetInertiaEndTransform(float *m, DWORD n) override { WriteIdentityMatrix(m, n); return S_OK; }
        HRESULT STDMETHODCALLTYPE GetCenterPoint(float *x, float *y) override { if (x) *x = 0.0f; if (y) *y = 0.0f; return S_OK; }
    };

    ContentView content_;
    PrimaryView primary_;

public:
    DmContentCore(DmViewport *vp) : refCount_(1), vp_(vp), content_(this), primary_(this) {
        memset(&rect_, 0, sizeof(rect_));
    }
    ULONG AddRef() { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG Release() { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }
    HRESULT QI(REFIID riid, void **ppv) {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_DmContent)) {
            *ppv = static_cast<IDirectManipulationContent *>(&content_);
            AddRef(); return S_OK;
        }
        if (GuidEq(riid, kIID_DmPrimaryContent)) {
            *ppv = static_cast<IDirectManipulationPrimaryContent *>(&primary_);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
};

class DmViewport : public IDirectManipulationViewport {
    volatile LONG refCount_;
    RECT rect_;
    volatile LONG nextCookie_;
    DmContentCore *primary_;

public:
    DmViewport() : refCount_(1), nextCookie_(1), primary_(nullptr) {
        memset(&rect_, 0, sizeof(rect_));
        primary_ = new DmContentCore(this);
    }
    ~DmViewport() {
        if (primary_) primary_->Release();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_DmViewport)) {
            *ppv = static_cast<IDirectManipulationViewport *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }

    HRESULT STDMETHODCALLTYPE Enable() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Disable() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetContact(UINT32) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ReleaseContact(UINT32) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ReleaseAllContacts() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetStatus(DIRECTMANIPULATION_STATUS *status) override {
        if (status) *status = DIRECTMANIPULATION_READY;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTag(REFIID, void **o, UINT32 *id) override { if (o) *o = nullptr; if (id) *id = 0; return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetTag(IUnknown *, UINT32) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetViewportRect(RECT *vp) override { if (vp) *vp = rect_; return S_OK; }
    HRESULT STDMETHODCALLTYPE SetViewportRect(const RECT *vp) override { if (vp) rect_ = *vp; return S_OK; }
    HRESULT STDMETHODCALLTYPE ZoomToRect(const float, const float, const float, const float, WINBOOL) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetViewportTransform(const float *, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SyncDisplayTransform(const float *, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetPrimaryContent(REFIID riid, void **object) override {
        return primary_ ? primary_->QI(riid, object) : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE AddContent(IDirectManipulationContent *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE RemoveContent(IDirectManipulationContent *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetViewportOptions(DIRECTMANIPULATION_VIEWPORT_OPTIONS) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE AddConfiguration(DIRECTMANIPULATION_CONFIGURATION) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE RemoveConfiguration(DIRECTMANIPULATION_CONFIGURATION) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ActivateConfiguration(DIRECTMANIPULATION_CONFIGURATION) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetManualGesture(DIRECTMANIPULATION_GESTURE_CONFIGURATION) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetChaining(DIRECTMANIPULATION_MOTION_TYPES) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE AddEventHandler(HWND, IDirectManipulationViewportEventHandler *, DWORD *cookie) override {
        if (cookie) *cookie = (DWORD)InterlockedIncrement(&nextCookie_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE RemoveEventHandler(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetInputMode(DIRECTMANIPULATION_INPUT_MODE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetUpdateMode(DIRECTMANIPULATION_INPUT_MODE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Stop() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Abandon() override { return S_OK; }
};

HRESULT STDMETHODCALLTYPE DmContentCore::ContentView::GetViewport(REFIID r, void **o) {
    return c_->vp_ ? c_->vp_->QueryInterface(r, o) : E_FAIL;
}

class DmUpdateManager : public IDirectManipulationUpdateManager {
    volatile LONG refCount_;
    volatile LONG nextCookie_;
public:
    DmUpdateManager() : refCount_(1), nextCookie_(1) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_DmUpdateManager)) {
            *ppv = static_cast<IDirectManipulationUpdateManager *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE RegisterWaitHandleCallback(HANDLE, IDirectManipulationUpdateHandler *, DWORD *cookie) override {
        if (cookie) *cookie = (DWORD)InterlockedIncrement(&nextCookie_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE UnregisterWaitHandleCallback(DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Update(IDirectManipulationFrameInfoProvider *) override { return S_OK; }
};

class DmManager : public IDirectManipulationManager {
    volatile LONG refCount_;
    DmUpdateManager *updateMgr_;
public:
    DmManager() : refCount_(1), updateMgr_(new DmUpdateManager()) {}
    ~DmManager() { if (updateMgr_) updateMgr_->Release(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_DmManager)) {
            *ppv = static_cast<IDirectManipulationManager *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }

    HRESULT STDMETHODCALLTYPE Activate(HWND) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE Deactivate(HWND) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE RegisterHitTestTarget(HWND, HWND, DIRECTMANIPULATION_HITTEST_TYPE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ProcessInput(const MSG *, WINBOOL *handled) override {
        if (handled) *handled = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetUpdateManager(REFIID riid, void **obj) override {
        return updateMgr_ ? updateMgr_->QueryInterface(riid, obj) : E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE CreateViewport(IDirectManipulationFrameInfoProvider *, HWND, REFIID riid, void **obj) override {
        if (!obj) return E_POINTER;
        DmViewport *vp = new DmViewport();
        if (!vp) { *obj = nullptr; return E_OUTOFMEMORY; }
        HRESULT hr = vp->QueryInterface(riid, obj);
        vp->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateContent(IDirectManipulationFrameInfoProvider *, REFCLSID, REFIID riid, void **obj) override {
        if (!obj) return E_POINTER;
        DmContentCore *c = new DmContentCore(nullptr);
        if (!c) { *obj = nullptr; return E_OUTOFMEMORY; }
        HRESULT hr = c->QI(riid, obj);
        c->Release();
        return hr;
    }
};

typedef HRESULT (WINAPI *PFN_CoCreateInstance)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
typedef HRESULT (WINAPI *PFN_CoCreateInstanceEx)(REFCLSID, IUnknown *, DWORD, COSERVERINFO *, DWORD, MULTI_QI *);
typedef HRESULT (WINAPI *PFN_RoGetActivationFactory)(PVOID, REFIID, void **);
typedef HRESULT (WINAPI *PFN_RoActivateInstance)(PVOID, void **);
typedef PCWSTR  (WINAPI *PFN_WindowsGetStringRawBuffer)(PVOID, UINT32 *);

static HMODULE GetKxCom() {
    static HMODULE h = nullptr;
    if (!h) h = LoadLibraryW(L"KxCom.dll");
    return h;
}

static PCWSTR SafeHStringBuf(PVOID hstr) {
    if (!hstr) return L"(null)";
    static PFN_WindowsGetStringRawBuffer pRaw = nullptr;
    if (!pRaw) {
        HMODULE h = GetKxCom();
        if (h) pRaw = (PFN_WindowsGetStringRawBuffer)(void *)GetProcAddress(h, "WindowsGetStringRawBuffer");
    }
    if (!pRaw) return L"(hstring)";
    UINT32 len = 0;
    PCWSTR s = pRaw(hstr, &len);
    return s ? s : L"(empty)";
}

extern "C" {

HRESULT WINAPI Ext_CoCreateInstance(REFCLSID rclsid, LPUNKNOWN pUnkOuter, DWORD dwClsContext, REFIID riid, LPVOID *ppv) {
    if (GuidEq(rclsid, kCLSID_DmManager) || GuidEq(rclsid, kCLSID_DmSharedManager)) {
        if (!ppv) return E_POINTER;
        DmManager *mgr = new DmManager();
        if (!mgr) { *ppv = nullptr; return E_OUTOFMEMORY; }
        HRESULT hr = mgr->QueryInterface(riid, ppv);
        mgr->Release();
        if (FAILED(hr) && KxDiagEnabled()) {
            KxDiagBuf b; KxDiagInit(&b, "kxcm2");
            KxDiagAscii(&b, "DmManager QI failed IID="); KxDiagGuid(&b, &riid);
            KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
            KxDiagEmit(&b);
        }
        return hr;
    }
    static PFN_CoCreateInstance pOrig = nullptr;
    if (!pOrig) {
        HMODULE h = GetKxCom();
        if (h) pOrig = (PFN_CoCreateInstance)(void *)GetProcAddress(h, "CoCreateInstance");
    }
    HRESULT hr = pOrig ? pOrig(rclsid, pUnkOuter, dwClsContext, riid, ppv) : E_FAIL;
    if ((hr == REGDB_E_CLASSNOTREG || hr == E_NOINTERFACE || hr == CO_E_CLASSSTRING) && KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxcm2");
        KxDiagAscii(&b, "CoCreateInstance FAILED CLSID="); KxDiagGuid(&b, &rclsid);
        KxDiagAscii(&b, " IID="); KxDiagGuid(&b, &riid);
        KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
        KxDiagEmit(&b);
    }
    return hr;
}

HRESULT WINAPI Ext_CoCreateInstanceEx(REFCLSID rclsid, IUnknown *pUnkOuter, DWORD dwClsCtx,
    COSERVERINFO *pServerInfo, DWORD dwCount, MULTI_QI *pResults) {
    if (GuidEq(rclsid, kCLSID_DmManager) || GuidEq(rclsid, kCLSID_DmSharedManager)) {
        if (!pResults || dwCount == 0) return E_INVALIDARG;
        DmManager *mgr = new DmManager();
        if (!mgr) return E_OUTOFMEMORY;
        DWORD ok = 0;
        for (DWORD i = 0; i < dwCount; ++i) {
            pResults[i].pItf = nullptr;
            pResults[i].hr = mgr->QueryInterface(*pResults[i].pIID, (void **)&pResults[i].pItf);
            if (SUCCEEDED(pResults[i].hr)) ++ok;
        }
        mgr->Release();
        return (ok == dwCount) ? S_OK : (ok > 0 ? CO_S_NOTALLINTERFACES : E_NOINTERFACE);
    }
    static PFN_CoCreateInstanceEx pOrig = nullptr;
    if (!pOrig) {
        HMODULE h = GetKxCom();
        if (h) pOrig = (PFN_CoCreateInstanceEx)(void *)GetProcAddress(h, "CoCreateInstanceEx");
    }
    HRESULT hr = pOrig ? pOrig(rclsid, pUnkOuter, dwClsCtx, pServerInfo, dwCount, pResults) : E_FAIL;
    if ((hr == REGDB_E_CLASSNOTREG || hr == E_NOINTERFACE || hr == CO_E_CLASSSTRING) && KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxcm2");
        KxDiagAscii(&b, "CoCreateInstanceEx FAILED CLSID="); KxDiagGuid(&b, &rclsid);
        if (pResults && dwCount > 0 && pResults[0].pIID) {
            KxDiagAscii(&b, " IID="); KxDiagGuid(&b, pResults[0].pIID);
        }
        KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
        KxDiagEmit(&b);
    }
    return hr;
}

HRESULT WINAPI Ext_RoGetActivationFactory(PVOID activatableClassId, REFIID iid, void **factory) {
    static PFN_RoGetActivationFactory pOrig = nullptr;
    if (!pOrig) {
        HMODULE h = GetKxCom();
        if (h) pOrig = (PFN_RoGetActivationFactory)(void *)GetProcAddress(h, "RoGetActivationFactory");
    }
    HRESULT hr = pOrig ? pOrig(activatableClassId, iid, factory) : E_NOTIMPL;
    if (FAILED(hr) && KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxcm2");
        KxDiagAscii(&b, "RoGetActivationFactory FAILED class=");
        KxDiagWide(&b, (const KX_WCHAR *)SafeHStringBuf(activatableClassId), 160);
        KxDiagAscii(&b, " IID="); KxDiagGuid(&b, &iid);
        KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
        KxDiagEmit(&b);
    }
    return hr;
}

HRESULT WINAPI Ext_RoActivateInstance(PVOID activatableClassId, void **instance) {
    static PFN_RoActivateInstance pOrig = nullptr;
    if (!pOrig) {
        HMODULE h = GetKxCom();
        if (h) pOrig = (PFN_RoActivateInstance)(void *)GetProcAddress(h, "RoActivateInstance");
    }
    HRESULT hr = pOrig ? pOrig(activatableClassId, instance) : E_NOTIMPL;
    if (FAILED(hr) && KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxcm2");
        KxDiagAscii(&b, "RoActivateInstance FAILED class=");
        KxDiagWide(&b, (const KX_WCHAR *)SafeHStringBuf(activatableClassId), 160);
        KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
        KxDiagEmit(&b);
    }
    return hr;
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID) {
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}

} // extern "C"
