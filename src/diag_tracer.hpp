///////////////////////////////////////////////////////////////////////////////
//
// diag_tracer.hpp - Native Win32 DEBUG_PROCESS runtime diagnostic tracer for
// VxKexGpuiSetup.exe on Windows 7 SP1 (x64).
//
// Launches a target executable with VXKEX_GPUI_DIAG=1 under DEBUG_PROCESS so
// both the main executable and any child processes are traced:
//   - Captures STATUS_DLL_NOT_FOUND (0xC0000135) & STATUS_ENTRYPOINT_NOT_FOUND
//     (0xC0000139) loader errors (including dynamic LoadLibrary failures)
//   - Captures unhandled crashes / exceptions resolved to module.dll+0xOFFSET
//   - Captures [vxkex-gpui] runtime COM / WinRT / DXGI / User32 / Crypt32
//     failure logs emitted by our extension DLLs when VXKEX_GPUI_DIAG=1
//   - Records all dynamically loaded DLL paths & file versions
//   - Cleanly detaches (DebugActiveProcessStop) if the user stops tracing
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#include "pe_scanner.hpp"
#include <functional>

namespace DiagTracer {

struct LoadedModule {
    ULONGLONG base = 0;
    DWORD sizeOfImage = 0;
    std::wstring path;
    std::wstring version;
};

struct ProcessRecord {
    DWORD pid = 0;
    HANDLE hProcess = nullptr;
    std::wstring imagePath;
    bool seenInitialBp = false;
    bool exited = false;
    DWORD exitCode = 0;
    std::vector<LoadedModule> modules;
    std::vector<std::string> recentDlls;
};

struct RuntimeFinding {
    std::string category; // "LOADER", "CRASH", "API_FAIL", "WARN", "STUB"
    std::string detail;
};

struct TraceReport {
    std::wstring targetPath;
    std::wstring launchError;
    bool detachedByUser = false;
    DWORD mainPid = 0;
    DWORD mainExitCode = 0;
    bool mainExited = false;
    std::vector<std::pair<std::string, DWORD>> processExits;
    std::vector<RuntimeFinding> findings;
    std::vector<std::string> allDebugLines;
    std::map<std::string, std::string> loadedDlls; // lower-case path -> "RealPath (vX.Y.Z.W)"

    bool HasProblems() const {
        if (!launchError.empty()) return true;
        for (const auto &f : findings) {
            if (f.category == "LOADER" || f.category == "CRASH" || f.category == "API_FAIL" || f.category == "WARN") {
                return true;
            }
        }
        if (mainExited && mainExitCode != 0 && mainExitCode != 0x40010004 /*DBG_TERMINATE_PROCESS*/) {
            return true;
        }
        return false;
    }
};

using LiveLogCallback = std::function<void(const std::wstring &)>;

static inline std::wstring StripNtPrefix(const std::wstring &p) {
    if (p.size() >= 4 && p.compare(0, 4, L"\\\\?\\") == 0) {
        if (p.size() >= 8 && _wcsnicmp(p.c_str(), L"\\\\?\\UNC\\", 8) == 0) {
            return L"\\\\" + p.substr(8);
        }
        return p.substr(4);
    }
    return p;
}

static inline std::wstring PathFromFileHandle(HANDLE hFile) {
    if (!hFile || hFile == INVALID_HANDLE_VALUE) return L"";
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetFinalPathNameByHandleW(hFile, buf, MAX_PATH * 2 - 1, FILE_NAME_NORMALIZED);
    if (n == 0 || n >= MAX_PATH * 2) return L"";
    return StripNtPrefix(std::wstring(buf, n));
}

static inline DWORD ReadRemoteSizeOfImage(HANDLE hProc, LPVOID base) {
    if (!hProc || !base) return 0;
    IMAGE_DOS_HEADER dos = {};
    SIZE_T got = 0;
    if (!ReadProcessMemory(hProc, base, &dos, sizeof(dos), &got) || got < sizeof(dos)) return 0;
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0 || dos.e_lfanew > 0x100000) return 0;

    BYTE ntBuf[256] = {};
    if (!ReadProcessMemory(hProc, (const BYTE *)base + dos.e_lfanew, ntBuf, sizeof(ntBuf), &got) || got < 0x60) return 0;
    if (*(const DWORD *)ntBuf != IMAGE_NT_SIGNATURE) return 0;
    WORD optMagic = *(const WORD *)(ntBuf + 24);
    if (optMagic == IMAGE_NT_OPTIONAL_HDR64_MAGIC || optMagic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        return *(const DWORD *)(ntBuf + 24 + 56); // SizeOfImage is at offset 56 in both PE32 and PE32+
    }
    return 0;
}

static inline std::string ResolveRemoteAddr(const ProcessRecord &pr, ULONGLONG addr) {
    for (const auto &m : pr.modules) {
        if (m.base != 0 && addr >= m.base) {
            ULONGLONG span = m.sizeOfImage ? (ULONGLONG)m.sizeOfImage : 0x10000ULL;
            if (addr < m.base + span) {
                char buf[384];
                std::string name = PeScanner::WideToUtf8(PeScanner::GetBaseNameW(m.path));
                if (name.empty()) name = "<module>";
                snprintf(buf, sizeof(buf), "%s+0x%llX", name.c_str(), (unsigned long long)(addr - m.base));
                return buf;
            }
        }
    }
    char buf[64];
    snprintf(buf, sizeof(buf), "0x%016llX", (unsigned long long)addr);
    return buf;
}

static inline const char *ExceptionCodeName(DWORD code) {
    switch (code) {
        case 0xC0000005UL: return "STATUS_ACCESS_VIOLATION";
        case 0xC000001DUL: return "STATUS_ILLEGAL_INSTRUCTION";
        case 0xC0000094UL: return "STATUS_INTEGER_DIVIDE_BY_ZERO";
        case 0xC00000FDUL: return "STATUS_STACK_OVERFLOW";
        case 0xC0000135UL: return "STATUS_DLL_NOT_FOUND";
        case 0xC0000139UL: return "STATUS_ENTRYPOINT_NOT_FOUND";
        case 0xC0000142UL: return "STATUS_DLL_INIT_FAILED";
        case 0xC0000409UL: return "STATUS_STACK_BUFFER_OVERRUN";
        case 0xC0000602UL: return "STATUS_FAIL_FAST_EXCEPTION";
        case 0x80000003UL: return "STATUS_BREAKPOINT";
        case 0xE06D7363UL: return "MSVC_CPP_EXCEPTION";
        default:           return "EXCEPTION";
    }
}

static inline std::vector<wchar_t> BuildDiagEnvironmentBlock() {
    std::vector<std::wstring> entries;
    LPWCH env = GetEnvironmentStringsW();
    if (env) {
        const wchar_t *p = env;
        while (*p) {
            size_t len = wcslen(p);
            if (_wcsnicmp(p, L"VXKEX_GPUI_DIAG=", 16) != 0) {
                entries.emplace_back(p, len);
            }
            p += len + 1;
        }
        FreeEnvironmentStringsW(env);
    }
    entries.emplace_back(L"VXKEX_GPUI_DIAG=1");

    // Windows requires CREATE_UNICODE_ENVIRONMENT blocks to be sorted
    // case-insensitively by variable name so RtlQueryEnvironmentVariable finds them.
    std::sort(entries.begin(), entries.end(), [](const std::wstring &a, const std::wstring &b) {
        size_t ea = a.find(L'=', (a.size() > 0 && a[0] == L'=') ? 1 : 0);
        size_t eb = b.find(L'=', (b.size() > 0 && b[0] == L'=') ? 1 : 0);
        std::wstring na = (ea == std::wstring::npos) ? a : a.substr(0, ea);
        std::wstring nb = (eb == std::wstring::npos) ? b : b.substr(0, eb);
        return _wcsicmp(na.c_str(), nb.c_str()) < 0;
    });

    std::vector<wchar_t> block;
    for (const auto &e : entries) {
        block.insert(block.end(), e.begin(), e.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

static inline std::string TrimDebugLine(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

static inline bool ContainsI(const std::string &hay, const char *needle) {
    std::string lh = PeScanner::ToLowerA(hay);
    std::string ln = PeScanner::ToLowerA(needle);
    return lh.find(ln) != std::string::npos;
}

static inline TraceReport RunLaunchAndDiagnose(
    const std::wstring &exePath,
    volatile LONG *pCancelFlag,
    DWORD timeoutMs,
    LiveLogCallback liveLog)
{
    TraceReport report;
    report.targetPath = exePath;

    auto emitLive = [&](const std::wstring &msg) {
        if (liveLog) liveLog(msg);
    };

    std::wstring workDir = PeScanner::GetDirPartW(exePath);
    std::wstring cmdLine = L"\"" + exePath + L"\"";
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');

    auto envBlock = BuildDiagEnvironmentBlock();

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};

    DWORD flags = DEBUG_PROCESS | CREATE_UNICODE_ENVIRONMENT;
    if (!CreateProcessW(
            exePath.c_str(),
            cmdBuf.data(),
            nullptr, nullptr, FALSE,
            flags,
            envBlock.data(),
            workDir.empty() ? nullptr : workDir.c_str(),
            &si, &pi)) {
        DWORD err = GetLastError();
        wchar_t buf[256];
        _snwprintf(buf, 256, L"CreateProcessW failed (err=%lu)", err);
        report.launchError = buf;
        emitLive(L"[DIAG] " + report.launchError);
        return report;
    }

    report.mainPid = pi.dwProcessId;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    DebugSetProcessKillOnExit(FALSE);

    emitLive(L"[DIAG] Launched under debugger (VXKEX_GPUI_DIAG=1). Close the app or click 'Stop Diagnosis' to finish.");

    std::map<DWORD, ProcessRecord> procs;
    DWORD startTick = GetTickCount();
    bool sawAnyProcess = false;

    while (true) {
        if (pCancelFlag && InterlockedCompareExchange(pCancelFlag, 0, 0) != 0) {
            report.detachedByUser = true;
            break;
        }
        if (timeoutMs > 0 && (GetTickCount() - startTick) >= timeoutMs) {
            report.detachedByUser = true;
            break;
        }

        DEBUG_EVENT ev = {};
        if (!WaitForDebugEvent(&ev, 100)) {
            if (sawAnyProcess && procs.empty()) break;
            continue;
        }

        DWORD continueStatus = DBG_CONTINUE;

        switch (ev.dwDebugEventCode) {
        case CREATE_PROCESS_DEBUG_EVENT: {
            sawAnyProcess = true;
            ProcessRecord pr;
            pr.pid = ev.dwProcessId;
            pr.hProcess = ev.u.CreateProcessInfo.hProcess;
            pr.imagePath = PathFromFileHandle(ev.u.CreateProcessInfo.hFile);
            if (ev.u.CreateProcessInfo.hFile) CloseHandle(ev.u.CreateProcessInfo.hFile);
            if (pr.imagePath.empty() && ev.dwProcessId == report.mainPid) pr.imagePath = exePath;

            LoadedModule mainMod;
            mainMod.base = (ULONGLONG)(ULONG_PTR)ev.u.CreateProcessInfo.lpBaseOfImage;
            mainMod.sizeOfImage = ReadRemoteSizeOfImage(pr.hProcess, ev.u.CreateProcessInfo.lpBaseOfImage);
            mainMod.path = pr.imagePath;
            mainMod.version = PeScanner::GetFileVersionStr(pr.imagePath);
            pr.modules.push_back(mainMod);

            procs[ev.dwProcessId] = pr;

            wchar_t msg[384];
            _snwprintf(msg, 384, L"[DIAG] Process started (PID %lu): %ls",
                ev.dwProcessId, PeScanner::GetBaseNameW(pr.imagePath).c_str());
            emitLive(msg);
            break;
        }

        case LOAD_DLL_DEBUG_EVENT: {
            auto it = procs.find(ev.dwProcessId);
            std::wstring path = PathFromFileHandle(ev.u.LoadDll.hFile);
            if (ev.u.LoadDll.hFile) CloseHandle(ev.u.LoadDll.hFile);
            if (it != procs.end()) {
                LoadedModule m;
                m.base = (ULONGLONG)(ULONG_PTR)ev.u.LoadDll.lpBaseOfDll;
                m.sizeOfImage = ReadRemoteSizeOfImage(it->second.hProcess, ev.u.LoadDll.lpBaseOfDll);
                m.path = path;
                m.version = path.empty() ? L"" : PeScanner::GetFileVersionStr(path);
                it->second.modules.push_back(m);

                if (!path.empty()) {
                    std::string pathUtf8 = PeScanner::WideToUtf8(path);
                    std::string lowerPath = PeScanner::ToLowerA(pathUtf8);
                    std::string verUtf8 = PeScanner::WideToUtf8(m.version);
                    if (report.loadedDlls.find(lowerPath) == report.loadedDlls.end()) {
                        report.loadedDlls[lowerPath] = pathUtf8 + " (v" + verUtf8 + ")";
                    }

                    std::string baseLower = PeScanner::ToLowerA(PeScanner::WideToUtf8(PeScanner::GetBaseNameW(path)));
                    it->second.recentDlls.push_back(baseLower);
                    if (it->second.recentDlls.size() > 8) it->second.recentDlls.erase(it->second.recentDlls.begin());

                    // Flag known-bad DWriteCore 1.x loaded from System32 instead of dwrw10.dll
                    if (baseLower == "dwrite.dll" && PeScanner::StartsWithA(verUtf8, "1.")) {
                        std::string warn = "Loaded DWriteCore " + verUtf8 + " (" + pathUtf8
                            + ") instead of VxKex dwrw10.dll — may crash on in-memory fonts; enable dwrite:dwrw10";
                        report.findings.push_back({ "WARN", warn });
                        emitLive(L"[DIAG] WARN: " + PeScanner::Utf8ToWide(warn));
                    }
                }
            }
            break;
        }

        case UNLOAD_DLL_DEBUG_EVENT: {
            auto it = procs.find(ev.dwProcessId);
            if (it != procs.end()) {
                ULONGLONG base = (ULONGLONG)(ULONG_PTR)ev.u.UnloadDll.lpBaseOfDll;
                auto &mods = it->second.modules;
                mods.erase(std::remove_if(mods.begin(), mods.end(),
                    [base](const LoadedModule &m) { return m.base == base; }), mods.end());
            }
            break;
        }

        case OUTPUT_DEBUG_STRING_EVENT: {
            auto it = procs.find(ev.dwProcessId);
            if (it != procs.end() && ev.u.DebugString.lpDebugStringData && ev.u.DebugString.nDebugStringLength > 0) {
                SIZE_T nChars = ev.u.DebugString.nDebugStringLength;
                if (nChars > 1024) nChars = 1024;
                std::string text;
                if (ev.u.DebugString.fUnicode) {
                    std::vector<wchar_t> wbuf(nChars + 1, 0);
                    SIZE_T got = 0;
                    if (ReadProcessMemory(it->second.hProcess, ev.u.DebugString.lpDebugStringData, wbuf.data(), nChars * sizeof(wchar_t), &got)) {
                        text = PeScanner::WideToUtf8(wbuf.data());
                    }
                } else {
                    std::vector<char> abuf(nChars + 1, 0);
                    SIZE_T got = 0;
                    if (ReadProcessMemory(it->second.hProcess, ev.u.DebugString.lpDebugStringData, abuf.data(), nChars, &got)) {
                        text = abuf.data();
                    }
                }
                text = TrimDebugLine(text);
                if (!text.empty()) {
                    if (report.allDebugLines.size() < 400) {
                        char pfx[32];
                        snprintf(pfx, sizeof(pfx), "[PID %lu] ", ev.dwProcessId);
                        report.allDebugLines.push_back(std::string(pfx) + text);
                    }
                    if (text.find("[vxkex-gpui]") != std::string::npos) {
                        bool isStub = (text.find("stub called") != std::string::npos);
                        report.findings.push_back({ isStub ? "STUB" : "API_FAIL", text });
                        emitLive(L"[DIAG] " + PeScanner::Utf8ToWide(text));
                    } else if (ContainsI(text, "entry point") || ContainsI(text, "not found") ||
                               ContainsI(text, "0x80040154") || ContainsI(text, "0x80004002") ||
                               ContainsI(text, "panic")) {
                        emitLive(L"[DIAG] dbg: " + PeScanner::Utf8ToWide(text));
                    }
                }
            }
            break;
        }

        case EXCEPTION_DEBUG_EVENT: {
            const auto &er = ev.u.Exception.ExceptionRecord;
            DWORD code = er.ExceptionCode;
            bool firstChance = (ev.u.Exception.dwFirstChance != 0);
            auto it = procs.find(ev.dwProcessId);

            if (code == EXCEPTION_BREAKPOINT && it != procs.end() && !it->second.seenInitialBp) {
                it->second.seenInitialBp = true;
                continueStatus = DBG_CONTINUE;
                break;
            }

            continueStatus = DBG_EXCEPTION_NOT_HANDLED;

            bool isLoaderError = (code == 0xC0000135UL || code == 0xC0000139UL || code == 0xC0000142UL);
            bool isFatalFastFail = (code == 0xC0000409UL || code == 0xC0000602UL);
            bool record = isLoaderError || !firstChance || isFatalFastFail;

            if (record && it != procs.end()) {
                std::string where = ResolveRemoteAddr(it->second, (ULONGLONG)(ULONG_PTR)er.ExceptionAddress);
                std::string procName = PeScanner::WideToUtf8(PeScanner::GetBaseNameW(it->second.imagePath));
                char detail[512];
                snprintf(detail, sizeof(detail),
                    "%s (0x%08lX) in %s (PID %lu) at %s [%s]",
                    ExceptionCodeName(code), code, procName.c_str(), ev.dwProcessId,
                    where.c_str(), firstChance ? "first-chance" : "UNHANDLED");
                std::string fullDetail = detail;
                if (isLoaderError && !it->second.recentDlls.empty()) {
                    fullDetail += " | recently loaded: ";
                    for (size_t i = 0; i < it->second.recentDlls.size(); ++i) {
                        if (i) fullDetail += ", ";
                        fullDetail += it->second.recentDlls[i];
                    }
                }
                report.findings.push_back({ isLoaderError ? "LOADER" : "CRASH", fullDetail });
                emitLive(L"[DIAG] " + PeScanner::Utf8ToWide(fullDetail));
            }
            break;
        }

        case EXIT_PROCESS_DEBUG_EVENT: {
            DWORD exitCode = ev.u.ExitProcess.dwExitCode;
            std::string procName = "process";
            auto it = procs.find(ev.dwProcessId);
            if (it != procs.end()) {
                procName = PeScanner::WideToUtf8(PeScanner::GetBaseNameW(it->second.imagePath));
                procs.erase(it);
            }
            report.processExits.push_back({ procName, exitCode });
            if (ev.dwProcessId == report.mainPid) {
                report.mainExited = true;
                report.mainExitCode = exitCode;
            }
            wchar_t msg[256];
            _snwprintf(msg, 256, L"[DIAG] Process exited (PID %lu, %ls): exit=0x%08lX",
                ev.dwProcessId, PeScanner::Utf8ToWide(procName).c_str(), exitCode);
            emitLive(msg);
            break;
        }

        default:
            break;
        }

        ContinueDebugEvent(ev.dwProcessId, ev.dwThreadId, continueStatus);

        if (sawAnyProcess && procs.empty()) break;
    }

    // Detach cleanly from any still-running processes
    if (!procs.empty()) {
        for (const auto &kv : procs) {
            DebugActiveProcessStop(kv.first);
        }
        emitLive(L"[DIAG] Detached from running process(es).");
    }

    return report;
}

static inline std::string FormatFullDiagnosticReport(
    const PeScanner::ScanReport &staticReport,
    const TraceReport &traceReport,
    const std::wstring &kex64Dir,
    const std::wstring &regRewriteEntries,
    DWORD regWinVerSpoof)
{
    std::string out;
    out += "================================================================\r\n";
    out += "       vxkex-gpui Full Static + Runtime Diagnostic Report       \r\n";
    out += "================================================================\r\n";
    out += "VxKex KEX_DllRewriteEntries: " + PeScanner::WideToUtf8(regRewriteEntries.empty() ? L"(not set)" : regRewriteEntries) + "\r\n";
    out += "VxKex KEX_WinVerSpoof      : " + std::to_string(regWinVerSpoof) + "\r\n\r\n";

    out += "--- [1] Static PE Import Scan (Target + Sibling Binaries) ---\r\n";
    out += PeScanner::FormatDiagnosticReport(staticReport, kex64Dir);
    out += "\r\n";

    out += "--- [2] Runtime Trace (DEBUG_PROCESS + VXKEX_GPUI_DIAG=1) ---\r\n";
    if (!traceReport.launchError.empty()) {
        out += "Launch Error: " + PeScanner::WideToUtf8(traceReport.launchError) + "\r\n";
    } else {
        out += "Trace Mode: " + std::string(traceReport.detachedByUser ? "Stopped/Detached by user" : "Ran to process exit") + "\r\n";
        if (!traceReport.processExits.empty()) {
            out += "Process Exit Codes:\r\n";
            for (const auto &pe : traceReport.processExits) {
                char buf[128];
                snprintf(buf, sizeof(buf), "  - %s : 0x%08lX (%lu)\r\n", pe.first.c_str(), pe.second, pe.second);
                out += buf;
            }
        }
        out += "\r\nRuntime Findings (" + std::to_string(traceReport.findings.size()) + "):\r\n";
        if (traceReport.findings.empty()) {
            out += "  (none detected during trace)\r\n";
        } else {
            for (const auto &f : traceReport.findings) {
                out += "  [" + f.category + "] " + f.detail + "\r\n";
            }
        }

        if (!traceReport.allDebugLines.empty()) {
            out += "\r\nCaptured Debug Output (" + std::to_string(traceReport.allDebugLines.size()) + " lines):\r\n";
            for (const auto &line : traceReport.allDebugLines) {
                out += "  " + line + "\r\n";
            }
        }

        if (!traceReport.loadedDlls.empty()) {
            out += "\r\nLoaded DLLs (" + std::to_string(traceReport.loadedDlls.size()) + "):\r\n";
            for (const auto &kv : traceReport.loadedDlls) {
                out += "  - " + kv.second + "\r\n";
            }
        }
    }

    out += "\r\n================================================================\r\n";
    if (staticReport.HasUnsupportedMissing() || traceReport.HasProblems()) {
        out += "Action: Please open an issue at https://github.com/Windroid234/vxkex-gpui/issues/new?template=missing-api.yml\r\n";
        out += "        and attach or paste this report.\r\n";
    } else {
        out += "Summary: No unsupported missing APIs or runtime failures detected.\r\n";
    }
    return out;
}

} // namespace DiagTracer
