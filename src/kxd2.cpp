///////////////////////////////////////////////////////////////////////////////
//
// kxd2.cpp - Extension DLL over VxKex KxDx.dll for Windows 7 (x64).
//
// Bridges DirectComposition + IDXGIFactory2::CreateSwapChainForComposition
// onto native hardware Direct3D 11 CreateSwapChainForHwnd (100% GPU rendering
// via on-GPU VRAM-to-VRAM CopyResource + hardware IDXGISwapChain::Present).
//
///////////////////////////////////////////////////////////////////////////////

#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000000
#define WIN32_LEAN_AND_MEAN
#define INITGUID

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include "kx_diag.h"

// Minimal freestanding runtime helpers (no libstdc++ / no CRT DLLs).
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

// Explicit IID definitions so we don't need dxguid.lib
static const GUID kIID_IUnknown               = {0x00000000,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
static const GUID kIID_IDXGIObject            = {0xaec222ba,0x1d3b,0x4128,{0x8a,0x22,0x9f,0x35,0x27,0x25,0x74,0x79}};
static const GUID kIID_IDXGIDeviceSubObject   = {0x3d3e0379,0xf9de,0x4d58,{0xbb,0x6c,0x18,0xd6,0x29,0x92,0xf1,0xa6}};
static const GUID kIID_IDXGIFactory           = {0x7b7166ec,0x21c7,0x44ae,{0xb2,0x1a,0xc9,0xae,0x32,0x1a,0xe3,0x69}};
static const GUID kIID_IDXGIFactory1          = {0x770aae78,0xf26f,0x4dba,{0xa8,0x29,0x25,0x3c,0x83,0xd1,0xb3,0x87}};
static const GUID kIID_IDXGIFactory2          = {0x50c83a1c,0xe072,0x4c48,{0x87,0xb0,0x36,0x30,0xfa,0x36,0xa6,0xd0}};
static const GUID kIID_IDXGIFactory3          = {0x25483823,0xcd46,0x4c7d,{0x86,0xca,0x47,0xaa,0x95,0xb8,0x37,0xbd}};
static const GUID kIID_IDXGIFactory4          = {0x1bc6ea02,0xef36,0x464f,{0xbf,0x0c,0x21,0xca,0x39,0xe5,0x16,0x8a}};
static const GUID kIID_IDXGIFactory5          = {0x7632e1f5,0xee65,0x4dca,{0x87,0xfd,0x84,0xcd,0x75,0xf8,0x83,0x8d}};
static const GUID kIID_IDXGIFactory6          = {0xc1b6694f,0xff09,0x44a9,{0xb0,0x3c,0x77,0x90,0x0a,0x0a,0x1d,0x17}};
static const GUID kIID_IDXGIFactory7          = {0xa4966eed,0x76db,0x44da,{0x84,0xc1,0xee,0x9a,0x7a,0xfb,0x20,0xa8}};
static const GUID kIID_IDXGISwapChain         = {0x310d36a0,0xd2e7,0x4c0a,{0xaa,0x04,0x6a,0x9d,0x23,0xb8,0x88,0x6a}};
static const GUID kIID_IDXGISwapChain1        = {0x790a45f7,0x0d42,0x4876,{0x98,0x3a,0x0a,0x55,0xcf,0xe6,0xf4,0xaa}};
static const GUID kIID_IDXGISwapChain2        = {0xa8be2ac4,0x199f,0x4946,{0xb3,0x31,0x79,0x59,0x9f,0xb9,0x8d,0xe7}};
static const GUID kIID_IDXGISwapChain3        = {0x94d99bdb,0xf1f8,0x4ab0,{0xb2,0x36,0x7d,0xa0,0x17,0x0e,0xda,0xb1}};
static const GUID kIID_ID3D11Device           = {0xdb6f6ddb,0xac77,0x4e88,{0x82,0x53,0x81,0x9d,0xf9,0xbb,0xf1,0x40}};
static const GUID kIID_ID3D11Texture2D        = {0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
static const GUID kIID_IDCompositionDevice    = {0xc37ea93a,0xe7aa,0x450d,{0xb1,0x6f,0x97,0x46,0xcb,0x04,0x07,0xf3}};
static const GUID kIID_IDCompositionDevice2   = {0x75f6468d,0x1b8e,0x447c,{0x9b,0xc6,0x75,0xfe,0xa8,0x0b,0x5b,0x25}};
static const GUID kIID_IDCompositionDesktop   = {0x5f4633fe,0x1e08,0x4cb8,{0x8c,0x75,0xce,0x24,0x33,0x3f,0x56,0x02}};
static const GUID kIID_IDCompositionDevice3   = {0x0987cb06,0xf916,0x48bf,{0x8d,0x35,0xce,0x76,0x41,0x78,0x1b,0xd9}};
static const GUID kIID_IDCompositionTarget    = {0xeacdd04c,0x117e,0x4e17,{0x88,0xf4,0xd1,0xb1,0x2b,0x0e,0x3d,0x89}};
static const GUID kIID_IDCompositionVisual    = {0x4d93059d,0x097b,0x4651,{0x9a,0x60,0xf0,0xf2,0x51,0x16,0xe2,0xf3}};
static const GUID kIID_IDCompositionVisual2   = {0xe8de1639,0x4331,0x4b26,{0xbc,0x5f,0x6a,0x32,0x1d,0x34,0x7a,0x85}};
static const GUID kIID_IDCompositionTransform = {0xfd55faa7,0x37e0,0x4c20,{0x95,0xd2,0x9b,0xe4,0x5b,0xc3,0x3f,0x55}};
static const GUID kIID_IDCompositionClip      = {0x64ac3703,0x9d3f,0x45ec,{0xa1,0x09,0x7c,0xac,0x0e,0x7a,0x13,0xa7}};
static const GUID kIID_IDCompositionRectClip  = {0x9842ad7d,0xd9cf,0x4908,{0xae,0xd7,0x48,0xb5,0x1d,0xa5,0xe7,0xc2}};
static const GUID kIID_IDCompositionMatrixTr  = {0x16cdff07,0xc503,0x419c,{0x83,0xf2,0x09,0x65,0xc7,0xaf,0x1f,0xa6}};
static const GUID kIID_IDCompositionScaleTr   = {0x71fde914,0x40ef,0x45ef,{0xbd,0x51,0x68,0xb0,0x37,0xc3,0x39,0xf9}};
static const GUID kIID_IDCompositionTransTr   = {0x06791122,0xc6f0,0x417d,{0x83,0x23,0x26,0x9e,0x87,0xf5,0x95,0x40}};

// Internal private IIDs to recognize our own objects cleanly
static const GUID kIID_Kxd2CompSwapChain      = {0x9a3e71c2,0x4b11,0x4f0a,{0x8e,0x19,0x55,0xaa,0xbb,0xcc,0xdd,0x01}};
static const GUID kIID_Kxd2DCompVisual        = {0x9a3e71c2,0x4b11,0x4f0a,{0x8e,0x19,0x55,0xaa,0xbb,0xcc,0xdd,0x02}};

///////////////////////////////////////////////////////////////////////////////
// Kxd2CompSwapChain: hardware D3D11 composition swapchain bridged to HWND
///////////////////////////////////////////////////////////////////////////////

class Kxd2CompSwapChain : public IDXGISwapChain3 {
    volatile LONG refCount_;
    CRITICAL_SECTION cs_;
    ID3D11Device *d3dDev_;
    ID3D11DeviceContext *d3dCtx_;
    IDXGIFactory2 *factory_;
    ID3D11Texture2D *backBuf_;
    IDXGISwapChain1 *realSc_;
    HWND hwnd_;
    DXGI_SWAP_CHAIN_DESC1 desc_;
    UINT realW_;
    UINT realH_;
    DXGI_FORMAT realFmt_;
    UINT maxLatency_;
    UINT srcW_;
    UINT srcH_;
    DXGI_MATRIX_3X2_F matrix_;
    DXGI_RGBA bgColor_;
    DXGI_MODE_ROTATION rotation_;
    HANDLE waitEvent_;
    UINT presentCount_;
    BOOL hasPresented_;

    HRESULT CreateBackBufferLocked() {
        if (backBuf_) {
            backBuf_->Release();
            backBuf_ = nullptr;
        }
        D3D11_TEXTURE2D_DESC td;
        memset(&td, 0, sizeof(td));
        td.Width = desc_.Width ? desc_.Width : 1;
        td.Height = desc_.Height ? desc_.Height : 1;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = desc_.Format ? desc_.Format : DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.SampleDesc.Quality = 0;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        td.CPUAccessFlags = 0;
        td.MiscFlags = 0;
        return d3dDev_->CreateTexture2D(&td, nullptr, &backBuf_);
    }

    bool EnsureRealSwapChainLocked() {
        if (!hwnd_ || !IsWindow(hwnd_)) return false;

        UINT w = desc_.Width;
        UINT h = desc_.Height;
        if (w == 0 || h == 0) {
            RECT rc;
            if (GetClientRect(hwnd_, &rc)) {
                w = (rc.right > rc.left) ? (UINT)(rc.right - rc.left) : 1;
                h = (rc.bottom > rc.top) ? (UINT)(rc.bottom - rc.top) : 1;
            } else {
                w = 1; h = 1;
            }
        }

        if (realSc_) {
            if (realW_ == w && realH_ == h && realFmt_ == desc_.Format) {
                return true;
            }
            HRESULT hr = realSc_->ResizeBuffers(0, w, h, realFmt_, 0);
            if (SUCCEEDED(hr)) {
                realW_ = w;
                realH_ = h;
                return true;
            }
            realSc_->Release();
            realSc_ = nullptr;
        }

        DXGI_FORMAT fmts[2] = { desc_.Format ? desc_.Format : DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM };
        DXGI_SWAP_EFFECT effects[3] = { DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, DXGI_SWAP_EFFECT_DISCARD };

        for (int fi = 0; fi < 2; ++fi) {
            if (fi == 1 && fmts[1] == fmts[0]) continue;
            for (int ei = 0; ei < 3; ++ei) {
                DXGI_SWAP_CHAIN_DESC1 hd;
                memset(&hd, 0, sizeof(hd));
                hd.Width = w;
                hd.Height = h;
                hd.Format = fmts[fi];
                hd.Stereo = FALSE;
                hd.SampleDesc.Count = 1;
                hd.SampleDesc.Quality = 0;
                hd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                hd.BufferCount = (desc_.BufferCount < 2) ? 2 : desc_.BufferCount;
                hd.Scaling = DXGI_SCALING_STRETCH;
                hd.SwapEffect = effects[ei];
                hd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
                hd.Flags = 0;

                IDXGISwapChain1 *sc = nullptr;
                HRESULT hr = factory_->CreateSwapChainForHwnd(d3dDev_, hwnd_, &hd, nullptr, nullptr, &sc);
                if (SUCCEEDED(hr) && sc) {
                    realSc_ = sc;
                    realW_ = w;
                    realH_ = h;
                    realFmt_ = fmts[fi];
                    return true;
                }
            }
        }
        return false;
    }

    HRESULT BlitAndPresentLocked(UINT SyncInterval, UINT Flags) {
        if ((Flags & DXGI_PRESENT_TEST) != 0) {
            return S_OK;
        }
        hasPresented_ = TRUE;
        if (EnsureRealSwapChainLocked() && backBuf_) {
            ID3D11Texture2D *dst = nullptr;
            if (SUCCEEDED(realSc_->GetBuffer(0, kIID_ID3D11Texture2D, (void **)&dst)) && dst) {
                if (realFmt_ == desc_.Format) {
                    D3D11_TEXTURE2D_DESC sd, dd;
                    backBuf_->GetDesc(&sd);
                    dst->GetDesc(&dd);
                    if (sd.Width == dd.Width && sd.Height == dd.Height && sd.Format == dd.Format) {
                        d3dCtx_->CopyResource(dst, backBuf_);
                    } else {
                        D3D11_BOX box = {0, 0, 0, (sd.Width < dd.Width ? sd.Width : dd.Width), (sd.Height < dd.Height ? sd.Height : dd.Height), 1};
                        d3dCtx_->CopySubresourceRegion(dst, 0, 0, 0, 0, backBuf_, 0, &box);
                    }
                }
                dst->Release();
            }
            realSc_->Present(SyncInterval, 0);
        }
        ++presentCount_;
        if (waitEvent_) SetEvent(waitEvent_);
        return S_OK;
    }

public:
    Kxd2CompSwapChain(ID3D11Device *dev, IDXGIFactory2 *fac, const DXGI_SWAP_CHAIN_DESC1 *desc)
        : refCount_(1), d3dDev_(dev), d3dCtx_(nullptr), factory_(fac), backBuf_(nullptr),
          realSc_(nullptr), hwnd_(nullptr), desc_(*desc), realW_(0), realH_(0),
          realFmt_(DXGI_FORMAT_UNKNOWN), maxLatency_(1), srcW_(desc->Width), srcH_(desc->Height),
          rotation_(DXGI_MODE_ROTATION_IDENTITY), waitEvent_(nullptr), presentCount_(0), hasPresented_(FALSE)
    {
        InitializeCriticalSection(&cs_);
        d3dDev_->AddRef();
        d3dDev_->GetImmediateContext(&d3dCtx_);
        factory_->AddRef();
        memset(&matrix_, 0, sizeof(matrix_));
        matrix_._11 = 1.0f;
        matrix_._22 = 1.0f;
        memset(&bgColor_, 0, sizeof(bgColor_));
        waitEvent_ = CreateEventW(nullptr, FALSE, TRUE, nullptr);
    }

    ~Kxd2CompSwapChain() {
        if (realSc_) realSc_->Release();
        if (backBuf_) backBuf_->Release();
        if (d3dCtx_) d3dCtx_->Release();
        if (d3dDev_) d3dDev_->Release();
        if (factory_) factory_->Release();
        if (waitEvent_) CloseHandle(waitEvent_);
        DeleteCriticalSection(&cs_);
    }

    HRESULT Init() {
        EnterCriticalSection(&cs_);
        HRESULT hr = CreateBackBufferLocked();
        LeaveCriticalSection(&cs_);
        return hr;
    }

    void AttachHwnd(HWND hwnd) {
        EnterCriticalSection(&cs_);
        if (hwnd_ != hwnd) {
            if (realSc_) {
                realSc_->Release();
                realSc_ = nullptr;
            }
            hwnd_ = hwnd;
        }
        if (hwnd_ && hasPresented_) {
            BlitAndPresentLocked(0, 0);
        }
        LeaveCriticalSection(&cs_);
    }

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDXGIObject) ||
            GuidEq(riid, kIID_IDXGIDeviceSubObject) || GuidEq(riid, kIID_IDXGISwapChain) ||
            GuidEq(riid, kIID_IDXGISwapChain1) || GuidEq(riid, kIID_IDXGISwapChain2) ||
            GuidEq(riid, kIID_IDXGISwapChain3) || GuidEq(riid, kIID_Kxd2CompSwapChain)) {
            *ppv = static_cast<IDXGISwapChain3 *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        if (KxDiagEnabled()) {
            KxDiagBuf b; KxDiagInit(&b, "kxd2");
            KxDiagAscii(&b, "SwapChain QI FAILED IID="); KxDiagGuid(&b, &riid);
            KxDiagAscii(&b, " hr=0x80004002");
            KxDiagEmit(&b);
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return (ULONG)InterlockedIncrement(&refCount_);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&refCount_);
        if (r == 0) delete this;
        return r;
    }

    // IDXGIObject
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, UINT, const void *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID, const IUnknown *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, UINT *, void *) override { return DXGI_ERROR_NOT_FOUND; }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID riid, void **ppParent) override {
        return factory_->QueryInterface(riid, ppParent);
    }

    // IDXGIDeviceSubObject
    HRESULT STDMETHODCALLTYPE GetDevice(REFIID riid, void **ppDevice) override {
        return d3dDev_->QueryInterface(riid, ppDevice);
    }

    // IDXGISwapChain
    HRESULT STDMETHODCALLTYPE Present(UINT SyncInterval, UINT Flags) override {
        EnterCriticalSection(&cs_);
        HRESULT hr = BlitAndPresentLocked(SyncInterval, Flags);
        LeaveCriticalSection(&cs_);
        return hr;
    }

    HRESULT STDMETHODCALLTYPE GetBuffer(UINT Buffer, REFIID riid, void **ppSurface) override {
        if (!ppSurface) return E_POINTER;
        *ppSurface = nullptr;
        if (Buffer != 0) return DXGI_ERROR_INVALID_CALL;
        EnterCriticalSection(&cs_);
        HRESULT hr = backBuf_ ? backBuf_->QueryInterface(riid, ppSurface) : E_FAIL;
        LeaveCriticalSection(&cs_);
        return hr;
    }

    HRESULT STDMETHODCALLTYPE SetFullscreenState(BOOL, IDXGIOutput *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetFullscreenState(BOOL *pFullscreen, IDXGIOutput **ppTarget) override {
        if (pFullscreen) *pFullscreen = FALSE;
        if (ppTarget) *ppTarget = nullptr;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDesc(DXGI_SWAP_CHAIN_DESC *pDesc) override {
        if (!pDesc) return E_POINTER;
        EnterCriticalSection(&cs_);
        memset(pDesc, 0, sizeof(*pDesc));
        pDesc->BufferDesc.Width = desc_.Width;
        pDesc->BufferDesc.Height = desc_.Height;
        pDesc->BufferDesc.Format = desc_.Format;
        pDesc->SampleDesc = desc_.SampleDesc;
        pDesc->BufferUsage = desc_.BufferUsage;
        pDesc->BufferCount = desc_.BufferCount;
        pDesc->OutputWindow = hwnd_;
        pDesc->Windowed = TRUE;
        pDesc->SwapEffect = desc_.SwapEffect;
        pDesc->Flags = desc_.Flags;
        LeaveCriticalSection(&cs_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ResizeBuffers(UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags) override {
        EnterCriticalSection(&cs_);
        if (BufferCount != 0) desc_.BufferCount = BufferCount;
        if (Width != 0) desc_.Width = Width;
        if (Height != 0) desc_.Height = Height;
        if ((Width == 0 || Height == 0) && hwnd_ && IsWindow(hwnd_)) {
            RECT rc;
            if (GetClientRect(hwnd_, &rc)) {
                if (Width == 0) desc_.Width = (rc.right > rc.left) ? (UINT)(rc.right - rc.left) : 1;
                if (Height == 0) desc_.Height = (rc.bottom > rc.top) ? (UINT)(rc.bottom - rc.top) : 1;
            }
        }
        if (NewFormat != DXGI_FORMAT_UNKNOWN) desc_.Format = NewFormat;
        desc_.Flags = SwapChainFlags;
        srcW_ = desc_.Width;
        srcH_ = desc_.Height;

        HRESULT hr = CreateBackBufferLocked();
        if (realSc_) {
            HRESULT rhr = realSc_->ResizeBuffers(0, desc_.Width, desc_.Height, realFmt_, 0);
            if (SUCCEEDED(rhr)) {
                realW_ = desc_.Width;
                realH_ = desc_.Height;
            } else {
                realSc_->Release();
                realSc_ = nullptr;
            }
        }
        LeaveCriticalSection(&cs_);
        return hr;
    }

    HRESULT STDMETHODCALLTYPE ResizeTarget(const DXGI_MODE_DESC *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE GetContainingOutput(IDXGIOutput **ppOutput) override {
        EnterCriticalSection(&cs_);
        HRESULT hr = realSc_ ? realSc_->GetContainingOutput(ppOutput) : DXGI_ERROR_UNSUPPORTED;
        LeaveCriticalSection(&cs_);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE GetFrameStatistics(DXGI_FRAME_STATISTICS *pStats) override {
        if (!pStats) return E_POINTER;
        memset(pStats, 0, sizeof(*pStats));
        pStats->PresentCount = presentCount_;
        pStats->PresentRefreshCount = presentCount_;
        pStats->SyncRefreshCount = presentCount_;
        QueryPerformanceCounter(&pStats->SyncQPCTime);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetLastPresentCount(UINT *pLastPresentCount) override {
        if (!pLastPresentCount) return E_POINTER;
        *pLastPresentCount = presentCount_;
        return S_OK;
    }

    // IDXGISwapChain1
    HRESULT STDMETHODCALLTYPE GetDesc1(DXGI_SWAP_CHAIN_DESC1 *pDesc) override {
        if (!pDesc) return E_POINTER;
        EnterCriticalSection(&cs_);
        *pDesc = desc_;
        LeaveCriticalSection(&cs_);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetFullscreenDesc(DXGI_SWAP_CHAIN_FULLSCREEN_DESC *pDesc) override {
        if (!pDesc) return E_POINTER;
        memset(pDesc, 0, sizeof(*pDesc));
        pDesc->Windowed = TRUE;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetHwnd(HWND *pHwnd) override {
        if (!pHwnd) return E_POINTER;
        *pHwnd = hwnd_;
        return hwnd_ ? S_OK : DXGI_ERROR_INVALID_CALL;
    }
    HRESULT STDMETHODCALLTYPE GetCoreWindow(REFIID, void **ppUnk) override {
        if (ppUnk) *ppUnk = nullptr;
        return DXGI_ERROR_INVALID_CALL;
    }
    HRESULT STDMETHODCALLTYPE Present1(UINT SyncInterval, UINT PresentFlags, const DXGI_PRESENT_PARAMETERS *) override {
        EnterCriticalSection(&cs_);
        HRESULT hr = BlitAndPresentLocked(SyncInterval, PresentFlags);
        LeaveCriticalSection(&cs_);
        return hr;
    }
    BOOL STDMETHODCALLTYPE IsTemporaryMonoSupported() override { return FALSE; }
    HRESULT STDMETHODCALLTYPE GetRestrictToOutput(IDXGIOutput **ppOut) override {
        if (ppOut) *ppOut = nullptr;
        return DXGI_ERROR_NOT_FOUND;
    }
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(const DXGI_RGBA *pColor) override {
        if (pColor) bgColor_ = *pColor;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetBackgroundColor(DXGI_RGBA *pColor) override {
        if (!pColor) return E_POINTER;
        *pColor = bgColor_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetRotation(DXGI_MODE_ROTATION Rotation) override {
        rotation_ = Rotation;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetRotation(DXGI_MODE_ROTATION *pRotation) override {
        if (!pRotation) return E_POINTER;
        *pRotation = rotation_;
        return S_OK;
    }

    // IDXGISwapChain2
    HRESULT STDMETHODCALLTYPE SetSourceSize(UINT Width, UINT Height) override {
        srcW_ = Width; srcH_ = Height;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSourceSize(UINT *pWidth, UINT *pHeight) override {
        if (pWidth) *pWidth = srcW_;
        if (pHeight) *pHeight = srcH_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetMaximumFrameLatency(UINT MaxLatency) override {
        maxLatency_ = MaxLatency ? MaxLatency : 1;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMaximumFrameLatency(UINT *pMaxLatency) override {
        if (!pMaxLatency) return E_POINTER;
        *pMaxLatency = maxLatency_;
        return S_OK;
    }
    HANDLE STDMETHODCALLTYPE GetFrameLatencyWaitableObject() override {
        if (!waitEvent_) return nullptr;
        SetEvent(waitEvent_);
        HANDLE dup = nullptr;
        DuplicateHandle(GetCurrentProcess(), waitEvent_, GetCurrentProcess(), &dup, 0, FALSE, DUPLICATE_SAME_ACCESS);
        return dup;
    }
    HRESULT STDMETHODCALLTYPE SetMatrixTransform(const DXGI_MATRIX_3X2_F *pMatrix) override {
        if (pMatrix) matrix_ = *pMatrix;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetMatrixTransform(DXGI_MATRIX_3X2_F *pMatrix) override {
        if (!pMatrix) return E_POINTER;
        *pMatrix = matrix_;
        return S_OK;
    }

    // IDXGISwapChain3
    UINT STDMETHODCALLTYPE GetCurrentBackBufferIndex() override { return 0; }
    HRESULT STDMETHODCALLTYPE CheckColorSpaceSupport(DXGI_COLOR_SPACE_TYPE ColorSpace, UINT *pSupport) override {
        if (!pSupport) return E_POINTER;
        if (ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709 ||
            ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709) {
            *pSupport = DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT;
        } else {
            *pSupport = 0;
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetColorSpace1(DXGI_COLOR_SPACE_TYPE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE ResizeBuffers1(UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT Format,
        UINT SwapChainFlags, const UINT *, IUnknown *const *) override {
        return ResizeBuffers(BufferCount, Width, Height, Format, SwapChainFlags);
    }
};

///////////////////////////////////////////////////////////////////////////////
// Kxd2Factory: wraps KxDx.dll's IDXGIFactory7 and intercepts
// CreateSwapChainForComposition
///////////////////////////////////////////////////////////////////////////////

class Kxd2Factory : public IDXGIFactory7 {
    volatile LONG refCount_;
    IDXGIFactory7 *inner_;

public:
    Kxd2Factory(IDXGIFactory7 *inner) : refCount_(1), inner_(inner) {
        inner_->AddRef();
    }
    ~Kxd2Factory() {
        if (inner_) inner_->Release();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDXGIObject) ||
            GuidEq(riid, kIID_IDXGIFactory) || GuidEq(riid, kIID_IDXGIFactory1) ||
            GuidEq(riid, kIID_IDXGIFactory2) || GuidEq(riid, kIID_IDXGIFactory3) ||
            GuidEq(riid, kIID_IDXGIFactory4) || GuidEq(riid, kIID_IDXGIFactory5) ||
            GuidEq(riid, kIID_IDXGIFactory6) || GuidEq(riid, kIID_IDXGIFactory7)) {
            *ppv = static_cast<IDXGIFactory7 *>(this);
            AddRef();
            return S_OK;
        }
        HRESULT hr = inner_->QueryInterface(riid, ppv);
        if (FAILED(hr) && KxDiagEnabled()) {
            KxDiagBuf b; KxDiagInit(&b, "kxd2");
            KxDiagAscii(&b, "Factory QI FAILED IID="); KxDiagGuid(&b, &riid);
            KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
            KxDiagEmit(&b);
        }
        return hr;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = (ULONG)InterlockedDecrement(&refCount_);
        if (r == 0) delete this;
        return r;
    }

    // IDXGIObject
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID Name, UINT DataSize, const void *pData) override { return inner_->SetPrivateData(Name, DataSize, pData); }
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID Name, const IUnknown *pUnknown) override { return inner_->SetPrivateDataInterface(Name, pUnknown); }
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID Name, UINT *pDataSize, void *pData) override { return inner_->GetPrivateData(Name, pDataSize, pData); }
    HRESULT STDMETHODCALLTYPE GetParent(REFIID riid, void **ppParent) override { return inner_->GetParent(riid, ppParent); }

    // IDXGIFactory
    HRESULT STDMETHODCALLTYPE EnumAdapters(UINT Adapter, IDXGIAdapter **ppAdapter) override { return inner_->EnumAdapters(Adapter, ppAdapter); }
    HRESULT STDMETHODCALLTYPE MakeWindowAssociation(HWND WindowHandle, UINT Flags) override { return inner_->MakeWindowAssociation(WindowHandle, Flags); }
    HRESULT STDMETHODCALLTYPE GetWindowAssociation(HWND *pWindowHandle) override { return inner_->GetWindowAssociation(pWindowHandle); }
    HRESULT STDMETHODCALLTYPE CreateSwapChain(IUnknown *pDevice, DXGI_SWAP_CHAIN_DESC *pDesc, IDXGISwapChain **ppSwapChain) override { return inner_->CreateSwapChain(pDevice, pDesc, ppSwapChain); }
    HRESULT STDMETHODCALLTYPE CreateSoftwareAdapter(HMODULE Module, IDXGIAdapter **ppAdapter) override { return inner_->CreateSoftwareAdapter(Module, ppAdapter); }

    // IDXGIFactory1
    HRESULT STDMETHODCALLTYPE EnumAdapters1(UINT Adapter, IDXGIAdapter1 **ppAdapter) override { return inner_->EnumAdapters1(Adapter, ppAdapter); }
    BOOL STDMETHODCALLTYPE IsCurrent() override { return inner_->IsCurrent(); }

    // IDXGIFactory2
    BOOL STDMETHODCALLTYPE IsWindowedStereoEnabled() override { return inner_->IsWindowedStereoEnabled(); }
    HRESULT STDMETHODCALLTYPE CreateSwapChainForHwnd(IUnknown *pDevice, HWND hWnd, const DXGI_SWAP_CHAIN_DESC1 *pDesc,
        const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *pFsDesc, IDXGIOutput *pRestrict, IDXGISwapChain1 **ppSwapChain) override {
        HRESULT hr = inner_->CreateSwapChainForHwnd(pDevice, hWnd, pDesc, pFsDesc, pRestrict, ppSwapChain);
        if (FAILED(hr) && KxDiagEnabled()) {
            KxDiagBuf b; KxDiagInit(&b, "kxd2");
            KxDiagAscii(&b, "CreateSwapChainForHwnd FAILED hr="); KxDiagHex32(&b, (unsigned long)hr);
            KxDiagEmit(&b);
        }
        return hr;
    }
    HRESULT STDMETHODCALLTYPE CreateSwapChainForCoreWindow(IUnknown *pDevice, IUnknown *pWindow, const DXGI_SWAP_CHAIN_DESC1 *pDesc,
        IDXGIOutput *pRestrict, IDXGISwapChain1 **ppSwapChain) override {
        return inner_->CreateSwapChainForCoreWindow(pDevice, pWindow, pDesc, pRestrict, ppSwapChain);
    }
    HRESULT STDMETHODCALLTYPE GetSharedResourceAdapterLuid(HANDLE hResource, LUID *pLuid) override { return inner_->GetSharedResourceAdapterLuid(hResource, pLuid); }
    HRESULT STDMETHODCALLTYPE RegisterStereoStatusWindow(HWND WindowHandle, UINT wMsg, DWORD *pdwCookie) override { return inner_->RegisterStereoStatusWindow(WindowHandle, wMsg, pdwCookie); }
    HRESULT STDMETHODCALLTYPE RegisterStereoStatusEvent(HANDLE hEvent, DWORD *pdwCookie) override { return inner_->RegisterStereoStatusEvent(hEvent, pdwCookie); }
    void STDMETHODCALLTYPE UnregisterStereoStatus(DWORD dwCookie) override { inner_->UnregisterStereoStatus(dwCookie); }
    HRESULT STDMETHODCALLTYPE RegisterOcclusionStatusWindow(HWND WindowHandle, UINT wMsg, DWORD *pdwCookie) override { return inner_->RegisterOcclusionStatusWindow(WindowHandle, wMsg, pdwCookie); }
    HRESULT STDMETHODCALLTYPE RegisterOcclusionStatusEvent(HANDLE hEvent, DWORD *pdwCookie) override { return inner_->RegisterOcclusionStatusEvent(hEvent, pdwCookie); }
    void STDMETHODCALLTYPE UnregisterOcclusionStatus(DWORD dwCookie) override { inner_->UnregisterOcclusionStatus(dwCookie); }

    HRESULT STDMETHODCALLTYPE CreateSwapChainForComposition(IUnknown *pDevice, const DXGI_SWAP_CHAIN_DESC1 *pDesc,
        IDXGIOutput *, IDXGISwapChain1 **ppSwapChain) override {
        if (!pDevice || !pDesc || !ppSwapChain) return E_INVALIDARG;
        *ppSwapChain = nullptr;

        ID3D11Device *d3dDev = nullptr;
        HRESULT hr = pDevice->QueryInterface(kIID_ID3D11Device, (void **)&d3dDev);
        if (FAILED(hr) || !d3dDev) return E_NOINTERFACE;

        Kxd2CompSwapChain *sc = new Kxd2CompSwapChain(d3dDev, inner_, pDesc);
        d3dDev->Release();
        if (!sc) return E_OUTOFMEMORY;

        hr = sc->Init();
        if (FAILED(hr)) {
            sc->Release();
            return hr;
        }

        *ppSwapChain = sc;
        return S_OK;
    }

    // IDXGIFactory3
    UINT STDMETHODCALLTYPE GetCreationFlags() override { return inner_->GetCreationFlags(); }

    // IDXGIFactory4
    HRESULT STDMETHODCALLTYPE EnumAdapterByLuid(LUID AdapterLuid, REFIID riid, void **ppvAdapter) override { return inner_->EnumAdapterByLuid(AdapterLuid, riid, ppvAdapter); }
    HRESULT STDMETHODCALLTYPE EnumWarpAdapter(REFIID riid, void **ppvAdapter) override { return inner_->EnumWarpAdapter(riid, ppvAdapter); }

    // IDXGIFactory5
    HRESULT STDMETHODCALLTYPE CheckFeatureSupport(DXGI_FEATURE Feature, void *pData, UINT Size) override {
        if (Feature == DXGI_FEATURE_PRESENT_ALLOW_TEARING && pData && Size == sizeof(BOOL)) {
            *(BOOL *)pData = FALSE;
            return S_OK;
        }
        return inner_->CheckFeatureSupport(Feature, pData, Size);
    }

    // IDXGIFactory6
    HRESULT STDMETHODCALLTYPE EnumAdapterByGpuPreference(UINT Adapter, DXGI_GPU_PREFERENCE GpuPreference, REFIID riid, void **ppvAdapter) override {
        return inner_->EnumAdapterByGpuPreference(Adapter, GpuPreference, riid, ppvAdapter);
    }

    // IDXGIFactory7
    HRESULT STDMETHODCALLTYPE RegisterAdaptersChangedEvent(HANDLE hEvent, DWORD *pdwCookie) override {
        return inner_->RegisterAdaptersChangedEvent(hEvent, pdwCookie);
    }
    HRESULT STDMETHODCALLTYPE UnregisterAdaptersChangedEvent(DWORD dwCookie) override {
        return inner_->UnregisterAdaptersChangedEvent(dwCookie);
    }
};

///////////////////////////////////////////////////////////////////////////////
// Lightweight DirectComposition helper stubs (transforms / clips)
///////////////////////////////////////////////////////////////////////////////

class Kxd2MatrixTransform : public IDCompositionMatrixTransform {
    volatile LONG refCount_;
public:
    Kxd2MatrixTransform() : refCount_(1) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDCompositionTransform) || GuidEq(riid, kIID_IDCompositionMatrixTr)) {
            *ppv = static_cast<IDCompositionMatrixTransform *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE SetMatrix(const D2D_MATRIX_3X2_F &) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetMatrixElement(int, int, IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetMatrixElement(int, int, float) override { return S_OK; }
};

class Kxd2ScaleTransform : public IDCompositionScaleTransform {
    volatile LONG refCount_;
public:
    Kxd2ScaleTransform() : refCount_(1) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDCompositionTransform) || GuidEq(riid, kIID_IDCompositionScaleTr)) {
            *ppv = static_cast<IDCompositionScaleTransform *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE SetScaleX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetScaleX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetScaleY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetScaleY(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCenterX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCenterX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCenterY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetCenterY(float) override { return S_OK; }
};

class Kxd2TranslateTransform : public IDCompositionTranslateTransform {
    volatile LONG refCount_;
public:
    Kxd2TranslateTransform() : refCount_(1) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDCompositionTransform) || GuidEq(riid, kIID_IDCompositionTransTr)) {
            *ppv = static_cast<IDCompositionTranslateTransform *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE SetOffsetX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOffsetX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOffsetY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOffsetY(float) override { return S_OK; }
};

class Kxd2RectClip : public IDCompositionRectangleClip {
    volatile LONG refCount_;
public:
    Kxd2RectClip() : refCount_(1) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDCompositionClip) || GuidEq(riid, kIID_IDCompositionRectClip)) {
            *ppv = static_cast<IDCompositionRectangleClip *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }
    HRESULT STDMETHODCALLTYPE SetLeft(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetLeft(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTop(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTop(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetRight(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetRight(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottom(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottom(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopLeftRadiusX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopLeftRadiusX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopLeftRadiusY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopLeftRadiusY(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopRightRadiusX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopRightRadiusX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopRightRadiusY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTopRightRadiusY(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomLeftRadiusX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomLeftRadiusX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomLeftRadiusY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomLeftRadiusY(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomRightRadiusX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomRightRadiusX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomRightRadiusY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBottomRightRadiusY(float) override { return S_OK; }
};

///////////////////////////////////////////////////////////////////////////////
// DirectComposition Visual / Target / Device
///////////////////////////////////////////////////////////////////////////////

#define MAX_CHILDREN 32
#define MAX_TARGETS  64

class Kxd2DCompVisual : public IDCompositionVisual2 {
    volatile LONG refCount_;
    IUnknown *content_;
    Kxd2DCompVisual *children_[MAX_CHILDREN];
    UINT childCount_;

public:
    Kxd2DCompVisual() : refCount_(1), content_(nullptr), childCount_(0) {
        memset(children_, 0, sizeof(children_));
    }
    ~Kxd2DCompVisual() {
        if (content_) content_->Release();
        for (UINT i = 0; i < childCount_; ++i) {
            if (children_[i]) children_[i]->Release();
        }
    }

    void AttachAllSwapChains(HWND hwnd, int depth = 0) {
        if (depth > 16) return;
        if (content_) {
            void *p = nullptr;
            if (SUCCEEDED(content_->QueryInterface(kIID_Kxd2CompSwapChain, &p)) && p) {
                Kxd2CompSwapChain *sc = static_cast<Kxd2CompSwapChain *>(static_cast<IDXGISwapChain3 *>(p));
                sc->AttachHwnd(hwnd);
                sc->Release();
            }
        }
        for (UINT i = 0; i < childCount_; ++i) {
            if (children_[i]) children_[i]->AttachAllSwapChains(hwnd, depth + 1);
        }
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDCompositionVisual) ||
            GuidEq(riid, kIID_IDCompositionVisual2) || GuidEq(riid, kIID_Kxd2DCompVisual)) {
            *ppv = static_cast<IDCompositionVisual2 *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }

    HRESULT STDMETHODCALLTYPE SetOffsetX(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOffsetX(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOffsetY(IDCompositionAnimation *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOffsetY(float) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTransform(IDCompositionTransform *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTransform(const D2D_MATRIX_3X2_F &) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetTransformParent(IDCompositionVisual *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetEffect(IDCompositionEffect *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBitmapInterpolationMode(DCOMPOSITION_BITMAP_INTERPOLATION_MODE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBorderMode(DCOMPOSITION_BORDER_MODE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetClip(IDCompositionClip *) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetClip(const D2D_RECT_F &) override { return S_OK; }

    HRESULT STDMETHODCALLTYPE SetContent(IUnknown *content) override {
        if (content == content_) return S_OK;
        if (content) content->AddRef();
        if (content_) content_->Release();
        content_ = content;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE AddVisual(IDCompositionVisual *visual, BOOL, IDCompositionVisual *) override {
        if (!visual) return E_INVALIDARG;
        void *p = nullptr;
        if (FAILED(visual->QueryInterface(kIID_Kxd2DCompVisual, &p)) || !p) return S_OK;
        Kxd2DCompVisual *v = static_cast<Kxd2DCompVisual *>(static_cast<IDCompositionVisual2 *>(p));
        if (childCount_ < MAX_CHILDREN) {
            children_[childCount_++] = v; // takes ownership of QI ref
        } else {
            v->Release();
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE RemoveVisual(IDCompositionVisual *visual) override {
        if (!visual) return S_OK;
        for (UINT i = 0; i < childCount_; ++i) {
            if (static_cast<IDCompositionVisual *>(children_[i]) == visual) {
                children_[i]->Release();
                for (UINT j = i + 1; j < childCount_; ++j) children_[j - 1] = children_[j];
                children_[--childCount_] = nullptr;
                break;
            }
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE RemoveAllVisuals() override {
        for (UINT i = 0; i < childCount_; ++i) {
            if (children_[i]) children_[i]->Release();
            children_[i] = nullptr;
        }
        childCount_ = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE SetCompositeMode(DCOMPOSITION_COMPOSITE_MODE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetOpacityMode(DCOMPOSITION_OPACITY_MODE) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE SetBackFaceVisibility(DCOMPOSITION_BACKFACE_VISIBILITY) override { return S_OK; }
};

class Kxd2DCompDeviceCore;

class Kxd2DCompTarget : public IDCompositionTarget {
    volatile LONG refCount_;
    Kxd2DCompDeviceCore *owner_;
    HWND hwnd_;
    Kxd2DCompVisual *root_;

public:
    Kxd2DCompTarget(Kxd2DCompDeviceCore *owner, HWND hwnd);
    ~Kxd2DCompTarget();

    void SyncAttachments() {
        if (root_ && hwnd_) {
            root_->AttachAllSwapChains(hwnd_);
        }
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDCompositionTarget)) {
            *ppv = static_cast<IDCompositionTarget *>(this);
            AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = (ULONG)InterlockedDecrement(&refCount_); if (!r) delete this; return r; }

    HRESULT STDMETHODCALLTYPE SetRoot(IDCompositionVisual *visual) override {
        Kxd2DCompVisual *newRoot = nullptr;
        if (visual) {
            void *p = nullptr;
            if (SUCCEEDED(visual->QueryInterface(kIID_Kxd2DCompVisual, &p)) && p) {
                newRoot = static_cast<Kxd2DCompVisual *>(static_cast<IDCompositionVisual2 *>(p));
            }
        }
        if (root_) root_->Release();
        root_ = newRoot;
        SyncAttachments();
        return S_OK;
    }
};

// Shared device core with 3 separate non-ambiguous COM interface views:
// IDCompositionDevice, IDCompositionDesktopDevice (inherits Device2), IDCompositionDevice3 (inherits Device2).
class Kxd2DCompDeviceCore {
    volatile LONG refCount_;
    CRITICAL_SECTION cs_;
    Kxd2DCompTarget *targets_[MAX_TARGETS];
    UINT targetCount_;

    class Dev1View : public IDCompositionDevice {
        Kxd2DCompDeviceCore *c_;
    public:
        Dev1View(Kxd2DCompDeviceCore *c) : c_(c) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void **p) override { return c_->QI(r, p); }
        ULONG STDMETHODCALLTYPE AddRef() override { return c_->AddRef(); }
        ULONG STDMETHODCALLTYPE Release() override { return c_->Release(); }
        HRESULT STDMETHODCALLTYPE Commit() override { return c_->Commit(); }
        HRESULT STDMETHODCALLTYPE WaitForCommitCompletion() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE GetFrameStatistics(DCOMPOSITION_FRAME_STATISTICS *s) override { return c_->GetFrameStatistics(s); }
        HRESULT STDMETHODCALLTYPE CreateTargetForHwnd(HWND h, BOOL t, IDCompositionTarget **out) override { return c_->CreateTargetForHwnd(h, t, out); }
        HRESULT STDMETHODCALLTYPE CreateVisual(IDCompositionVisual **out) override {
            if (!out) return E_POINTER;
            *out = new Kxd2DCompVisual();
            return *out ? S_OK : E_OUTOFMEMORY;
        }
        HRESULT STDMETHODCALLTYPE CreateSurface(UINT, UINT, DXGI_FORMAT, DXGI_ALPHA_MODE, IDCompositionSurface **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateVirtualSurface(UINT, UINT, DXGI_FORMAT, DXGI_ALPHA_MODE, IDCompositionVirtualSurface **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSurfaceFromHandle(HANDLE, IUnknown **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSurfaceFromHwnd(HWND, IUnknown **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTranslateTransform(IDCompositionTranslateTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2TranslateTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateScaleTransform(IDCompositionScaleTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2ScaleTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateRotateTransform(IDCompositionRotateTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSkewTransform(IDCompositionSkewTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateMatrixTransform(IDCompositionMatrixTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2MatrixTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateTransformGroup(IDCompositionTransform **, UINT, IDCompositionTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTranslateTransform3D(IDCompositionTranslateTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateScaleTransform3D(IDCompositionScaleTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateRotateTransform3D(IDCompositionRotateTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateMatrixTransform3D(IDCompositionMatrixTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTransform3DGroup(IDCompositionTransform3D **, UINT, IDCompositionTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateEffectGroup(IDCompositionEffectGroup **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateRectangleClip(IDCompositionRectangleClip **o) override { if (!o) return E_POINTER; *o = new Kxd2RectClip(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateAnimation(IDCompositionAnimation **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CheckDeviceState(BOOL *pfValid) override { if (pfValid) *pfValid = TRUE; return S_OK; }
    };

    class DesktopView : public IDCompositionDesktopDevice {
        Kxd2DCompDeviceCore *c_;
    public:
        DesktopView(Kxd2DCompDeviceCore *c) : c_(c) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void **p) override { return c_->QI(r, p); }
        ULONG STDMETHODCALLTYPE AddRef() override { return c_->AddRef(); }
        ULONG STDMETHODCALLTYPE Release() override { return c_->Release(); }
        HRESULT STDMETHODCALLTYPE Commit() override { return c_->Commit(); }
        HRESULT STDMETHODCALLTYPE WaitForCommitCompletion() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE GetFrameStatistics(DCOMPOSITION_FRAME_STATISTICS *s) override { return c_->GetFrameStatistics(s); }
        HRESULT STDMETHODCALLTYPE CreateVisual(IDCompositionVisual2 **out) override {
            if (!out) return E_POINTER;
            *out = new Kxd2DCompVisual();
            return *out ? S_OK : E_OUTOFMEMORY;
        }
        HRESULT STDMETHODCALLTYPE CreateSurfaceFactory(IUnknown *, IDCompositionSurfaceFactory **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSurface(UINT, UINT, DXGI_FORMAT, DXGI_ALPHA_MODE, IDCompositionSurface **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateVirtualSurface(UINT, UINT, DXGI_FORMAT, DXGI_ALPHA_MODE, IDCompositionVirtualSurface **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTranslateTransform(IDCompositionTranslateTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2TranslateTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateScaleTransform(IDCompositionScaleTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2ScaleTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateRotateTransform(IDCompositionRotateTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSkewTransform(IDCompositionSkewTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateMatrixTransform(IDCompositionMatrixTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2MatrixTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateTransformGroup(IDCompositionTransform **, UINT, IDCompositionTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTranslateTransform3D(IDCompositionTranslateTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateScaleTransform3D(IDCompositionScaleTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateRotateTransform3D(IDCompositionRotateTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateMatrixTransform3D(IDCompositionMatrixTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTransform3DGroup(IDCompositionTransform3D **, UINT, IDCompositionTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateEffectGroup(IDCompositionEffectGroup **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateRectangleClip(IDCompositionRectangleClip **o) override { if (!o) return E_POINTER; *o = new Kxd2RectClip(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateAnimation(IDCompositionAnimation **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTargetForHwnd(HWND h, BOOL t, IDCompositionTarget **out) override { return c_->CreateTargetForHwnd(h, t, out); }
        HRESULT STDMETHODCALLTYPE CreateSurfaceFromHandle(HANDLE, IUnknown **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSurfaceFromHwnd(HWND, IUnknown **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
    };

    class Dev3View : public IDCompositionDevice3 {
        Kxd2DCompDeviceCore *c_;
    public:
        Dev3View(Kxd2DCompDeviceCore *c) : c_(c) {}
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void **p) override { return c_->QI(r, p); }
        ULONG STDMETHODCALLTYPE AddRef() override { return c_->AddRef(); }
        ULONG STDMETHODCALLTYPE Release() override { return c_->Release(); }
        HRESULT STDMETHODCALLTYPE Commit() override { return c_->Commit(); }
        HRESULT STDMETHODCALLTYPE WaitForCommitCompletion() override { return S_OK; }
        HRESULT STDMETHODCALLTYPE GetFrameStatistics(DCOMPOSITION_FRAME_STATISTICS *s) override { return c_->GetFrameStatistics(s); }
        HRESULT STDMETHODCALLTYPE CreateVisual(IDCompositionVisual2 **out) override {
            if (!out) return E_POINTER;
            *out = new Kxd2DCompVisual();
            return *out ? S_OK : E_OUTOFMEMORY;
        }
        HRESULT STDMETHODCALLTYPE CreateSurfaceFactory(IUnknown *, IDCompositionSurfaceFactory **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSurface(UINT, UINT, DXGI_FORMAT, DXGI_ALPHA_MODE, IDCompositionSurface **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateVirtualSurface(UINT, UINT, DXGI_FORMAT, DXGI_ALPHA_MODE, IDCompositionVirtualSurface **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTranslateTransform(IDCompositionTranslateTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2TranslateTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateScaleTransform(IDCompositionScaleTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2ScaleTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateRotateTransform(IDCompositionRotateTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSkewTransform(IDCompositionSkewTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateMatrixTransform(IDCompositionMatrixTransform **o) override { if (!o) return E_POINTER; *o = new Kxd2MatrixTransform(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateTransformGroup(IDCompositionTransform **, UINT, IDCompositionTransform **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTranslateTransform3D(IDCompositionTranslateTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateScaleTransform3D(IDCompositionScaleTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateRotateTransform3D(IDCompositionRotateTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateMatrixTransform3D(IDCompositionMatrixTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTransform3DGroup(IDCompositionTransform3D **, UINT, IDCompositionTransform3D **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateEffectGroup(IDCompositionEffectGroup **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateRectangleClip(IDCompositionRectangleClip **o) override { if (!o) return E_POINTER; *o = new Kxd2RectClip(); return S_OK; }
        HRESULT STDMETHODCALLTYPE CreateAnimation(IDCompositionAnimation **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateGaussianBlurEffect(IDCompositionGaussianBlurEffect **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateBrightnessEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateColorMatrixEffect(IDCompositionColorMatrixEffect **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateShadowEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateHueRotationEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateSaturationEffect(IDCompositionSaturationEffect **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTurbulenceEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateLinearTransferEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateTableTransferEffect(IDCompositionTableTransferEffect **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateCompositeEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateBlendEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateArithmeticCompositeEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
        HRESULT STDMETHODCALLTYPE CreateAffineTransform2DEffect(void **o) override { if (o) *o = nullptr; return E_NOTIMPL; }
    };

    Dev1View dev1_;
    DesktopView desktop_;
    Dev3View dev3_;

public:
    Kxd2DCompDeviceCore() : refCount_(1), targetCount_(0), dev1_(this), desktop_(this), dev3_(this) {
        InitializeCriticalSection(&cs_);
        memset(targets_, 0, sizeof(targets_));
    }
    ~Kxd2DCompDeviceCore() {
        DeleteCriticalSection(&cs_);
    }

    ULONG AddRef() { return (ULONG)InterlockedIncrement(&refCount_); }
    ULONG Release() {
        ULONG r = (ULONG)InterlockedDecrement(&refCount_);
        if (r == 0) delete this;
        return r;
    }

    HRESULT QI(REFIID riid, void **ppv) {
        if (!ppv) return E_POINTER;
        if (GuidEq(riid, kIID_IUnknown) || GuidEq(riid, kIID_IDCompositionDevice)) {
            *ppv = static_cast<IDCompositionDevice *>(&dev1_);
            AddRef(); return S_OK;
        }
        if (GuidEq(riid, kIID_IDCompositionDesktop) || GuidEq(riid, kIID_IDCompositionDevice2)) {
            *ppv = static_cast<IDCompositionDesktopDevice *>(&desktop_);
            AddRef(); return S_OK;
        }
        if (GuidEq(riid, kIID_IDCompositionDevice3)) {
            *ppv = static_cast<IDCompositionDevice3 *>(&dev3_);
            AddRef(); return S_OK;
        }
        *ppv = nullptr;
        if (KxDiagEnabled()) {
            KxDiagBuf b; KxDiagInit(&b, "kxd2");
            KxDiagAscii(&b, "DCompDevice QI FAILED IID="); KxDiagGuid(&b, &riid);
            KxDiagAscii(&b, " hr=0x80004002");
            KxDiagEmit(&b);
        }
        return E_NOINTERFACE;
    }

    void RegisterTarget(Kxd2DCompTarget *t) {
        EnterCriticalSection(&cs_);
        if (targetCount_ < MAX_TARGETS) targets_[targetCount_++] = t;
        LeaveCriticalSection(&cs_);
    }

    void UnregisterTarget(Kxd2DCompTarget *t) {
        EnterCriticalSection(&cs_);
        for (UINT i = 0; i < targetCount_; ++i) {
            if (targets_[i] == t) {
                for (UINT j = i + 1; j < targetCount_; ++j) targets_[j - 1] = targets_[j];
                targets_[--targetCount_] = nullptr;
                break;
            }
        }
        LeaveCriticalSection(&cs_);
    }

    HRESULT CreateTargetForHwnd(HWND hwnd, BOOL, IDCompositionTarget **ppTarget) {
        if (!ppTarget) return E_POINTER;
        Kxd2DCompTarget *t = new Kxd2DCompTarget(this, hwnd);
        if (!t) { *ppTarget = nullptr; return E_OUTOFMEMORY; }
        *ppTarget = t;
        return S_OK;
    }

    HRESULT Commit() {
        EnterCriticalSection(&cs_);
        for (UINT i = 0; i < targetCount_; ++i) {
            if (targets_[i]) targets_[i]->SyncAttachments();
        }
        LeaveCriticalSection(&cs_);
        return S_OK;
    }

    HRESULT GetFrameStatistics(DCOMPOSITION_FRAME_STATISTICS *s) {
        if (!s) return E_POINTER;
        memset(s, 0, sizeof(*s));
        LARGE_INTEGER now, freq;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&freq);
        s->lastFrameTime = now;
        s->timeFrequency = freq;
        s->currentCompositionRate.Numerator = 60;
        s->currentCompositionRate.Denominator = 1;
        s->currentTime = now;
        s->nextEstimatedFrameTime.QuadPart = now.QuadPart + (freq.QuadPart / 60);
        return S_OK;
    }
};

Kxd2DCompTarget::Kxd2DCompTarget(Kxd2DCompDeviceCore *owner, HWND hwnd)
    : refCount_(1), owner_(owner), hwnd_(hwnd), root_(nullptr) {
    owner_->AddRef();
    owner_->RegisterTarget(this);
}

Kxd2DCompTarget::~Kxd2DCompTarget() {
    if (root_) root_->Release();
    if (owner_) {
        owner_->UnregisterTarget(this);
        owner_->Release();
    }
}

///////////////////////////////////////////////////////////////////////////////
// Exported entry points
///////////////////////////////////////////////////////////////////////////////

typedef HRESULT (WINAPI *PFN_CreateDXGIFactory2)(UINT Flags, REFIID riid, void **ppFactory);

static PFN_CreateDXGIFactory2 GetKxDxCreateFactory2() {
    static PFN_CreateDXGIFactory2 fn = nullptr;
    if (!fn) {
        HMODULE h = LoadLibraryW(L"KxDx.dll");
        if (h) fn = (PFN_CreateDXGIFactory2)(void *)GetProcAddress(h, "CreateDXGIFactory2");
    }
    return fn;
}

static HRESULT WrapCreateFactory(UINT Flags, REFIID riid, void **ppFactory) {
    if (!ppFactory) return E_POINTER;
    *ppFactory = nullptr;

    PFN_CreateDXGIFactory2 pCreate2 = GetKxDxCreateFactory2();
    if (!pCreate2) return E_FAIL;

    IDXGIFactory7 *inner = nullptr;
    HRESULT hr = pCreate2(Flags, kIID_IDXGIFactory7, (void **)&inner);
    if (FAILED(hr) || !inner) {
        return pCreate2(Flags, riid, ppFactory);
    }

    Kxd2Factory *wrapped = new Kxd2Factory(inner);
    inner->Release();
    if (!wrapped) return E_OUTOFMEMORY;

    hr = wrapped->QueryInterface(riid, ppFactory);
    wrapped->Release();
    if (FAILED(hr) && KxDiagEnabled()) {
        KxDiagBuf b; KxDiagInit(&b, "kxd2");
        KxDiagAscii(&b, "CreateDXGIFactory FAILED IID="); KxDiagGuid(&b, &riid);
        KxDiagAscii(&b, " hr="); KxDiagHex32(&b, (unsigned long)hr);
        KxDiagEmit(&b);
    }
    return hr;
}

extern "C" {

HRESULT WINAPI Ext_CreateDXGIFactory(REFIID riid, void **ppFactory) {
    return WrapCreateFactory(0, riid, ppFactory);
}

HRESULT WINAPI Ext_CreateDXGIFactory1(REFIID riid, void **ppFactory) {
    return WrapCreateFactory(0, riid, ppFactory);
}

HRESULT WINAPI Ext_CreateDXGIFactory2(UINT Flags, REFIID riid, void **ppFactory) {
    return WrapCreateFactory(Flags, riid, ppFactory);
}

HRESULT WINAPI Ext_DCompositionCreateDevice(IDXGIDevice *, REFIID iid, void **ppDev) {
    if (!ppDev) return E_POINTER;
    *ppDev = nullptr;
    Kxd2DCompDeviceCore *core = new Kxd2DCompDeviceCore();
    if (!core) return E_OUTOFMEMORY;
    HRESULT hr = core->QI(iid, ppDev);
    core->Release();
    return hr;
}

HRESULT WINAPI Ext_DCompositionCreateDevice2(IUnknown *, REFIID iid, void **ppDev) {
    return Ext_DCompositionCreateDevice(nullptr, iid, ppDev);
}

HRESULT WINAPI Ext_DCompositionCreateDevice3(IUnknown *, REFIID iid, void **ppDev) {
    return Ext_DCompositionCreateDevice(nullptr, iid, ppDev);
}

BOOL WINAPI DllMain(HMODULE DllHandle, DWORD Reason, PVOID) {
    if (Reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(DllHandle);
    }
    return TRUE;
}

} // extern "C"
