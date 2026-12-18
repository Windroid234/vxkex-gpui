///////////////////////////////////////////////////////////////////////////////
//
// kxcm2.cpp - Extension DLL over VxKex KxCom.dll for Windows 7 (x64).
//
// Intercepts CoCreateInstance / CoCreateInstanceEx for Windows 8+
// CLSID_DirectManipulationManager and wraps CLSID_MMDeviceEnumerator to
// provide WASAPI IAudioClient2/3 over Windows 7's native IAudioClient so
// Rust / GPUI applications initialize cleanly on Windows 7.
//
///////////////////////////////////////////////////////////////////////////////

#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000000
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <objbase.h>
#include <directmanipulation.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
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

// WASAPI / MMDevice GUIDs (Windows 7 lacks IAudioClient2 / IAudioClient3)
static const GUID kCLSID_MMDeviceEnum     = {0xbcde0395,0xe52f,0x467c,{0x8e,0x3d,0xc4,0x57,0x92,0x91,0x69,0x2e}};
static const GUID kIID_IMMDeviceEnum      = {0xa95664d2,0x9614,0x4f35,{0xa7,0x46,0xde,0x8d,0xb6,0x36,0x17,0xe6}};
static const GUID kIID_IMMDeviceColl      = {0x0bd7a1be,0x7a1a,0x44db,{0x83,0x97,0xcc,0x53,0x92,0x38,0x7b,0x5e}};
static const GUID kIID_IMMDevice          = {0xd666063f,0x1587,0x4e43,{0x81,0xf1,0xb9,0x48,0xe8,0x07,0x36,0x3f}};
static const GUID kIID_IAudioClient       = {0x1cb9ad4c,0xdbfa,0x4c32,{0xb1,0x78,0xc2,0xf5,0x68,0xa7,0x03,0xb2}};
static const GUID kIID_IAudioClient2      = {0x726778cd,0xf60a,0x4eda,{0x82,0xde,0xe4,0x76,0x10,0xcd,0x78,0xaa}};
static const GUID kIID_IAudioClient3      = {0x7ed4ee07,0x8e67,0x4cd4,{0x8c,0x1a,0x2b,0x7a,0x59,0x87,0xad,0x42}};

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

///////////////////////////////////////////////////////////////////////////////
// WASAPI IAudioClient2 / IAudioClient3 Wrapper over Windows 7 IAudioClient
///////////////////////////////////////////////////////////////////////////////

class KxAudioClient3 : public IAudioClient3 {
    volatile LONG refCount_;
    IAudioClient *inner_;
    AudioClientProperties props_;

    static UINT32 PeriodToFrames(REFERENCE_TIME hns, DWORD sampleRate) {
        if (hns <= 0 || sampleRate == 0) return 480;
        ULONGLONG num = (ULONGLONG)hns * (ULONGLONG)sampleRate + 5000000ULL;
        UINT32 frames = (UINT32)(num / 10000000ULL);
        return frames ? frames : 1;
    }

public:
    KxAudioClient3(IAudioClient *inner) : refCount_(1), inner_(inner) {
        inner_->AddRef();
        memset(&props_, 0, sizeof(props_));
        props_.cbSize = sizeof(props_);
    }
    ~KxAudioClient3() {
        if (inner_) inner_->Release();
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IAudioClient) ||
            GuidEq(riid, kIID_IAudioClient2) || GuidEq(riid, kIID_IAudioClient3)) {
            *ppv = static_cast<IAudioClient3 *>(this);
            AddRef();
            return S_OK;
        }
        return inner_->QueryInterface(riid, ppv);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&refCount_);
        if (r == 0) delete this;
        return r;
    }

    // IAudioClient
    HRESULT STDMETHODCALLTYPE Initialize(
        AUDCLNT_SHAREMODE ShareMode,
        DWORD StreamFlags,
        REFERENCE_TIME hnsBufferDuration,
        REFERENCE_TIME hnsPeriodicity,
        const WAVEFORMATEX *pFormat,
        LPCGUID AudioSessionGuid) override
    {
        HRESULT hr = inner_->Initialize(ShareMode, StreamFlags, hnsBufferDuration, hnsPeriodicity, pFormat, AudioSessionGuid);
        // On Windows 7, newer Win10 stream flags (e.g. AUTOCONVERTPCM 0x80000000 /
        // SRC_DEFAULT_QUALITY 0x08000000) may be rejected with E_INVALIDARG; retry cleanly without them.
        if (hr == E_INVALIDARG && (StreamFlags & 0x88000000UL) != 0) {
            DWORD stripped = StreamFlags & ~0x88000000UL;
            if (KxDiagEnabled()) {
                KxDiagBuf b; KxDiagInit(&b, "kxcm2");
                KxDiagAscii(&b, "IAudioClient::Initialize retrying without Win10 flags ");
                KxDiagHex32(&b, StreamFlags); KxDiagAscii(&b, " -> "); KxDiagHex32(&b, stripped);
                KxDiagEmit(&b);
            }
            hr = inner_->Initialize(ShareMode, stripped, hnsBufferDuration, hnsPeriodicity, pFormat, AudioSessionGuid);
        }
        if (FAILED(hr) && KxDiagEnabled()) {
            KxDiagBuf b; KxDiagInit(&b, "kxcm2");
            KxDiagAscii(&b, "IAudioClient::Initialize FAILED flags="); KxDiagHex32(&b, StreamFlags);
            KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
            KxDiagEmit(&b);
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetBufferSize(UINT32 *pNumBufferFrames) override { return inner_->GetBufferSize(pNumBufferFrames); }
    HRESULT STDMETHODCALLTYPE GetStreamLatency(REFERENCE_TIME *phnsLatency) override { return inner_->GetStreamLatency(phnsLatency); }
    HRESULT STDMETHODCALLTYPE GetCurrentPadding(UINT32 *pNumPaddingFrames) override { return inner_->GetCurrentPadding(pNumPaddingFrames); }
    HRESULT STDMETHODCALLTYPE IsFormatSupported(AUDCLNT_SHAREMODE ShareMode, const WAVEFORMATEX *pFormat, WAVEFORMATEX **ppClosestMatch) override {
        return inner_->IsFormatSupported(ShareMode, pFormat, ppClosestMatch);
    }
    HRESULT STDMETHODCALLTYPE GetMixFormat(WAVEFORMATEX **ppDeviceFormat) override { return inner_->GetMixFormat(ppDeviceFormat); }
    HRESULT STDMETHODCALLTYPE GetDevicePeriod(REFERENCE_TIME *phnsDefaultDevicePeriod, REFERENCE_TIME *phnsMinimumDevicePeriod) override {
        return inner_->GetDevicePeriod(phnsDefaultDevicePeriod, phnsMinimumDevicePeriod);
    }
    HRESULT STDMETHODCALLTYPE Start() override { return inner_->Start(); }
    HRESULT STDMETHODCALLTYPE Stop() override { return inner_->Stop(); }
    HRESULT STDMETHODCALLTYPE Reset() override { return inner_->Reset(); }
    HRESULT STDMETHODCALLTYPE SetEventHandle(HANDLE eventHandle) override { return inner_->SetEventHandle(eventHandle); }
    HRESULT STDMETHODCALLTYPE GetService(REFIID riid, void **ppv) override { return inner_->GetService(riid, ppv); }

    // IAudioClient2
    HRESULT STDMETHODCALLTYPE IsOffloadCapable(AUDIO_STREAM_CATEGORY, BOOL *pbOffloadCapable) override {
        if (!pbOffloadCapable) return E_POINTER;
        *pbOffloadCapable = FALSE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetClientProperties(const AudioClientProperties *pProperties) override {
        if (!pProperties) return E_POINTER;
        if (pProperties->cbSize < 12) return E_INVALIDARG;
        size_t copySz = (pProperties->cbSize < sizeof(props_)) ? pProperties->cbSize : sizeof(props_);
        memcpy(&props_, pProperties, copySz);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBufferSizeLimits(
        const WAVEFORMATEX *pFormat,
        BOOL,
        REFERENCE_TIME *phnsMinBufferDuration,
        REFERENCE_TIME *phnsMaxBufferDuration) override
    {
        if (!pFormat || !phnsMinBufferDuration || !phnsMaxBufferDuration) return E_POINTER;
        REFERENCE_TIME defP = 100000, minP = 30000;
        inner_->GetDevicePeriod(&defP, &minP);
        if (minP <= 0) minP = 30000;
        if (defP <= 0) defP = 100000;
        *phnsMinBufferDuration = minP;
        *phnsMaxBufferDuration = defP * 20;
        return S_OK;
    }

    // IAudioClient3
    HRESULT STDMETHODCALLTYPE GetSharedModeEnginePeriod(
        const WAVEFORMATEX *pFormat,
        UINT32 *pDefaultPeriodInFrames,
        UINT32 *pFundamentalPeriodInFrames,
        UINT32 *pMinPeriodInFrames,
        UINT32 *pMaxPeriodInFrames) override
    {
        if (!pFormat || !pDefaultPeriodInFrames || !pFundamentalPeriodInFrames ||
            !pMinPeriodInFrames || !pMaxPeriodInFrames) return E_POINTER;
        REFERENCE_TIME defP = 100000, minP = 100000;
        inner_->GetDevicePeriod(&defP, &minP);
        UINT32 defF = PeriodToFrames(defP, pFormat->nSamplesPerSec);
        UINT32 minF = PeriodToFrames(minP, pFormat->nSamplesPerSec);
        if (minF > defF) minF = defF;
        *pDefaultPeriodInFrames     = defF;
        *pFundamentalPeriodInFrames = 1;
        *pMinPeriodInFrames         = minF;
        *pMaxPeriodInFrames         = defF * 4;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCurrentSharedModeEnginePeriod(
        WAVEFORMATEX **ppFormat,
        UINT32 *pCurrentPeriodInFrames) override
    {
        if (!ppFormat || !pCurrentPeriodInFrames) return E_POINTER;
        HRESULT hr = inner_->GetMixFormat(ppFormat);
        if (FAILED(hr) || !*ppFormat) return hr;
        REFERENCE_TIME defP = 100000, minP = 100000;
        inner_->GetDevicePeriod(&defP, &minP);
        *pCurrentPeriodInFrames = PeriodToFrames(defP, (*ppFormat)->nSamplesPerSec);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE InitializeSharedAudioStream(
        DWORD StreamFlags,
        UINT32 PeriodInFrames,
        const WAVEFORMATEX *pFormat,
        LPCGUID AudioSessionGuid) override
    {
        if (!pFormat) return E_POINTER;
        REFERENCE_TIME hns = 0;
        if (PeriodInFrames > 0 && pFormat->nSamplesPerSec > 0) {
            hns = (REFERENCE_TIME)(((ULONGLONG)PeriodInFrames * 10000000ULL) / pFormat->nSamplesPerSec);
        }
        return this->Initialize(AUDCLNT_SHAREMODE_SHARED, StreamFlags, hns, 0, pFormat, AudioSessionGuid);
    }
};

class KxMMDevice : public IMMDevice {
    volatile LONG refCount_;
    IMMDevice *inner_;
public:
    KxMMDevice(IMMDevice *inner) : refCount_(1), inner_(inner) { inner_->AddRef(); }
    ~KxMMDevice() { if (inner_) inner_->Release(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IMMDevice)) {
            *ppv = static_cast<IMMDevice *>(this);
            AddRef();
            return S_OK;
        }
        return inner_->QueryInterface(riid, ppv);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&refCount_);
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE Activate(REFIID iid, DWORD dwClsCtx, PROPVARIANT *pActivationParams, void **ppInterface) override {
        if (!ppInterface) return E_POINTER;
        if (GuidEq(iid, kIID_IAudioClient2) || GuidEq(iid, kIID_IAudioClient3)) {
            HRESULT hr = inner_->Activate(iid, dwClsCtx, pActivationParams, ppInterface);
            if (SUCCEEDED(hr) && *ppInterface) return hr;
            IAudioClient *ac = nullptr;
            hr = inner_->Activate(kIID_IAudioClient, dwClsCtx, pActivationParams, (void **)&ac);
            if (FAILED(hr) || !ac) {
                *ppInterface = nullptr;
                return hr;
            }
            KxAudioClient3 *wrapped = new KxAudioClient3(ac);
            ac->Release();
            if (!wrapped) { *ppInterface = nullptr; return E_OUTOFMEMORY; }
            *ppInterface = static_cast<IAudioClient3 *>(wrapped);
            return S_OK;
        }
        return inner_->Activate(iid, dwClsCtx, pActivationParams, ppInterface);
    }
    HRESULT STDMETHODCALLTYPE OpenPropertyStore(DWORD stgmAccess, IPropertyStore **ppProperties) override {
        return inner_->OpenPropertyStore(stgmAccess, ppProperties);
    }
    HRESULT STDMETHODCALLTYPE GetId(LPWSTR *ppstrId) override { return inner_->GetId(ppstrId); }
    HRESULT STDMETHODCALLTYPE GetState(DWORD *pdwState) override { return inner_->GetState(pdwState); }
};

class KxMMDeviceCollection : public IMMDeviceCollection {
    volatile LONG refCount_;
    IMMDeviceCollection *inner_;
public:
    KxMMDeviceCollection(IMMDeviceCollection *inner) : refCount_(1), inner_(inner) { inner_->AddRef(); }
    ~KxMMDeviceCollection() { if (inner_) inner_->Release(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IMMDeviceColl)) {
            *ppv = static_cast<IMMDeviceCollection *>(this);
            AddRef();
            return S_OK;
        }
        return inner_->QueryInterface(riid, ppv);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&refCount_);
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE GetCount(UINT *pcDevices) override { return inner_->GetCount(pcDevices); }
    HRESULT STDMETHODCALLTYPE Item(UINT nDevice, IMMDevice **ppDevice) override {
        if (!ppDevice) return E_POINTER;
        IMMDevice *raw = nullptr;
        HRESULT hr = inner_->Item(nDevice, &raw);
        if (FAILED(hr) || !raw) { *ppDevice = nullptr; return hr; }
        KxMMDevice *wrapped = new KxMMDevice(raw);
        raw->Release();
        if (!wrapped) { *ppDevice = nullptr; return E_OUTOFMEMORY; }
        *ppDevice = wrapped;
        return S_OK;
    }
};

class KxMMDeviceEnumerator : public IMMDeviceEnumerator {
    volatile LONG refCount_;
    IMMDeviceEnumerator *inner_;
public:
    KxMMDeviceEnumerator(IMMDeviceEnumerator *inner) : refCount_(1), inner_(inner) { inner_->AddRef(); }
    ~KxMMDeviceEnumerator() { if (inner_) inner_->Release(); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IMMDeviceEnum)) {
            *ppv = static_cast<IMMDeviceEnumerator *>(this);
            AddRef();
            return S_OK;
        }
        return inner_->QueryInterface(riid, ppv);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&refCount_);
        if (r == 0) delete this;
        return r;
    }

    HRESULT STDMETHODCALLTYPE EnumAudioEndpoints(EDataFlow dataFlow, DWORD dwStateMask, IMMDeviceCollection **ppDevices) override {
        if (!ppDevices) return E_POINTER;
        IMMDeviceCollection *raw = nullptr;
        HRESULT hr = inner_->EnumAudioEndpoints(dataFlow, dwStateMask, &raw);
        if (FAILED(hr) || !raw) { *ppDevices = nullptr; return hr; }
        KxMMDeviceCollection *wrapped = new KxMMDeviceCollection(raw);
        raw->Release();
        if (!wrapped) { *ppDevices = nullptr; return E_OUTOFMEMORY; }
        *ppDevices = wrapped;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDefaultAudioEndpoint(EDataFlow dataFlow, ERole role, IMMDevice **ppEndpoint) override {
        if (!ppEndpoint) return E_POINTER;
        IMMDevice *raw = nullptr;
        HRESULT hr = inner_->GetDefaultAudioEndpoint(dataFlow, role, &raw);
        if (FAILED(hr) || !raw) { *ppEndpoint = nullptr; return hr; }
        KxMMDevice *wrapped = new KxMMDevice(raw);
        raw->Release();
        if (!wrapped) { *ppEndpoint = nullptr; return E_OUTOFMEMORY; }
        *ppEndpoint = wrapped;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetDevice(LPCWSTR pwstrId, IMMDevice **ppDevice) override {
        if (!ppDevice) return E_POINTER;
        IMMDevice *raw = nullptr;
        HRESULT hr = inner_->GetDevice(pwstrId, &raw);
        if (FAILED(hr) || !raw) { *ppDevice = nullptr; return hr; }
        KxMMDevice *wrapped = new KxMMDevice(raw);
        raw->Release();
        if (!wrapped) { *ppDevice = nullptr; return E_OUTOFMEMORY; }
        *ppDevice = wrapped;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE RegisterEndpointNotificationCallback(IMMNotificationClient *pClient) override {
        return inner_->RegisterEndpointNotificationCallback(pClient);
    }
    HRESULT STDMETHODCALLTYPE UnregisterEndpointNotificationCallback(IMMNotificationClient *pClient) override {
        return inner_->UnregisterEndpointNotificationCallback(pClient);
    }
};

typedef HRESULT (WINAPI *PFN_CoCreateInstance)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID *);
typedef HRESULT (WINAPI *PFN_CoCreateInstanceEx)(REFCLSID, IUnknown *, DWORD, COSERVERINFO *, DWORD, MULTI_QI *);
typedef HRESULT (WINAPI *PFN_CoGetClassObject)(REFCLSID, DWORD, LPVOID, REFIID, LPVOID *);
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
    if (SUCCEEDED(hr) && ppv && *ppv && GuidEq(rclsid, kCLSID_MMDeviceEnum) &&
        (GuidEq(riid, kIID_IMMDeviceEnum) || GuidEq(riid, kIID_IUnknown))) {
        IMMDeviceEnumerator *raw = nullptr;
        if (SUCCEEDED(((IUnknown *)(*ppv))->QueryInterface(kIID_IMMDeviceEnum, (void **)&raw)) && raw) {
            KxMMDeviceEnumerator *wrapped = new KxMMDeviceEnumerator(raw);
            raw->Release();
            if (wrapped) {
                ((IUnknown *)(*ppv))->Release();
                *ppv = static_cast<IMMDeviceEnumerator *>(wrapped);
            }
        }
    }
    if ((hr == REGDB_E_CLASSNOTREG || hr == CLASS_E_CLASSNOTAVAILABLE || hr == E_NOINTERFACE || hr == CO_E_CLASSSTRING) && KxDiagEnabled()) {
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
    if (SUCCEEDED(hr) && pResults && GuidEq(rclsid, kCLSID_MMDeviceEnum)) {
        for (DWORD i = 0; i < dwCount; ++i) {
            if (SUCCEEDED(pResults[i].hr) && pResults[i].pItf && pResults[i].pIID &&
                (GuidEq(*pResults[i].pIID, kIID_IMMDeviceEnum) || GuidEq(*pResults[i].pIID, kIID_IUnknown))) {
                IMMDeviceEnumerator *raw = nullptr;
                if (SUCCEEDED(pResults[i].pItf->QueryInterface(kIID_IMMDeviceEnum, (void **)&raw)) && raw) {
                    KxMMDeviceEnumerator *wrapped = new KxMMDeviceEnumerator(raw);
                    raw->Release();
                    if (wrapped) {
                        pResults[i].pItf->Release();
                        pResults[i].pItf = static_cast<IMMDeviceEnumerator *>(wrapped);
                    }
                }
            }
        }
    }
    if ((hr == REGDB_E_CLASSNOTREG || hr == CLASS_E_CLASSNOTAVAILABLE || hr == E_NOINTERFACE || hr == CO_E_CLASSSTRING) && KxDiagEnabled()) {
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

HRESULT WINAPI Ext_CoGetClassObject(REFCLSID rclsid, DWORD dwClsContext, LPVOID pvReserved, REFIID riid, LPVOID *ppv) {
    static PFN_CoGetClassObject pOrig = nullptr;
    if (!pOrig) {
        HMODULE h = GetKxCom();
        if (h) pOrig = (PFN_CoGetClassObject)(void *)GetProcAddress(h, "CoGetClassObject");
    }
    HRESULT hr = pOrig ? pOrig(rclsid, dwClsContext, pvReserved, riid, ppv) : E_FAIL;
    if ((hr == REGDB_E_CLASSNOTREG || hr == CLASS_E_CLASSNOTAVAILABLE || hr == E_NOINTERFACE) && KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxcm2");
        KxDiagAscii(&b, "CoGetClassObject FAILED CLSID="); KxDiagGuid(&b, &rclsid);
        KxDiagAscii(&b, " IID="); KxDiagGuid(&b, &riid);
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
