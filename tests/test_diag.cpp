// Tests DiagTracer + VXKEX_GPUI_DIAG=1 opt-in runtime failure logging across
// kxcm2.dll, kxd2.dll, kxusr.dll, and kxcmsg.dll.
#include "../src/diag_tracer.hpp"
#include <stdio.h>

static int RunChildMode() {
    wchar_t selfPath[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH * 2);
    std::wstring dir = PeScanner::GetDirPartW(selfPath);

    // Allow KxCom.dll / KxDx.dll / KxUser.dll in VxKex\Kex64 to resolve
    SetDllDirectoryW(L"C:\\Program Files\\VxKex\\Kex64");

    // 1. kxcmsg.dll stub call
    HMODULE hCmsg = LoadLibraryW((dir + L"\\kxcmsg.dll").c_str());
    if (hCmsg) {
        struct DQOpts { DWORD a; int b; int c; };
        typedef HRESULT (WINAPI *PFN_CDQC)(DQOpts, void **);
        auto fn = (PFN_CDQC)(void *)GetProcAddress(hCmsg, "CreateDispatcherQueueController");
        if (fn) {
            void *ctrl = nullptr;
            DQOpts opts = { 12, 2, 0 };
            fn(opts, &ctrl);
        }
    }

    // 2. kxd2.dll DComp QI failure for a synthetic unsupported IID
    HMODULE hD2 = LoadLibraryW((dir + L"\\kxd2.dll").c_str());
    if (hD2) {
        typedef HRESULT (WINAPI *PFN_DComp3)(void *, REFIID, void **);
        auto fn = (PFN_DComp3)(void *)GetProcAddress(hD2, "DCompositionCreateDevice3");
        if (fn) {
            static const GUID kFakeIid = { 0x11223344, 0x5566, 0x7788, { 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01 } };
            void *out = nullptr;
            fn(nullptr, kFakeIid, &out);
        }
    }

    // 3. kxusr.dll CreateWindowExW failure
    HMODULE hUsr = LoadLibraryW((dir + L"\\kxusr.dll").c_str());
    if (hUsr) {
        typedef HWND (WINAPI *PFN_CWEW)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
        auto fn = (PFN_CWEW)(void *)GetProcAddress(hUsr, "CreateWindowExW");
        if (fn) {
            fn(0x00200000UL, L"NonExistentTestWindowClass_VxKexGpui", L"Test", WS_OVERLAPPEDWINDOW,
               0, 0, 100, 100, nullptr, nullptr, nullptr, nullptr);
        }
    }

    // 4. kxcm2.dll CoCreateInstance failure for an unregistered CLSID
    HMODULE hCm2 = LoadLibraryW((dir + L"\\kxcm2.dll").c_str());
    if (hCm2) {
        typedef HRESULT (WINAPI *PFN_CCI)(REFCLSID, void *, DWORD, REFIID, void **);
        typedef HRESULT (WINAPI *PFN_CoInit)(void *, DWORD);
        auto pInit = (PFN_CoInit)(void *)GetProcAddress(hCm2, "CoInitializeEx");
        auto pCci  = (PFN_CCI)(void *)GetProcAddress(hCm2, "CoCreateInstance");
        if (pInit) pInit(nullptr, 2 /*COINIT_APARTMENTTHREADED*/);
        if (pCci) {
            static const GUID kFakeClsid = { 0xDEADBEEF, 0x1234, 0x5678, { 0x90, 0xAB, 0xCD, 0xEF, 0x01, 0x23, 0x45, 0x67 } };
            static const GUID kIUnknown  = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };
            void *out = nullptr;
            pCci(kFakeClsid, nullptr, 1 /*CLSCTX_INPROC_SERVER*/, kIUnknown, &out);
        }
    }
    return 0;
}

int wmain(int argc, wchar_t **argv) {
#ifdef DIAG_CHILD_ONLY
    (void)argc; (void)argv;
    return RunChildMode();
#else
    if (argc >= 2 && _wcsicmp(argv[1], L"--child") == 0) {
        return RunChildMode();
    }

    // Launch self in --child mode? DiagTracer launches an exe without args, so
    // check for a second exe path argument (default: test_diag_child.exe in same dir).
    wchar_t selfPath[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, selfPath, MAX_PATH * 2);
    std::wstring dir = PeScanner::GetDirPartW(selfPath);
    std::wstring target = (argc >= 2) ? argv[1] : (dir + L"\\test_diag_child.exe");

    auto trace = DiagTracer::RunLaunchAndDiagnose(target, nullptr, 15000, [](const std::wstring &line) {
        wprintf(L"%ls\n", line.c_str());
    });

    bool sawCmsg = false, sawD2 = false, sawUsr = false, sawCm2 = false;
    for (const auto &f : trace.findings) {
        if (f.detail.find("kxcmsg") != std::string::npos) sawCmsg = true;
        if (f.detail.find("kxd2") != std::string::npos && f.detail.find("11223344-5566-7788-99AA-BBCCDDEEFF01") != std::string::npos) sawD2 = true;
        if (f.detail.find("kxusr") != std::string::npos && f.detail.find("0x00200000") != std::string::npos) sawUsr = true;
        if (f.detail.find("kxcm2") != std::string::npos && f.detail.find("DEADBEEF-1234-5678-90AB-CDEF01234567") != std::string::npos) sawCm2 = true;
    }

    printf("\n--- Verification Summary ---\n");
    printf("  kxcmsg stub trace  : %s\n", sawCmsg ? "PASS" : "FAIL");
    printf("  kxd2 QI IID trace  : %s\n", sawD2   ? "PASS" : "FAIL");
    printf("  kxusr HWND trace   : %s\n", sawUsr  ? "PASS" : "FAIL");
    printf("  kxcm2 CLSID trace  : %s\n", sawCm2  ? "PASS" : "FAIL");
    printf("  Loaded DLLs logged : %u\n", (unsigned)trace.loadedDlls.size());

    if (sawCmsg && sawD2 && sawUsr && sawCm2 && trace.HasProblems()) {
        printf("ALL RUNTIME DIAGNOSTIC TRACER TESTS PASSED!\n");
        return 0;
    }
    printf("FAILED!\n");
    printf("All debug lines (%u):\n", (unsigned)trace.allDebugLines.size());
    for (const auto &l : trace.allDebugLines) printf("  %s\n", l.c_str());
    printf("Loaded DLLs:\n");
    for (const auto &kv : trace.loadedDlls) printf("  %s\n", kv.second.c_str());
    return 1;
#endif
}
