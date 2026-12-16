#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000000
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_6.h>
#include <dcomp.h>
#include <stdio.h>

static const GUID kIID_IDXGIFactory6        = {0xc1b6694f,0xff09,0x44a9,{0xb0,0x3c,0x77,0x90,0x0a,0x0a,0x1d,0x17}};
static const GUID kIID_IDXGIAdapter1        = {0x29038f61,0x3839,0x4626,{0x91,0xfd,0x08,0x68,0x79,0x01,0x1a,0x05}};
static const GUID kIID_IDXGISwapChain3      = {0x94d99bdb,0xf1f8,0x4ab0,{0xb2,0x36,0x7d,0xa0,0x17,0x0e,0xda,0xb1}};
static const GUID kIID_ID3D11Texture2D      = {0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
static const GUID kIID_IDXGIDevice          = {0x54ec77fa,0x1377,0x44e6,{0x8c,0x32,0x88,0xfd,0x5f,0x44,0xc8,0x4c}};
static const GUID kIID_IDCompositionDevice  = {0xc37ea93a,0xe7aa,0x450d,{0xb1,0x6f,0x97,0x46,0xcb,0x04,0x07,0xf3}};
static const GUID kIID_IDCompositionDesktop = {0x5f4633fe,0x1e08,0x4cb8,{0x8c,0x75,0xce,0x24,0x33,0x3f,0x56,0x02}};
static const GUID kIID_IDCompositionDevice3 = {0x0987cb06,0xf916,0x48bf,{0x8d,0x35,0xce,0x76,0x41,0x78,0x1b,0xd9}};

typedef HWND (WINAPI *PFN_CreateWindowExW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef HRESULT (WINAPI *PFN_CreateDXGIFactory2)(UINT, REFIID, void **);
typedef HRESULT (WINAPI *PFN_DCompCreate3)(IUnknown *, REFIID, void **);
typedef HRESULT (WINAPI *PFN_D3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **, D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);

#define CHECK(cond, msg) do { if (!(cond)) { printf("[FAIL] %s\n", msg); return 1; } else { printf("[ OK ] %s\n", msg); } } while (0)

int main() {
    wchar_t selfPath[MAX_PATH * 2] = {};
    GetModuleFileNameW(NULL, selfPath, MAX_PATH * 2);
    wchar_t *slash = selfPath;
    for (wchar_t *p = selfPath; *p; ++p) {
        if (*p == L'\\' || *p == L'/') slash = p;
    }
    *slash = L'\0';

    wchar_t usrPath[MAX_PATH * 2], d2Path[MAX_PATH * 2];
    _snwprintf(usrPath, MAX_PATH * 2, L"%ls\\kxusr.dll", selfPath);
    _snwprintf(d2Path,  MAX_PATH * 2, L"%ls\\kxd2.dll",  selfPath);

    SetDllDirectoryW(L"C:\\Program Files\\VxKex\\Kex64");

    HMODULE hUsr = LoadLibraryW(usrPath);
    CHECK(hUsr != NULL, "kxusr.dll loaded");
    auto pCW = (PFN_CreateWindowExW)GetProcAddress(hUsr, "CreateWindowExW");
    CHECK(pCW != NULL, "kxusr!CreateWindowExW resolved");

    HWND hwnd = pCW(0x00200000 /*WS_EX_NOREDIRECTIONBITMAP*/, L"STATIC", L"kxd2test", WS_OVERLAPPEDWINDOW, 0, 0, 320, 240, NULL, NULL, NULL, NULL);
    CHECK(hwnd != NULL, "CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP) succeeded");

    HMODULE hDx = LoadLibraryW(d2Path);
    CHECK(hDx != NULL, "kxd2.dll loaded");
    auto pCF2 = (PFN_CreateDXGIFactory2)GetProcAddress(hDx, "CreateDXGIFactory2");
    auto pDC3 = (PFN_DCompCreate3)GetProcAddress(hDx, "DCompositionCreateDevice3");
    CHECK(pCF2 && pDC3, "kxd2 exports resolved");

    IDXGIFactory6 *fac = NULL;
    HRESULT hr = pCF2(0, kIID_IDXGIFactory6, (void **)&fac);
    CHECK(SUCCEEDED(hr) && fac, "CreateDXGIFactory2(IDXGIFactory6)");

    IDXGIAdapter1 *ad = NULL;
    hr = fac->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, kIID_IDXGIAdapter1, (void **)&ad);
    CHECK(SUCCEEDED(hr) && ad, "EnumAdapterByGpuPreference(HIGH_PERFORMANCE)");
    DXGI_ADAPTER_DESC1 adesc;
    ad->GetDesc1(&adesc);
    printf("       GPU: %ls (VRAM=%llu MB, Flags=0x%X)\n", adesc.Description, (unsigned long long)(adesc.DedicatedVideoMemory / (1024*1024)), adesc.Flags);

    HMODULE hD3D11 = LoadLibraryW(L"C:\\Windows\\System32\\d3d11.dll");
    auto pD3D = (PFN_D3D11CreateDevice)GetProcAddress(hD3D11, "D3D11CreateDevice");
    D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
    D3D_FEATURE_LEVEL outFl = D3D_FEATURE_LEVEL_11_0;
    ID3D11Device *dev = NULL;
    ID3D11DeviceContext *ctx = NULL;
    hr = pD3D(ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, fls, 2, D3D11_SDK_VERSION, &dev, &outFl, &ctx);
    CHECK(SUCCEEDED(hr) && dev && ctx, "D3D11CreateDevice on RTX 4050");

    IDXGIDevice *dxgiDev = NULL;
    dev->QueryInterface(kIID_IDXGIDevice, (void **)&dxgiDev);

    IDCompositionDesktopDevice *dcompDesktop = NULL;
    hr = pDC3(dxgiDev, kIID_IDCompositionDesktop, (void **)&dcompDesktop);
    CHECK(SUCCEEDED(hr) && dcompDesktop, "DCompositionCreateDevice3(IDCompositionDesktopDevice)");

    IDCompositionDevice3 *dcomp3 = NULL;
    hr = dcompDesktop->QueryInterface(kIID_IDCompositionDevice3, (void **)&dcomp3);
    CHECK(SUCCEEDED(hr) && dcomp3, "QI(IDCompositionDevice3)");

    IDCompositionDevice *dcomp1 = NULL;
    hr = dcompDesktop->QueryInterface(kIID_IDCompositionDevice, (void **)&dcomp1);
    CHECK(SUCCEEDED(hr) && dcomp1, "QI(IDCompositionDevice)");

    IDCompositionTarget *target = NULL;
    hr = dcompDesktop->CreateTargetForHwnd(hwnd, TRUE, &target);
    CHECK(SUCCEEDED(hr) && target, "CreateTargetForHwnd");

    IDCompositionVisual2 *vis = NULL;
    hr = dcompDesktop->CreateVisual(&vis);
    CHECK(SUCCEEDED(hr) && vis, "CreateVisual");

    DXGI_SWAP_CHAIN_DESC1 scd = {};
    scd.Width = 320; scd.Height = 240;
    scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.Scaling = DXGI_SCALING_STRETCH;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
    scd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

    IDXGISwapChain1 *sc1 = NULL;
    hr = fac->CreateSwapChainForComposition(dev, &scd, NULL, &sc1);
    CHECK(SUCCEEDED(hr) && sc1, "CreateSwapChainForComposition");

    IDXGISwapChain3 *sc3 = NULL;
    hr = sc1->QueryInterface(kIID_IDXGISwapChain3, (void **)&sc3);
    CHECK(SUCCEEDED(hr) && sc3, "QI(IDXGISwapChain3)");

    HANDLE waitObj = sc3->GetFrameLatencyWaitableObject();
    CHECK(waitObj != NULL && WaitForSingleObject(waitObj, 100) == WAIT_OBJECT_0, "GetFrameLatencyWaitableObject signaled");
    CloseHandle(waitObj);

    ID3D11Texture2D *bb = NULL;
    hr = sc3->GetBuffer(0, kIID_ID3D11Texture2D, (void **)&bb);
    CHECK(SUCCEEDED(hr) && bb, "GetBuffer(0, ID3D11Texture2D)");

    ID3D11RenderTargetView *rtv = NULL;
    hr = dev->CreateRenderTargetView(bb, NULL, &rtv);
    CHECK(SUCCEEDED(hr) && rtv, "CreateRenderTargetView on GPU backbuffer");
    float color[4] = { 0.2f, 0.3f, 0.8f, 1.0f };
    ctx->ClearRenderTargetView(rtv, color);
    rtv->Release();
    bb->Release();

    hr = vis->SetContent(sc3);
    CHECK(SUCCEEDED(hr), "Visual::SetContent(swapChain)");
    hr = target->SetRoot(vis);
    CHECK(SUCCEEDED(hr), "Target::SetRoot(visual)");
    hr = dcompDesktop->Commit();
    CHECK(SUCCEEDED(hr), "DComp::Commit()");

    hr = sc3->Present(0, 0);
    CHECK(SUCCEEDED(hr), "SwapChain::Present(0, 0) GPU blit + hardware Present");

    hr = sc3->ResizeBuffers(2, 640, 480, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
    CHECK(SUCCEEDED(hr), "SwapChain::ResizeBuffers(640x480)");

    hr = sc3->Present(0, 0);
    CHECK(SUCCEEDED(hr), "SwapChain::Present after resize");

    sc3->Release(); sc1->Release();
    vis->Release(); target->Release();
    dcomp1->Release(); dcomp3->Release(); dcompDesktop->Release();
    dxgiDev->Release(); ctx->Release(); dev->Release();
    ad->Release(); fac->Release();
    DestroyWindow(hwnd);
    printf("ALL HARDWARE GPU + DCOMP + KXUSR TESTS PASSED!\n");
    return 0;
}
