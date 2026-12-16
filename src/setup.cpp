///////////////////////////////////////////////////////////////////////////////
//
// setup.cpp - Native Win32 x64 GUI & CLI manager for vxkex-gpui.
//
// Installs our Windows 7 GPUI extension DLLs into <VxKex>\Kex64 and manages
// per-application VxKex KEX_DllRewriteEntries cleanly for any executable
// (Zed, DiscordPhoenix, or any other GPUI / Rust app).
//
///////////////////////////////////////////////////////////////////////////////

#define _WIN32_WINNT 0x0601
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdarg.h>
#include <wchar.h>
#include <vector>
#include <string>
#include "pe_scanner.hpp"
#include "diag_tracer.hpp"

static const wchar_t *kGitHubRepoUrl = L"https://github.com/Windroid234/vxkex-gpui";

static const wchar_t *kDllNames[] = {
    L"kxgdi.dll",
    L"kxmmdev.dll",
    L"kxusr.dll",
    L"kxd2.dll",
    L"kxcm2.dll",
    L"kxcr2.dll",
    L"kxadv2.dll",
    L"kxcmsg.dll",
    L"kxmf.dll",
    L"kxk32.dll"
};
static const int kDllCount = (int)(sizeof(kDllNames) / sizeof(kDllNames[0]));

struct RewritePair {
    const wchar_t *key;
    const wchar_t *entry;
    bool isDwrite;
};

static const RewritePair kRewrites[] = {
    { L"gdi32",                L"gdi32:kxgdi",                false },
    { L"api-ms-win-dx-d3dkmt", L"api-ms-win-dx-d3dkmt:kxgdi", false },
    { L"mmdevapi",             L"mmdevapi:kxmmdev",           false },
    { L"user32",               L"user32:kxusr",               false },
    { L"dxgi",                 L"dxgi:kxd2",                  false },
    { L"dcomp",                L"dcomp:kxd2",                 false },
    { L"ole32",                L"ole32:kxcm2",                false },
    { L"combase",              L"combase:kxcm2",              false },
    { L"crypt32",              L"crypt32:kxcr2",              false },
    { L"advapi32",             L"advapi32:kxadv2",            false },
    { L"coremessaging",        L"coremessaging:kxcmsg",       false },
    { L"mfplat",               L"mfplat:kxmf",                false },
    { L"kernel32",             L"kernel32:kxk32",             false },
    { L"dwrite",               L"dwrite:dwrw10",              true  }
};
static const int kRewriteCount = (int)(sizeof(kRewrites) / sizeof(kRewrites[0]));

static const wchar_t *kIfeoRoot = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options";
static const wchar_t *kVxKexKey = L"SOFTWARE\\VXsoft\\VxKex";

// Control IDs
enum {
    IDC_STATUS_LABEL   = 101,
    IDC_LISTVIEW       = 102,
    IDC_BTN_ADD        = 103,
    IDC_BTN_AUTODETECT = 104,
    IDC_BTN_REMOVEITEM = 105,
    IDC_CHK_DWRITE     = 106,
    IDC_CHK_WIN10      = 107,
    IDC_BTN_APPLY_SEL  = 108,
    IDC_BTN_APPLY_ALL  = 109,
    IDC_BTN_UNAPPLY    = 110,
    IDC_BTN_UNINSTALL  = 111,
    IDC_LOG_EDIT       = 112,
    IDC_BTN_SCAN       = 113,
    IDC_BTN_DIAG       = 114
};

#define WM_DIAG_LOG   (WM_APP + 1)
#define WM_DIAG_DONE  (WM_APP + 2)

// App state
static HWND gHwnd = nullptr;
static HWND gStatusLabel = nullptr;
static HWND gListView = nullptr;
static HWND gChkDwrite = nullptr;
static HWND gChkWin10 = nullptr;
static HWND gLogEdit = nullptr;
static HWND gBtnDiag = nullptr;
static HFONT gUiFont = nullptr;
static HFONT gMonoFont = nullptr;
static HANDLE gDiagThread = nullptr;
static volatile LONG gDiagCancel = 0;
static bool gDiagRunning = false;

static std::wstring gAppDir;
static std::wstring gKexDir;
static std::wstring gKex64Dir;
static bool gHasDwrw10 = false;
static std::vector<std::wstring> gPrograms;
static bool gCliMode = false;

///////////////////////////////////////////////////////////////////////////////
// String / Path / Registry helpers
///////////////////////////////////////////////////////////////////////////////

static bool EqualsI(const std::wstring &a, const std::wstring &b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

static std::wstring Trim(const std::wstring &s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'\r' || s[a] == L'\n')) ++a;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t' || s[b - 1] == L'\r' || s[b - 1] == L'\n')) --b;
    return s.substr(a, b - a);
}

static bool FileExists(const std::wstring &path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static bool DirExists(const std::wstring &path) {
    DWORD a = GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::wstring NormalizePath(const std::wstring &path) {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetFullPathNameW(path.c_str(), MAX_PATH * 2, buf, nullptr);
    return (n > 0 && n < MAX_PATH * 2) ? std::wstring(buf) : path;
}

static std::wstring GetFileNamePart(const std::wstring &path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

static std::wstring GetDirPart(const std::wstring &path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : path.substr(0, pos);
}

static bool ReadRegString(HKEY root, const wchar_t *subKey, const wchar_t *valName, std::wstring &out) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS) return false;
    DWORD type = 0, cb = 0;
    LONG r = RegQueryValueExW(h, valName, nullptr, &type, nullptr, &cb);
    if (r != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || cb == 0) {
        RegCloseKey(h);
        return false;
    }
    std::vector<wchar_t> buf(cb / sizeof(wchar_t) + 2, 0);
    r = RegQueryValueExW(h, valName, nullptr, &type, (LPBYTE)buf.data(), &cb);
    RegCloseKey(h);
    if (r != ERROR_SUCCESS) return false;
    out = buf.data();
    return true;
}

static bool ReadRegDword(HKEY root, const wchar_t *subKey, const wchar_t *valName, DWORD &out) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_READ | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS) return false;
    DWORD type = 0, cb = sizeof(DWORD);
    LONG r = RegQueryValueExW(h, valName, nullptr, &type, (LPBYTE)&out, &cb);
    RegCloseKey(h);
    return r == ERROR_SUCCESS && type == REG_DWORD;
}

static bool WriteRegString(HKEY root, const wchar_t *subKey, const wchar_t *valName, const std::wstring &val) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_WRITE | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS) return false;
    DWORD cb = (DWORD)((val.size() + 1) * sizeof(wchar_t));
    LONG r = RegSetValueExW(h, valName, 0, REG_SZ, (const BYTE *)val.c_str(), cb);
    RegCloseKey(h);
    return r == ERROR_SUCCESS;
}

static bool WriteRegDword(HKEY root, const wchar_t *subKey, const wchar_t *valName, DWORD val) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(root, subKey, 0, KEY_WRITE | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS) return false;
    LONG r = RegSetValueExW(h, valName, 0, REG_DWORD, (const BYTE *)&val, sizeof(DWORD));
    RegCloseKey(h);
    return r == ERROR_SUCCESS;
}

static void AppendLog(const wchar_t *fmt, ...) {
    wchar_t buf[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(buf, 2040, fmt, ap);
    va_end(ap);
    buf[2040] = 0;

    if (gCliMode || !gLogEdit) {
        wprintf(L"%ls\n", buf);
        return;
    }

    std::wstring line = buf;
    line += L"\r\n";
    int len = GetWindowTextLengthW(gLogEdit);
    SendMessageW(gLogEdit, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageW(gLogEdit, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
}

///////////////////////////////////////////////////////////////////////////////
// VxKex IFEO Inspection & Modification
///////////////////////////////////////////////////////////////////////////////

static bool IsOurRewriteKey(const std::wstring &key) {
    for (int i = 0; i < kRewriteCount; ++i) {
        if (_wcsicmp(key.c_str(), kRewrites[i].key) == 0) return true;
    }
    return false;
}

static std::vector<std::wstring> SplitPipe(const std::wstring &s) {
    std::vector<std::wstring> res;
    size_t start = 0;
    while (start <= s.size()) {
        size_t pos = s.find(L'|', start);
        std::wstring part = (pos == std::wstring::npos) ? s.substr(start) : s.substr(start, pos - start);
        part = Trim(part);
        if (!part.empty()) res.push_back(part);
        if (pos == std::wstring::npos) break;
        start = pos + 1;
    }
    return res;
}

static std::wstring JoinPipe(const std::vector<std::wstring> &parts) {
    std::wstring out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out += L"|";
        out += parts[i];
    }
    return out;
}

static bool HasOurRewrites(const std::wstring &rewriteVal) {
    auto parts = SplitPipe(rewriteVal);
    bool hasDx2 = false, hasUsr = false;
    for (const auto &p : parts) {
        if (_wcsicmp(p.c_str(), L"dxgi:kxd2") == 0) hasDx2 = true;
        if (_wcsicmp(p.c_str(), L"user32:kxusr") == 0) hasUsr = true;
    }
    return hasDx2 && hasUsr;
}

// Finds HKLM\...\IFEO\<exeName>\<VxKex_*> matching FilterFullPath == exePath
static bool FindVxKexFilterSubkey(const std::wstring &exePath, std::wstring &outSubkey) {
    std::wstring exeName = GetFileNamePart(exePath);
    std::wstring basePath = std::wstring(kIfeoRoot) + L"\\" + exeName;

    HKEY hBase = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, basePath.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hBase) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t subName[256];
    for (DWORD i = 0; ; ++i) {
        DWORD cch = 256;
        if (RegEnumKeyExW(hBase, i, subName, &cch, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        std::wstring candidate = basePath + L"\\" + subName;
        std::wstring filterPath;
        if (ReadRegString(HKEY_LOCAL_MACHINE, candidate.c_str(), L"FilterFullPath", filterPath)) {
            if (EqualsI(NormalizePath(filterPath), NormalizePath(exePath))) {
                RegCloseKey(hBase);
                outSubkey = candidate;
                return true;
            }
        }
    }

    RegCloseKey(hBase);
    return false;
}

static std::wstring GetAppStatus(const std::wstring &exePath) {
    std::wstring subkey;
    if (!FindVxKexFilterSubkey(exePath, subkey)) {
        return L"Not configured";
    }
    std::wstring rw;
    ReadRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_DllRewriteEntries", rw);
    if (HasOurRewrites(rw)) {
        return L"Applied";
    }
    return L"VxKex only";
}

static bool RunKexCfgEnable(const std::wstring &exePath) {
    std::wstring kexCfg = gKexDir + L"\\KexCfg.exe";
    if (!FileExists(kexCfg)) {
        AppendLog(L"[ERR] KexCfg.exe not found at %ls", kexCfg.c_str());
        return false;
    }

    std::wstring cmd = L"\"" + kexCfg + L"\" /EXE:\"" + exePath + L"\" /ENABLE:1";
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(0);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        AppendLog(L"[ERR] Failed to launch KexCfg.exe (err=%lu)", GetLastError());
        return false;
    }

    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (exitCode != 0) {
        AppendLog(L"[WARN] KexCfg.exe exited with code %lu", exitCode);
    }
    return true;
}

static bool DeployExtensionDlls() {
    if (gKex64Dir.empty() || !DirExists(gKex64Dir)) {
        AppendLog(L"[ERR] VxKex Kex64 folder not found. Install i486/VxKex 1.2.0+ first.");
        return false;
    }

    int copied = 0;
    for (int i = 0; i < kDllCount; ++i) {
        std::wstring src = gAppDir + L"\\" + kDllNames[i];
        if (!FileExists(src)) {
            // Also check out\x64 next to exe in case user ran from repo root
            std::wstring alt = gAppDir + L"\\out\\x64\\" + kDllNames[i];
            if (FileExists(alt)) src = alt;
        }
        if (!FileExists(src)) {
            AppendLog(L"[ERR] Missing %ls next to setup executable!", kDllNames[i]);
            return false;
        }
        std::wstring dst = gKex64Dir + L"\\" + kDllNames[i];
        if (!CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
            DWORD err = GetLastError();
            if (err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED) {
                // If already deployed and locked by a running app, try rename-aside trick
                std::wstring oldDst = dst + L".old";
                DeleteFileW(oldDst.c_str());
                if (MoveFileW(dst.c_str(), oldDst.c_str()) && CopyFileW(src.c_str(), dst.c_str(), FALSE)) {
                    MoveFileExW(oldDst.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
                    AppendLog(L"[OK] Updated in-use %ls -> %ls", kDllNames[i], dst.c_str());
                    ++copied;
                    continue;
                }
            }
            AppendLog(L"[ERR] Failed to copy %ls -> %ls (err=%lu). Close running GPUI apps first.", kDllNames[i], dst.c_str(), err);
            return false;
        }
        ++copied;
    }
    AppendLog(L"[OK] Deployed %d extension DLLs to %ls", copied, gKex64Dir.c_str());
    return true;
}

static bool ApplyToExe(const std::wstring &exePath, bool useDwrite, bool spoofWin10) {
    std::wstring norm = NormalizePath(exePath);
    std::wstring subkey;
    if (!FindVxKexFilterSubkey(norm, subkey)) {
        AppendLog(L"[INFO] Enabling VxKex for %ls ...", norm.c_str());
        if (!RunKexCfgEnable(norm)) return false;
        if (!FindVxKexFilterSubkey(norm, subkey)) {
            AppendLog(L"[ERR] Could not find VxKex IFEO subkey after KexCfg for %ls", norm.c_str());
            return false;
        }
    }

    // Merge KEX_DllRewriteEntries
    std::wstring curRw;
    ReadRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_DllRewriteEntries", curRw);
    std::vector<std::wstring> kept;
    for (const auto &entry : SplitPipe(curRw)) {
        size_t colon = entry.find(L':');
        std::wstring key = (colon == std::wstring::npos) ? entry : Trim(entry.substr(0, colon));
        if (!IsOurRewriteKey(key)) {
            kept.push_back(entry);
        }
    }
    for (int i = 0; i < kRewriteCount; ++i) {
        if (kRewrites[i].isDwrite && !useDwrite) continue;
        kept.push_back(kRewrites[i].entry);
    }
    std::wstring newRw = JoinPipe(kept);
    if (!WriteRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_DllRewriteEntries", newRw)) {
        AppendLog(L"[ERR] Failed to write KEX_DllRewriteEntries for %ls", norm.c_str());
        return false;
    }

    // Optional Win10 version spoof (only set if currently 0 so we don't overwrite Win11/custom)
    if (spoofWin10) {
        DWORD curSpoof = 0;
        ReadRegDword(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_WinVerSpoof", curSpoof);
        if (curSpoof == 0) {
            WriteRegDword(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_WinVerSpoof", 4 /*Win10*/);
        }
    }

    // Clean stale kxgdildr.dll from VerifierDlls if present
    std::wstring vdlls;
    if (ReadRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"VerifierDlls", vdlls)) {
        if (wcsstr(vdlls.c_str(), L"kxgdildr.dll") || wcsstr(vdlls.c_str(), L"KxGdiLdr.dll")) {
            std::wstring cleaned;
            size_t pos = 0;
            while (pos < vdlls.size()) {
                while (pos < vdlls.size() && vdlls[pos] == L' ') ++pos;
                size_t end = pos;
                while (end < vdlls.size() && vdlls[end] != L' ') ++end;
                std::wstring tok = vdlls.substr(pos, end - pos);
                if (!tok.empty() && _wcsicmp(tok.c_str(), L"kxgdildr.dll") != 0) {
                    if (!cleaned.empty()) cleaned += L" ";
                    cleaned += tok;
                }
                pos = end;
            }
            if (!cleaned.empty()) WriteRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"VerifierDlls", cleaned);
        }
    }

    AppendLog(L"[OK] Applied GPUI extensions to %ls", norm.c_str());
    return true;
}

static std::wstring UrlEncodeQueryComponent(const std::wstring &w) {
    std::string utf8 = PeScanner::WideToUtf8(w);
    std::wstring out;
    const wchar_t *hex = L"0123456789ABCDEF";
    for (unsigned char c : utf8) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((wchar_t)c);
        } else if (c == ' ') {
            out.push_back(L'+');
        } else {
            out.push_back(L'%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

static bool WriteTextFileUtf8(const std::wstring &path, const std::string &content) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, content.data(), (DWORD)content.size(), &written, nullptr);
    CloseHandle(h);
    return ok && written == content.size();
}

static void RunImportScanAndReport(const std::wstring &exePath, bool useDwrite, bool interactivePrompt) {
    std::wstring norm = NormalizePath(exePath);
    AppendLog(L"[SCAN] Checking PE imports for %ls (+ sibling binaries in app folder) ...", GetFileNamePart(norm).c_str());

    auto report = PeScanner::ScanExecutableWithSiblings(norm, gKex64Dir, useDwrite, gAppDir);
    if (!report.parseError.empty()) {
        AppendLog(L"[SCAN] Error: %ls", report.parseError.c_str());
        return;
    }

    if (!report.HasAnyMissing()) {
        AppendLog(L"[SCAN] OK: All %d imports across %d binary/binaries resolved cleanly!",
            report.totalImportsChecked, report.binariesScanned);
        return;
    }

    // Log details into Activity Log
    for (const auto &d : report.missingDlls) {
        std::wstring wd = PeScanner::Utf8ToWide(d.dll);
        std::wstring wh = PeScanner::Utf8ToWide(d.hint);
        std::wstring ws = (report.binariesScanned > 1 && !d.sourceBinary.empty())
            ? (L"[" + PeScanner::Utf8ToWide(d.sourceBinary) + L"] ") : L"";
        AppendLog(L"[SCAN] %lsMissing DLL: %ls%ls -> %ls",
            ws.c_str(), wd.c_str(), d.delayLoad ? L" (optional delay-load)" : L"", wh.c_str());
    }
    for (const auto &a : report.missingApis) {
        std::wstring wd = PeScanner::Utf8ToWide(a.dll);
        std::wstring wf = PeScanner::Utf8ToWide(a.func);
        std::wstring wr = PeScanner::Utf8ToWide(a.resolvedDll);
        std::wstring ws = (report.binariesScanned > 1 && !a.sourceBinary.empty())
            ? (L"[" + PeScanner::Utf8ToWide(a.sourceBinary) + L"] ") : L"";
        AppendLog(L"[SCAN] %lsMissing API: %ls!%ls (via %ls)%ls",
            ws.c_str(), wd.c_str(), wf.c_str(), wr.c_str(), a.delayLoad ? L" (optional delay-load)" : L"");
    }

    if (!report.HasUnsupportedMissing()) {
        AppendLog(L"[SCAN] All required static OS APIs resolved across %d binary/binaries (see notes above).", report.binariesScanned);
        return;
    }

    // Unsupported missing APIs detected -> save diagnostic log and prompt to open a GitHub Issue
    std::wstring logPath = gAppDir + L"\\vxkex-gpui-missing-apis.log";
    std::string diagText = PeScanner::FormatDiagnosticReport(report, gKex64Dir);
    bool saved = WriteTextFileUtf8(logPath, diagText);
    if (!saved) {
        wchar_t tmpDir[MAX_PATH] = {};
        if (GetTempPathW(MAX_PATH, tmpDir) > 0) {
            logPath = std::wstring(tmpDir) + L"vxkex-gpui-missing-apis.log";
            saved = WriteTextFileUtf8(logPath, diagText);
        }
    }
    if (saved) {
        AppendLog(L"[SCAN] Diagnostic report saved to: %ls", logPath.c_str());
    }
    AppendLog(L"[SCAN] Please open a GitHub issue with this log at %ls/issues/new?template=missing-api.yml", kGitHubRepoUrl);

    if (interactivePrompt && !gCliMode && gHwnd) {
        std::wstring summary = L"Missing Windows APIs were detected in:\n" + norm + L"\n\n";
        int shown = 0;
        int totalUnsupported = 0;
        for (const auto &d : report.missingDlls) {
            if (!d.isRedist && !d.delayLoad) {
                ++totalUnsupported;
                if (shown < 8) {
                    summary += L"  - Missing DLL: " + PeScanner::Utf8ToWide(d.dll) + L"\n";
                    ++shown;
                }
            }
        }
        for (const auto &a : report.missingApis) {
            if (!a.delayLoad) {
                ++totalUnsupported;
                if (shown < 10) {
                    summary += L"  - " + PeScanner::Utf8ToWide(a.dll) + L"!" + PeScanner::Utf8ToWide(a.func) + L"\n";
                    ++shown;
                }
            }
        }
        if (totalUnsupported > shown) {
            wchar_t moreBuf[64];
            _snwprintf(moreBuf, 64, L"  ... and %d more (see log file)\n", totalUnsupported - shown);
            summary += moreBuf;
        }
        summary += L"\nThese APIs are not yet provided by VxKex or vxkex-gpui.\n";
        if (saved) {
            summary += L"A diagnostic report has been saved to:\n" + logPath + L"\n\n";
        }
        summary += L"Would you like to open a GitHub issue and view the log file so you can attach/paste it?";

        if (MessageBoxW(gHwnd, summary.c_str(), L"Missing APIs Detected - Report on GitHub", MB_YESNO | MB_ICONWARNING) == IDYES) {
            std::wstring exeName = UrlEncodeQueryComponent(GetFileNamePart(norm));
            std::wstring issueUrl = std::wstring(kGitHubRepoUrl)
                + L"/issues/new?template=missing-api.yml&title=Missing+API+report:+" + exeName;
            ShellExecuteW(gHwnd, L"open", issueUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            if (saved) {
                ShellExecuteW(gHwnd, L"open", L"notepad.exe", (L"\"" + logPath + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
            }
        }
    }
}

struct DiagThreadArgs {
    std::wstring exePath;
    bool useDwrite = true;
};

struct DiagDonePayload {
    std::wstring exePath;
    std::wstring logPath;
    bool logSaved = false;
    PeScanner::ScanReport staticReport;
    DiagTracer::TraceReport traceReport;
};

static std::wstring SaveDiagnosticLog(const std::wstring &fileName, const std::string &content, bool &savedOut) {
    std::wstring logPath = gAppDir + L"\\" + fileName;
    savedOut = WriteTextFileUtf8(logPath, content);
    if (!savedOut) {
        wchar_t tmpDir[MAX_PATH] = {};
        if (GetTempPathW(MAX_PATH, tmpDir) > 0) {
            logPath = std::wstring(tmpDir) + fileName;
            savedOut = WriteTextFileUtf8(logPath, content);
        }
    }
    return logPath;
}

static void ReadTargetVxKexConfig(const std::wstring &normExe, std::wstring &rwOut, DWORD &spoofOut) {
    rwOut.clear();
    spoofOut = 0;
    std::wstring subkey;
    if (FindVxKexFilterSubkey(normExe, subkey)) {
        ReadRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_DllRewriteEntries", rwOut);
        ReadRegDword(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_WinVerSpoof", spoofOut);
    }
}

static DWORD WINAPI DiagWorkerThread(LPVOID lpParam) {
    DiagThreadArgs *args = (DiagThreadArgs *)lpParam;
    std::wstring norm = NormalizePath(args->exePath);
    bool useDwrite = args->useDwrite;
    delete args;

    auto postLog = [](const std::wstring &line) {
        if (gHwnd) PostMessageW(gHwnd, WM_DIAG_LOG, 0, (LPARAM)new std::wstring(line));
    };

    postLog(L"[DIAG] Running static PE scan on " + GetFileNamePart(norm) + L" + sibling binaries...");
    auto staticRep = PeScanner::ScanExecutableWithSiblings(norm, gKex64Dir, useDwrite, gAppDir);

    auto traceRep = DiagTracer::RunLaunchAndDiagnose(norm, &gDiagCancel, 0, postLog);

    std::wstring rw;
    DWORD spoof = 0;
    ReadTargetVxKexConfig(norm, rw, spoof);
    std::string fullText = DiagTracer::FormatFullDiagnosticReport(staticRep, traceRep, gKex64Dir, rw, spoof);

    auto *done = new DiagDonePayload();
    done->exePath = norm;
    done->staticReport = std::move(staticRep);
    done->traceReport = std::move(traceRep);
    done->logPath = SaveDiagnosticLog(L"vxkex-gpui-diag.log", fullText, done->logSaved);

    if (gHwnd) PostMessageW(gHwnd, WM_DIAG_DONE, 0, (LPARAM)done);
    else delete done;
    return 0;
}

static int RunCliDiagnose(const std::wstring &exePath, DWORD timeoutSec) {
    std::wstring norm = NormalizePath(exePath);
    AppendLog(L"[DIAG] Running static PE scan + runtime diagnosis on %ls (timeout=%lus)...", norm.c_str(), timeoutSec);

    auto staticRep = PeScanner::ScanExecutableWithSiblings(norm, gKex64Dir, gHasDwrw10, gAppDir);
    auto traceRep = DiagTracer::RunLaunchAndDiagnose(norm, nullptr, timeoutSec * 1000, [](const std::wstring &line) {
        AppendLog(L"%ls", line.c_str());
    });

    std::wstring rw;
    DWORD spoof = 0;
    ReadTargetVxKexConfig(norm, rw, spoof);
    std::string fullText = DiagTracer::FormatFullDiagnosticReport(staticRep, traceRep, gKex64Dir, rw, spoof);

    bool saved = false;
    std::wstring logPath = SaveDiagnosticLog(L"vxkex-gpui-diag.log", fullText, saved);
    if (saved) AppendLog(L"[DIAG] Full diagnostic report saved to: %ls", logPath.c_str());

    bool problems = staticRep.HasUnsupportedMissing() || traceRep.HasProblems();
    if (problems) {
        AppendLog(L"[DIAG] Issues detected! Please open a GitHub issue with this log at %ls/issues/new?template=missing-api.yml", kGitHubRepoUrl);
        return 2;
    }
    AppendLog(L"[DIAG] No unsupported APIs or runtime failures detected.");
    return 0;
}

static bool UnapplyFromExe(const std::wstring &exePath) {
    std::wstring norm = NormalizePath(exePath);
    std::wstring subkey;
    if (!FindVxKexFilterSubkey(norm, subkey)) {
        AppendLog(L"[INFO] No VxKex entry found for %ls", norm.c_str());
        return true;
    }

    std::wstring curRw;
    ReadRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_DllRewriteEntries", curRw);
    std::vector<std::wstring> kept;
    for (const auto &entry : SplitPipe(curRw)) {
        size_t colon = entry.find(L':');
        std::wstring key = (colon == std::wstring::npos) ? entry : Trim(entry.substr(0, colon));
        if (!IsOurRewriteKey(key)) {
            kept.push_back(entry);
        }
    }

    if (!WriteRegString(HKEY_LOCAL_MACHINE, subkey.c_str(), L"KEX_DllRewriteEntries", JoinPipe(kept))) {
        AppendLog(L"[ERR] Failed to update KEX_DllRewriteEntries for %ls", norm.c_str());
        return false;
    }

    AppendLog(L"[OK] Removed GPUI rewrite entries from %ls", norm.c_str());
    return true;
}

static void UninstallAll() {
    HKEY hRoot = nullptr;
    int cleaned = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoRoot, 0, KEY_READ | KEY_WOW64_64KEY, &hRoot) == ERROR_SUCCESS) {
        wchar_t exeName[256];
        for (DWORD i = 0; ; ++i) {
            DWORD cch = 256;
            if (RegEnumKeyExW(hRoot, i, exeName, &cch, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            std::wstring exeKey = std::wstring(kIfeoRoot) + L"\\" + exeName;
            HKEY hExe = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, exeKey.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hExe) != ERROR_SUCCESS) continue;
            wchar_t subName[256];
            for (DWORD j = 0; ; ++j) {
                DWORD scch = 256;
                if (RegEnumKeyExW(hExe, j, subName, &scch, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                std::wstring fullSub = exeKey + L"\\" + subName;
                std::wstring rw;
                if (ReadRegString(HKEY_LOCAL_MACHINE, fullSub.c_str(), L"KEX_DllRewriteEntries", rw) && HasOurRewrites(rw)) {
                    std::wstring fp;
                    ReadRegString(HKEY_LOCAL_MACHINE, fullSub.c_str(), L"FilterFullPath", fp);
                    UnapplyFromExe(fp);
                    ++cleaned;
                }
            }
            RegCloseKey(hExe);
        }
        RegCloseKey(hRoot);
    }

    int deleted = 0;
    if (!gKex64Dir.empty()) {
        for (int i = 0; i < kDllCount; ++i) {
            std::wstring dst = gKex64Dir + L"\\" + kDllNames[i];
            if (FileExists(dst)) {
                if (DeleteFileW(dst.c_str())) ++deleted;
                else AppendLog(L"[WARN] Could not delete %ls (in use?)", dst.c_str());
            }
        }
    }
    AppendLog(L"[OK] Uninstall complete: cleaned %d app(s), deleted %d DLL(s) from Kex64.", cleaned, deleted);
}

///////////////////////////////////////////////////////////////////////////////
// Program Discovery & List Management
///////////////////////////////////////////////////////////////////////////////

static void AddProgramUnique(const std::wstring &path) {
    if (path.empty()) return;
    std::wstring norm = NormalizePath(path);
    for (const auto &p : gPrograms) {
        if (EqualsI(p, norm)) return;
    }
    gPrograms.push_back(norm);
}

static void AutoDetectPrograms() {
    // 1. All existing IFEO entries that already have our rewrites
    HKEY hRoot = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kIfeoRoot, 0, KEY_READ | KEY_WOW64_64KEY, &hRoot) == ERROR_SUCCESS) {
        wchar_t exeName[256];
        for (DWORD i = 0; ; ++i) {
            DWORD cch = 256;
            if (RegEnumKeyExW(hRoot, i, exeName, &cch, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            std::wstring exeKey = std::wstring(kIfeoRoot) + L"\\" + exeName;
            HKEY hExe = nullptr;
            if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, exeKey.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hExe) != ERROR_SUCCESS) continue;
            wchar_t subName[256];
            for (DWORD j = 0; ; ++j) {
                DWORD scch = 256;
                if (RegEnumKeyExW(hExe, j, subName, &scch, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
                std::wstring fullSub = exeKey + L"\\" + subName;
                std::wstring rw, fp;
                if (ReadRegString(HKEY_LOCAL_MACHINE, fullSub.c_str(), L"KEX_DllRewriteEntries", rw) &&
                    HasOurRewrites(rw) &&
                    ReadRegString(HKEY_LOCAL_MACHINE, fullSub.c_str(), L"FilterFullPath", fp)) {
                    AddProgramUnique(fp);
                }
            }
            RegCloseKey(hExe);
        }
        RegCloseKey(hRoot);
    }

    // 2. Common GPUI install paths (Zed & DiscordPhoenix)
    wchar_t localApp[MAX_PATH] = {};
    wchar_t progFiles[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", localApp, MAX_PATH);
    GetEnvironmentVariableW(L"ProgramFiles", progFiles, MAX_PATH);

    std::wstring la = localApp;
    std::wstring pf = progFiles;

    std::wstring candidates[] = {
        la + L"\\Programs\\Zed\\Zed.exe",
        la + L"\\Zed\\Zed.exe",
        pf + L"\\Zed\\Zed.exe",
        la + L"\\DiscordPhoenix\\app\\Discord.exe",
        la + L"\\DiscordPhoenix\\app\\DiscordSystemHelper.exe",
        la + L"\\DiscordPhoenix\\app\\Discord Helper (Crash Handler).exe",
        la + L"\\DiscordPhoenix\\app\\discord_media.exe",
        la + L"\\DiscordPhoenix\\app\\video-codec-probe.exe"
    };

    for (const auto &c : candidates) {
        if (FileExists(c)) AddProgramUnique(c);
    }
}

static void RefreshEnvironment() {
    wchar_t exePath[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, exePath, MAX_PATH * 2);
    gAppDir = GetDirPart(exePath);

    gKexDir.clear();
    gKex64Dir.clear();
    gHasDwrw10 = false;

    if (ReadRegString(HKEY_LOCAL_MACHINE, kVxKexKey, L"KexDir", gKexDir)) {
        gKex64Dir = gKexDir + L"\\Kex64";
        gHasDwrw10 = FileExists(gKex64Dir + L"\\dwrw10.dll");
    }

    int foundDlls = 0;
    for (int i = 0; i < kDllCount; ++i) {
        if (FileExists(gAppDir + L"\\" + kDllNames[i]) || FileExists(gAppDir + L"\\out\\x64\\" + kDllNames[i])) {
            ++foundDlls;
        }
    }

    if (gStatusLabel) {
        wchar_t status[512];
        if (gKexDir.empty()) {
            _snwprintf(status, 512, L"VxKex: NOT FOUND (install i486/VxKex 1.2.0+)  |  Local DLLs: %d/%d", foundDlls, kDllCount);
        } else {
            _snwprintf(status, 512, L"VxKex: %ls  |  dwrw10.dll: %ls  |  Extension DLLs ready: %d/%d",
                gKex64Dir.c_str(), gHasDwrw10 ? L"Present" : L"Missing", foundDlls, kDllCount);
        }
        SetWindowTextW(gStatusLabel, status);
    }
    if (gChkDwrite) {
        SendMessageW(gChkDwrite, BM_SETCHECK, gHasDwrw10 ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(gChkDwrite, gHasDwrw10 ? TRUE : FALSE);
    }
}

static void RefreshListView() {
    if (!gListView) return;
    int sel = ListView_GetNextItem(gListView, -1, LVNI_SELECTED);
    ListView_DeleteAllItems(gListView);

    for (size_t i = 0; i < gPrograms.size(); ++i) {
        std::wstring st = GetAppStatus(gPrograms[i]);
        LVITEMW item;
        memset(&item, 0, sizeof(item));
        item.mask = LVIF_TEXT;
        item.iItem = (int)i;
        item.iSubItem = 0;
        item.pszText = (LPWSTR)st.c_str();
        ListView_InsertItem(gListView, &item);
        ListView_SetItemText(gListView, (int)i, 1, (LPWSTR)gPrograms[i].c_str());
    }

    if (sel >= 0 && sel < (int)gPrograms.size()) {
        ListView_SetItemState(gListView, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
}

static void BrowseAndAddExe() {
    wchar_t fileBuf[MAX_PATH * 2] = {};
    OPENFILENAMEW ofn;
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = gHwnd;
    ofn.lpstrFilter = L"Programs (*.exe)\0*.exe\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH * 2;
    ofn.lpstrTitle = L"Select a GPUI / Rust Application (.exe)";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;

    if (GetOpenFileNameW(&ofn)) {
        AddProgramUnique(fileBuf);
        RefreshListView();
        int idx = (int)gPrograms.size() - 1;
        ListView_SetItemState(gListView, idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        AppendLog(L"[INFO] Added %ls", fileBuf);
    }
}

///////////////////////////////////////////////////////////////////////////////
// Main Window Procedure
///////////////////////////////////////////////////////////////////////////////

static void SetFont(HWND h, HFONT f) {
    SendMessageW(h, WM_SETFONT, (WPARAM)f, TRUE);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE: {
        gHwnd = hwnd;

        NONCLIENTMETRICSW ncm;
        memset(&ncm, 0, sizeof(ncm));
        ncm.cbSize = sizeof(ncm);
        if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
            gUiFont = CreateFontIndirectW(&ncm.lfMessageFont);
        } else {
            gUiFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        }
        gMonoFont = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            FIXED_PITCH | FF_MODERN, L"Consolas");

        // Status label
        gStatusLabel = CreateWindowExW(0, L"STATIC", L"Checking VxKex...",
            WS_CHILD | WS_VISIBLE | SS_LEFT, 14, 12, 650, 20, hwnd, (HMENU)IDC_STATUS_LABEL, nullptr, nullptr);
        SetFont(gStatusLabel, gUiFont);

        HWND lblApps = CreateWindowExW(0, L"STATIC", L"Target Applications (add Zed.exe, Discord.exe, or any GPUI app):",
            WS_CHILD | WS_VISIBLE, 14, 38, 500, 18, hwnd, nullptr, nullptr, nullptr);
        SetFont(lblApps, gUiFont);

        // ListView
        gListView = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            14, 58, 650, 170, hwnd, (HMENU)IDC_LISTVIEW, nullptr, nullptr);
        ListView_SetExtendedListViewStyle(gListView, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);
        SetFont(gListView, gUiFont);

        LVCOLUMNW col;
        memset(&col, 0, sizeof(col));
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.pszText = (LPWSTR)L"Status";
        col.cx = 110;
        ListView_InsertColumn(gListView, 0, &col);
        col.pszText = (LPWSTR)L"Executable Path";
        col.cx = 515;
        ListView_InsertColumn(gListView, 1, &col);

        // List management buttons
        HWND bAdd = CreateWindowExW(0, L"BUTTON", L"Add .exe...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            14, 236, 95, 26, hwnd, (HMENU)IDC_BTN_ADD, nullptr, nullptr);
        HWND bAuto = CreateWindowExW(0, L"BUTTON", L"Auto-Detect", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            115, 236, 95, 26, hwnd, (HMENU)IDC_BTN_AUTODETECT, nullptr, nullptr);
        HWND bRem = CreateWindowExW(0, L"BUTTON", L"Remove", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            216, 236, 80, 26, hwnd, (HMENU)IDC_BTN_REMOVEITEM, nullptr, nullptr);
        HWND bScan = CreateWindowExW(0, L"BUTTON", L"Scan APIs", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            396, 236, 112, 26, hwnd, (HMENU)IDC_BTN_SCAN, nullptr, nullptr);
        gBtnDiag = CreateWindowExW(0, L"BUTTON", L"Launch && Diagnose", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            514, 236, 150, 26, hwnd, (HMENU)IDC_BTN_DIAG, nullptr, nullptr);
        SetFont(bAdd, gUiFont); SetFont(bAuto, gUiFont); SetFont(bRem, gUiFont);
        SetFont(bScan, gUiFont); SetFont(gBtnDiag, gUiFont);

        // Checkboxes
        gChkDwrite = CreateWindowExW(0, L"BUTTON", L"Use Win10 DirectWrite (dwrite:dwrw10)",
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 14, 272, 290, 20, hwnd, (HMENU)IDC_CHK_DWRITE, nullptr, nullptr);
        gChkWin10 = CreateWindowExW(0, L"BUTTON", L"Spoof Windows 10 version (if unset)",
            WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 320, 272, 290, 20, hwnd, (HMENU)IDC_CHK_WIN10, nullptr, nullptr);
        SetFont(gChkDwrite, gUiFont);
        SetFont(gChkWin10, gUiFont);
        SendMessageW(gChkWin10, BM_SETCHECK, BST_CHECKED, 0);

        // Action buttons
        HWND bApplySel = CreateWindowExW(0, L"BUTTON", L"Apply to Selected", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
            14, 300, 145, 30, hwnd, (HMENU)IDC_BTN_APPLY_SEL, nullptr, nullptr);
        HWND bApplyAll = CreateWindowExW(0, L"BUTTON", L"Apply to All", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            167, 300, 125, 30, hwnd, (HMENU)IDC_BTN_APPLY_ALL, nullptr, nullptr);
        HWND bUnapply = CreateWindowExW(0, L"BUTTON", L"Unapply Selected", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            300, 300, 135, 30, hwnd, (HMENU)IDC_BTN_UNAPPLY, nullptr, nullptr);
        HWND bUninst = CreateWindowExW(0, L"BUTTON", L"Uninstall All DLLs", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            519, 300, 145, 30, hwnd, (HMENU)IDC_BTN_UNINSTALL, nullptr, nullptr);
        SetFont(bApplySel, gUiFont); SetFont(bApplyAll, gUiFont);
        SetFont(bUnapply, gUiFont);  SetFont(bUninst, gUiFont);

        // Log output
        HWND lblLog = CreateWindowExW(0, L"STATIC", L"Activity Log:",
            WS_CHILD | WS_VISIBLE, 14, 338, 120, 18, hwnd, nullptr, nullptr, nullptr);
        SetFont(lblLog, gUiFont);

        gLogEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
            WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY,
            14, 358, 650, 128, hwnd, (HMENU)IDC_LOG_EDIT, nullptr, nullptr);
        SetFont(gLogEdit, gMonoFont);

        RefreshEnvironment();
        AutoDetectPrograms();
        RefreshListView();
        AppendLog(L"Ready. Select an app (or click 'Add .exe...') and click 'Apply to Selected'.");
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        bool useDwrite = (SendMessageW(gChkDwrite, BM_GETCHECK, 0, 0) == BST_CHECKED);
        bool spoofWin10 = (SendMessageW(gChkWin10, BM_GETCHECK, 0, 0) == BST_CHECKED);

        if (id == IDC_BTN_ADD) {
            BrowseAndAddExe();
        } else if (id == IDC_BTN_AUTODETECT) {
            AutoDetectPrograms();
            RefreshEnvironment();
            RefreshListView();
            AppendLog(L"[INFO] Auto-detect complete (%u app(s) listed).", (unsigned)gPrograms.size());
        } else if (id == IDC_BTN_REMOVEITEM) {
            int sel = ListView_GetNextItem(gListView, -1, LVNI_SELECTED);
            if (sel >= 0 && sel < (int)gPrograms.size()) {
                gPrograms.erase(gPrograms.begin() + sel);
                RefreshListView();
            }
        } else if (id == IDC_BTN_SCAN) {
            int sel = ListView_GetNextItem(gListView, -1, LVNI_SELECTED);
            if (sel < 0 || sel >= (int)gPrograms.size()) {
                MessageBoxW(hwnd, L"Please select an application in the list first (or click 'Add .exe...').", L"VxKex GPUI Setup", MB_ICONINFORMATION);
                break;
            }
            RunImportScanAndReport(gPrograms[sel], useDwrite, true);
        } else if (id == IDC_BTN_DIAG) {
            if (gDiagRunning) {
                InterlockedExchange(&gDiagCancel, 1);
                EnableWindow(gBtnDiag, FALSE);
                SetWindowTextW(gBtnDiag, L"Stopping...");
                break;
            }
            int sel = ListView_GetNextItem(gListView, -1, LVNI_SELECTED);
            if (sel < 0 || sel >= (int)gPrograms.size()) {
                MessageBoxW(hwnd, L"Please select an application in the list first (or click 'Add .exe...').", L"VxKex GPUI Setup", MB_ICONINFORMATION);
                break;
            }
            InterlockedExchange(&gDiagCancel, 0);
            gDiagRunning = true;
            SetWindowTextW(gBtnDiag, L"Stop Diagnosis");
            auto *args = new DiagThreadArgs{ gPrograms[sel], useDwrite };
            gDiagThread = CreateThread(nullptr, 0, DiagWorkerThread, args, 0, nullptr);
            if (!gDiagThread) {
                delete args;
                gDiagRunning = false;
                SetWindowTextW(gBtnDiag, L"Launch && Diagnose");
                AppendLog(L"[ERR] Could not start diagnostic thread.");
            }
        } else if (id == IDC_BTN_APPLY_SEL) {
            int sel = ListView_GetNextItem(gListView, -1, LVNI_SELECTED);
            if (sel < 0 || sel >= (int)gPrograms.size()) {
                MessageBoxW(hwnd, L"Please select an application in the list first (or click 'Add .exe...').", L"VxKex GPUI Setup", MB_ICONINFORMATION);
                break;
            }
            if (DeployExtensionDlls()) {
                if (ApplyToExe(gPrograms[sel], useDwrite, spoofWin10)) {
                    RunImportScanAndReport(gPrograms[sel], useDwrite, true);
                }
            }
            RefreshListView();
        } else if (id == IDC_BTN_APPLY_ALL) {
            if (gPrograms.empty()) {
                MessageBoxW(hwnd, L"No applications in the list. Click 'Add .exe...' first.", L"VxKex GPUI Setup", MB_ICONINFORMATION);
                break;
            }
            if (DeployExtensionDlls()) {
                for (const auto &p : gPrograms) {
                    if (ApplyToExe(p, useDwrite, spoofWin10)) {
                        RunImportScanAndReport(p, useDwrite, true);
                    }
                }
            }
            RefreshListView();
        } else if (id == IDC_BTN_UNAPPLY) {
            int sel = ListView_GetNextItem(gListView, -1, LVNI_SELECTED);
            if (sel < 0 || sel >= (int)gPrograms.size()) {
                MessageBoxW(hwnd, L"Please select an application in the list first.", L"VxKex GPUI Setup", MB_ICONINFORMATION);
                break;
            }
            UnapplyFromExe(gPrograms[sel]);
            RefreshListView();
        } else if (id == IDC_BTN_UNINSTALL) {
            if (MessageBoxW(hwnd, L"Remove GPUI rewrite entries from all apps and delete the custom extension DLLs from VxKex\\Kex64?",
                            L"Confirm Uninstall", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                UninstallAll();
                RefreshListView();
            }
        }
        return 0;
    }

    case WM_DIAG_LOG: {
        std::wstring *line = (std::wstring *)lParam;
        if (line) {
            AppendLog(L"%ls", line->c_str());
            delete line;
        }
        return 0;
    }

    case WM_DIAG_DONE: {
        DiagDonePayload *done = (DiagDonePayload *)lParam;
        if (gDiagThread) {
            WaitForSingleObject(gDiagThread, 2000);
            CloseHandle(gDiagThread);
            gDiagThread = nullptr;
        }
        gDiagRunning = false;
        if (gBtnDiag) {
            SetWindowTextW(gBtnDiag, L"Launch && Diagnose");
            EnableWindow(gBtnDiag, TRUE);
        }
        if (done) {
            if (done->logSaved) {
                AppendLog(L"[DIAG] Full diagnostic report saved to: %ls", done->logPath.c_str());
            }
            bool problems = done->staticReport.HasUnsupportedMissing() || done->traceReport.HasProblems();
            if (problems) {
                std::wstring msg = L"Diagnostic issues were detected while running:\n" + done->exePath + L"\n\n";
                int shown = 0;
                for (const auto &d : done->staticReport.missingDlls) {
                    if (!d.isRedist && !d.delayLoad && shown < 5) {
                        msg += L"  [STATIC] Missing DLL: " + PeScanner::Utf8ToWide(d.dll) + L"\n";
                        ++shown;
                    }
                }
                for (const auto &a : done->staticReport.missingApis) {
                    if (!a.delayLoad && shown < 6) {
                        msg += L"  [STATIC] Missing API: " + PeScanner::Utf8ToWide(a.dll) + L"!" + PeScanner::Utf8ToWide(a.func) + L"\n";
                        ++shown;
                    }
                }
                for (const auto &f : done->traceReport.findings) {
                    if (f.category != "STUB" && shown < 10) {
                        msg += L"  [" + PeScanner::Utf8ToWide(f.category) + L"] " + PeScanner::Utf8ToWide(f.detail) + L"\n";
                        ++shown;
                    }
                }
                if (shown == 0 && done->traceReport.mainExited && done->traceReport.mainExitCode != 0) {
                    wchar_t eb[96];
                    _snwprintf(eb, 96, L"  [EXIT] Process exited with code 0x%08lX\n", done->traceReport.mainExitCode);
                    msg += eb;
                }
                if (done->logSaved) {
                    msg += L"\nFull diagnostic report (static + runtime + loaded DLLs) saved to:\n" + done->logPath + L"\n\n";
                }
                msg += L"Would you like to open a GitHub issue and view the log file so you can attach/paste it?";

                if (MessageBoxW(hwnd, msg.c_str(), L"Diagnostic Issues Detected - Report on GitHub", MB_YESNO | MB_ICONWARNING) == IDYES) {
                    std::wstring exeName = UrlEncodeQueryComponent(GetFileNamePart(done->exePath));
                    std::wstring issueUrl = std::wstring(kGitHubRepoUrl)
                        + L"/issues/new?template=missing-api.yml&title=Compatibility+report:+" + exeName;
                    ShellExecuteW(hwnd, L"open", issueUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    if (done->logSaved) {
                        ShellExecuteW(hwnd, L"open", L"notepad.exe", (L"\"" + done->logPath + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
                    }
                }
            } else {
                AppendLog(L"[DIAG] Diagnosis finished with no compatibility failures detected.");
            }
            delete done;
        }
        return 0;
    }

    case WM_DESTROY:
        if (gDiagRunning && gDiagThread) {
            InterlockedExchange(&gDiagCancel, 1);
            WaitForSingleObject(gDiagThread, 3000);
            CloseHandle(gDiagThread);
            gDiagThread = nullptr;
            gDiagRunning = false;
        }
        if (gUiFont) DeleteObject(gUiFont);
        if (gMonoFont) DeleteObject(gMonoFont);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

///////////////////////////////////////////////////////////////////////////////
// Entry Point (supports both GUI and CLI flags)
///////////////////////////////////////////////////////////////////////////////

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int nCmdShow) {
    SetProcessDPIAware();

    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc >= 2) {
        gCliMode = true;
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            freopen("CONOUT$", "w", stdout);
            freopen("CONOUT$", "w", stderr);
        }
        RefreshEnvironment();

        std::wstring cmd = argv[1];
        int rc = 0;
        if (_wcsicmp(cmd.c_str(), L"/apply") == 0 && argc >= 3) {
            if (!DeployExtensionDlls()) rc = 1;
            else {
                for (int i = 2; i < argc; ++i) {
                    if (!ApplyToExe(argv[i], gHasDwrw10, true)) rc = 1;
                    else RunImportScanAndReport(argv[i], gHasDwrw10, false);
                }
            }
        } else if (_wcsicmp(cmd.c_str(), L"/scan") == 0 && argc >= 3) {
            for (int i = 2; i < argc; ++i) {
                RunImportScanAndReport(argv[i], gHasDwrw10, false);
            }
        } else if (_wcsicmp(cmd.c_str(), L"/diagnose") == 0 && argc >= 3) {
            DWORD timeoutSec = (argc >= 4) ? (DWORD)_wtoi(argv[3]) : 0;
            rc = RunCliDiagnose(argv[2], timeoutSec);
        } else if (_wcsicmp(cmd.c_str(), L"/remove") == 0 && argc >= 3) {
            for (int i = 2; i < argc; ++i) {
                if (!UnapplyFromExe(argv[i])) rc = 1;
            }
        } else if (_wcsicmp(cmd.c_str(), L"/uninstall-all") == 0) {
            UninstallAll();
        } else if (_wcsicmp(cmd.c_str(), L"/status") == 0) {
            AppendLog(L"VxKex Kex64: %ls (dwrw10=%ls)", gKex64Dir.c_str(), gHasDwrw10 ? L"yes" : L"no");
            AutoDetectPrograms();
            for (const auto &p : gPrograms) {
                AppendLog(L"  [%ls] %ls", GetAppStatus(p).c_str(), p.c_str());
            }
        } else {
            AppendLog(L"Usage: VxKexGpuiSetup.exe [/apply <exe> ...] [/scan <exe> ...] [/diagnose <exe> [timeout_sec]] [/remove <exe> ...] [/uninstall-all] [/status]");
            rc = 1;
        }
        LocalFree(argv);
        return rc;
    }
    if (argv) LocalFree(argv);

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"VxKexGpuiSetupWnd";
    RegisterClassExW(&wc);

    RECT rc = { 0, 0, 678, 500 };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    int x = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    HWND hwnd = CreateWindowExW(0, L"VxKexGpuiSetupWnd", L"VxKex GPUI Extensions Setup (Windows 7 x64)",
        style, x, y, w, h, nullptr, nullptr, hInst, nullptr);
    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
