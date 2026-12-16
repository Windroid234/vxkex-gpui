///////////////////////////////////////////////////////////////////////////////
//
// pe_scanner.hpp - Fast PE64 import & recursive export-forwarder scanner for
// Windows 7 + i486/VxKex + vxkex-gpui.
//
// Scans a target executable (normal + delay-load imports) and resolves every
// imported DLL & function through:
//   1. vxkex-gpui rewrites (kxgdi, kxmmdev, kxusr, kxd2, kxcm2, kxcr2, kxadv2,
//      kxcmsg, dwrw10)
//   2. i486/VxKex built-in rewrites (KxBase, KxNt, KxUser, KxDx, KxCom,
//      KxCryp, KxNet, KxAdvapi, KxCrt, KxSChanl, Kx, ucrtbase, xinput1_3, etc.)
//   3. Target app directory, VxKex\Kex64, and System32
//   4. Recursive PE export forwarders (e.g. kxgdi!Foo -> gdi32.Foo) so dead
//      forwarders pointing to missing Win7 functions are accurately caught!
//
///////////////////////////////////////////////////////////////////////////////

#pragma once

#define _WIN32_WINNT 0x0601
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <algorithm>

namespace PeScanner {

struct MissingApi {
    std::string dll;
    std::string resolvedDll;
    std::string func;
    bool delayLoad;
    std::string sourceBinary;
};

struct MissingDll {
    std::string dll;
    std::string hint;
    bool delayLoad;
    bool isRedist;
    std::string sourceBinary;
};

struct ScanReport {
    std::wstring targetPath;
    bool isPe64 = false;
    std::wstring parseError;
    std::vector<MissingDll> missingDlls;
    std::vector<MissingApi> missingApis;
    int totalImportsChecked = 0;
    int binariesScanned = 1;

    bool HasUnsupportedMissing() const {
        for (const auto &a : missingApis) {
            if (!a.delayLoad) return true;
        }
        for (const auto &d : missingDlls) {
            if (!d.isRedist && !d.delayLoad) return true;
        }
        return false;
    }

    bool HasAnyMissing() const {
        return !missingApis.empty() || !missingDlls.empty();
    }
};

static inline std::string ToLowerA(std::string s) {
    for (char &c : s) {
        if (c >= 'A' && c <= 'Z') c = (char)(c + ('a' - 'A'));
    }
    return s;
}

static inline std::wstring Utf8ToWide(const std::string &s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    std::wstring out(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n);
    return out;
}

static inline std::string WideToUtf8(const std::wstring &s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), &out[0], n, nullptr, nullptr);
    return out;
}

static inline std::wstring GetDirPartW(const std::wstring &path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : path.substr(0, pos);
}

static inline bool FileExistsW(const std::wstring &p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static inline bool StartsWithA(const std::string &s, const char *prefix) {
    size_t n = strlen(prefix);
    return s.size() >= n && memcmp(s.c_str(), prefix, n) == 0;
}

static inline std::string StripDllExt(const std::string &dllLower) {
    if (dllLower.size() > 4 && dllLower.substr(dllLower.size() - 4) == ".dll") {
        return dllLower.substr(0, dllLower.size() - 4);
    }
    return dllLower;
}

struct MappedFile {
    HANDLE hFile = INVALID_HANDLE_VALUE;
    HANDLE hMap = nullptr;
    const BYTE *base = nullptr;
    size_t size = 0;

    bool Open(const std::wstring &path) {
        hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hFile == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER li;
        if (!GetFileSizeEx(hFile, &li) || li.QuadPart < 0x100) { Close(); return false; }
        size = (size_t)li.QuadPart;
        hMap = CreateFileMappingW(hFile, nullptr, PAGE_READONLY, 0, 0, nullptr);
        if (!hMap) { Close(); return false; }
        base = (const BYTE *)MapViewOfFile(hMap, FILE_MAP_READ, 0, 0, 0);
        if (!base) { Close(); return false; }
        return true;
    }

    void Close() {
        if (base) { UnmapViewOfFile(base); base = nullptr; }
        if (hMap) { CloseHandle(hMap); hMap = nullptr; }
        if (hFile != INVALID_HANDLE_VALUE) { CloseHandle(hFile); hFile = INVALID_HANDLE_VALUE; }
        size = 0;
    }
    ~MappedFile() { Close(); }
};

struct PeView {
    const BYTE *base = nullptr;
    size_t size = 0;
    bool is64 = false;
    WORD numSec = 0;
    const IMAGE_SECTION_HEADER *secs = nullptr;
    const IMAGE_DATA_DIRECTORY *dataDirs = nullptr;
    DWORD numDataDirs = 0;

    bool Parse(const BYTE *b, size_t sz) {
        base = b; size = sz;
        if (sz < sizeof(IMAGE_DOS_HEADER)) return false;
        auto *dos = (const IMAGE_DOS_HEADER *)b;
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
        if (dos->e_lfanew <= 0 || (size_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS64) > sz) return false;
        auto *nt = (const IMAGE_NT_HEADERS64 *)(b + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return false;
        WORD magic = nt->OptionalHeader.Magic;
        if (magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
            is64 = true;
            dataDirs = nt->OptionalHeader.DataDirectory;
            numDataDirs = nt->OptionalHeader.NumberOfRvaAndSizes;
        } else if (magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
            is64 = false;
            auto *nt32 = (const IMAGE_NT_HEADERS32 *)(b + dos->e_lfanew);
            dataDirs = nt32->OptionalHeader.DataDirectory;
            numDataDirs = nt32->OptionalHeader.NumberOfRvaAndSizes;
        } else {
            return false;
        }
        numSec = nt->FileHeader.NumberOfSections;
        size_t secOff = (size_t)dos->e_lfanew + 4 + sizeof(IMAGE_FILE_HEADER) + nt->FileHeader.SizeOfOptionalHeader;
        if (secOff + (size_t)numSec * sizeof(IMAGE_SECTION_HEADER) > sz) return false;
        secs = (const IMAGE_SECTION_HEADER *)(b + secOff);
        return true;
    }

    size_t RvaToOff(DWORD rva) const {
        for (WORD i = 0; i < numSec; ++i) {
            DWORD va = secs[i].VirtualAddress;
            DWORD vs = secs[i].Misc.VirtualSize;
            DWORD rs = secs[i].SizeOfRawData;
            DWORD span = (vs > rs) ? vs : rs;
            if (rva >= va && rva < va + span) {
                size_t off = (size_t)secs[i].PointerToRawData + (size_t)(rva - va);
                return (off < size) ? off : 0;
            }
        }
        return 0;
    }

    std::string ReadCStrAtOff(size_t off) const {
        if (off == 0 || off >= size) return "";
        size_t end = off;
        while (end < size && end - off < 512 && base[end] != 0) ++end;
        return std::string((const char *)(base + off), end - off);
    }

    std::string ReadCStrAtRva(DWORD rva) const {
        return ReadCStrAtOff(RvaToOff(rva));
    }
};

struct ExportInfo {
    bool isForwarder = false;
    std::string forwardTarget; // "dll.func"
};

struct DllExportTable {
    bool loaded = false;
    std::wstring diskPath;
    std::map<std::string, ExportInfo> byName; // lower-case name -> info
};

class Resolver {
    std::wstring appDir_;
    std::wstring kex64Dir_;
    std::wstring bundledDir_;
    std::wstring sys32Dir_;
    bool useDwrite_;
    std::map<std::wstring, DllExportTable> cache_;

    // Maps an imported DLL (lowercase, without .dll) to candidate replacement DLL names
    // in priority order, matching our vxkex-gpui + i486/VxKex rewrite rules.
    std::vector<std::string> MapDllCandidates(const std::string &dllLower, bool allowRewrite) const {
        std::string stem = StripDllExt(dllLower);
        std::vector<std::string> out;

        if (allowRewrite) {
            // 1. vxkex-gpui extensions
            if (stem == "gdi32" || StartsWithA(stem, "api-ms-win-dx-d3dkmt")) {
                out.push_back("kxgdi.dll");
            } else if (stem == "mmdevapi") {
                out.push_back("kxmmdev.dll");
            } else if (stem == "user32") {
                out.push_back("kxusr.dll");
            } else if (stem == "dxgi" || stem == "dcomp") {
                out.push_back("kxd2.dll");
            } else if (stem == "ole32" || stem == "combase" ||
                       StartsWithA(stem, "api-ms-win-core-com") ||
                       StartsWithA(stem, "api-ms-win-core-winrt")) {
                out.push_back("kxcm2.dll");
            } else if (stem == "crypt32") {
                out.push_back("kxcr2.dll");
            } else if (stem == "advapi32" || stem == "sechost") {
                out.push_back("kxadv2.dll");
            } else if (stem == "coremessaging") {
                out.push_back("kxcmsg.dll");
            } else if (stem == "mfplat") {
                out.push_back("kxmf.dll");
            } else if (stem == "dwrite" && useDwrite_) {
                out.push_back("dwrw10.dll");
            }
            // 2. i486/VxKex built-in rewrites
            else if (stem == "kernel32" || stem == "kernelbase" || stem == "cfgmgr32" ||
                     StartsWithA(stem, "api-ms-win-core-")) {
                if (stem == "kernel32") out.push_back("kxk32.dll");
                out.push_back("kxbase.dll");
                out.push_back("kxnt.dll");
            } else if (stem == "ntdll") {
                out.push_back("kxnt.dll");
            } else if (stem == "bcrypt" || stem == "bcryptprimitives" || stem == "ncrypt") {
                out.push_back("kxcryp.dll");
            } else if (stem == "ws2_32" || stem == "winhttp" || stem == "dnsapi") {
                out.push_back("kxnet.dll");
            } else if (stem == "msvcrt") {
                out.push_back("kxcrt.dll");
            } else if (stem == "secur32" || stem == "schannel" || stem == "sspicli" || stem == "security") {
                out.push_back("kxschanl.dll");
            } else if (stem == "shcore" || stem == "gamemode" || stem == "gamingtcui" ||
                       StartsWithA(stem, "api-ms-win-shcore-")) {
                out.push_back("kxuser.dll");
            } else if (stem == "powrprof" || stem == "wtsapi32" || stem == "userenv" ||
                       stem == "version" || stem == "imm32" || stem == "uiautomationcore" ||
                       stem == "wldp" || stem == "tbs" || stem == "bluetoothapis") {
                out.push_back("kx.dll");
            } else if (stem == "xinput1_4") {
                out.push_back("xinput1_3.dll");
            } else if (stem == "xaudio2_8") {
                out.push_back("xaudio2_9.dll");
            } else if (StartsWithA(stem, "api-ms-win-crt-")) {
                out.push_back("ucrtbase.dll");
            } else if (stem == "icu" || stem == "icuin" || stem == "icuuc") {
                out.push_back("icu.dll");
            } else if (StartsWithA(stem, "api-ms-win-appmodel-") || StartsWithA(stem, "api-ms-win-base-")) {
                out.push_back("kxbase.dll");
            } else if (StartsWithA(stem, "api-ms-win-security-")) {
                out.push_back("kxadv2.dll");
                out.push_back("kxbase.dll");
            }
        }

        // Always allow falling back to the original DLL name if it's a real file (not api-ms-win-*)
        if (!StartsWithA(stem, "api-ms-win-") && !StartsWithA(stem, "ext-ms-win-")) {
            std::string orig = dllLower;
            if (orig.find('.') == std::string::npos) orig += ".dll";
            out.push_back(orig);
        }
        return out;
    }

    std::wstring LocateDll(const std::string &dllName, bool preferKex) const {
        std::wstring wname = Utf8ToWide(dllName);
        if (wname.find(L'.') == std::wstring::npos) wname += L".dll";

        std::vector<std::wstring> dirs;
        if (preferKex) {
            if (!bundledDir_.empty()) dirs.push_back(bundledDir_);
            if (!kex64Dir_.empty()) dirs.push_back(kex64Dir_);
            if (!appDir_.empty()) dirs.push_back(appDir_);
            dirs.push_back(sys32Dir_);
        } else {
            if (!appDir_.empty()) dirs.push_back(appDir_);
            if (!kex64Dir_.empty()) dirs.push_back(kex64Dir_);
            dirs.push_back(sys32Dir_);
        }

        for (const auto &d : dirs) {
            std::wstring full = d + L"\\" + wname;
            if (FileExistsW(full)) return full;
        }
        return L"";
    }

    const DllExportTable &LoadExports(const std::wstring &fullPath) {
        std::wstring key = fullPath;
        for (wchar_t &c : key) if (c >= L'A' && c <= L'Z') c = (wchar_t)(c + (L'a' - L'A'));

        auto it = cache_.find(key);
        if (it != cache_.end()) return it->second;

        DllExportTable tbl;
        tbl.diskPath = fullPath;
        MappedFile mf;
        PeView pe;
        if (mf.Open(fullPath) && pe.Parse(mf.base, mf.size) && pe.numDataDirs > IMAGE_DIRECTORY_ENTRY_EXPORT) {
            tbl.loaded = true;
            DWORD expRva = pe.dataDirs[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress;
            DWORD expSize = pe.dataDirs[IMAGE_DIRECTORY_ENTRY_EXPORT].Size;
            if (expRva != 0) {
                size_t expOff = pe.RvaToOff(expRva);
                if (expOff != 0 && expOff + sizeof(IMAGE_EXPORT_DIRECTORY) <= pe.size) {
                    auto *ed = (const IMAGE_EXPORT_DIRECTORY *)(pe.base + expOff);
                    size_t namesOff = pe.RvaToOff(ed->AddressOfNames);
                    size_t ordsOff  = pe.RvaToOff(ed->AddressOfNameOrdinals);
                    size_t funcsOff = pe.RvaToOff(ed->AddressOfFunctions);
                    if (namesOff && ordsOff && funcsOff) {
                        for (DWORD i = 0; i < ed->NumberOfNames; ++i) {
                            if (namesOff + (i + 1) * 4 > pe.size || ordsOff + (i + 1) * 2 > pe.size) break;
                            DWORD nameRva = *(const DWORD *)(pe.base + namesOff + i * 4);
                            WORD ordIdx   = *(const WORD *)(pe.base + ordsOff + i * 2);
                            if (ordIdx >= ed->NumberOfFunctions || funcsOff + (ordIdx + 1) * 4 > pe.size) continue;
                            DWORD fnRva   = *(const DWORD *)(pe.base + funcsOff + ordIdx * 4);

                            std::string name = pe.ReadCStrAtRva(nameRva);
                            if (name.empty()) continue;

                            ExportInfo info;
                            if (fnRva >= expRva && fnRva < expRva + expSize) {
                                info.isForwarder = true;
                                info.forwardTarget = pe.ReadCStrAtRva(fnRva);
                            }
                            tbl.byName[ToLowerA(name)] = info;
                        }
                    }
                }
            }
        }
        auto res = cache_.emplace(key, std::move(tbl));
        return res.first->second;
    }

    bool CheckExportRecursive(const std::wstring &dllPath, const std::string &funcLower, int depth) {
        if (depth > 8 || dllPath.empty()) return false;
        const DllExportTable &tbl = LoadExports(dllPath);
        if (!tbl.loaded) return false;

        auto it = tbl.byName.find(funcLower);
        if (it == tbl.byName.end()) return false;
        if (!it->second.isForwarder) return true;

        // Forwarder string format: "TargetDll.TargetFunc" or "TargetDll.#123"
        const std::string &fwd = it->second.forwardTarget;
        size_t dot = fwd.rfind('.');
        if (dot == std::string::npos) return false;
        std::string targetDll = ToLowerA(fwd.substr(0, dot));
        std::string targetFn  = ToLowerA(fwd.substr(dot + 1));
        if (!targetFn.empty() && targetFn[0] == '#') {
            // Ordinal forwarder (e.g. NTDLL.#123) - accept if target DLL exists
            return !LocateDll(targetDll, false).empty();
        }

        // System/Kex forwarders resolve without re-applying app-level rewrites
        // (for api-ms-win-* forwarders inside Win7 kernel32/advapi32, check real
        // Win7 host DLLs kernelbase.dll / ntdll.dll first to avoid KxBase->kernel32->api-ms->KxBase loops).
        bool isApiSet = StartsWithA(targetDll, "api-ms-win-") || StartsWithA(targetDll, "ext-ms-win-");
        if (isApiSet) {
            static const char *kWin7Hosts[] = { "kernelbase.dll", "ntdll.dll", "sechost.dll", "advapi32.dll", "ole32.dll", "user32.dll" };
            for (const char *host : kWin7Hosts) {
                std::wstring hp = sys32Dir_ + L"\\" + Utf8ToWide(host);
                if (FileExistsW(hp) && CheckExportRecursive(hp, targetFn, depth + 1)) return true;
            }
            auto cands = MapDllCandidates(targetDll, true);
            for (const auto &c : cands) {
                std::wstring p = LocateDll(c, true);
                if (!p.empty() && p != dllPath && CheckExportRecursive(p, targetFn, depth + 1)) return true;
            }
            return false;
        }

        // Try exact target DLL (in Kex64 for Kx* DLLs, else System32)
        bool isKexDll = StartsWithA(targetDll, "kx") || targetDll == "dwrw10" || targetDll == "mfdevmgr" || targetDll == "ucrtbase" || targetDll == "icu";
        std::wstring targetPath = LocateDll(targetDll, isKexDll);
        if (targetPath.empty()) return false;
        return CheckExportRecursive(targetPath, targetFn, depth + 1);
    }

    static bool IsComctl32V6Known(const std::string &funcLower) {
        static const char *kV6[] = {
            "taskdialog", "taskdialogindirect", "getwindowsubclass",
            "setwindowsubclass", "removewindowsubclass", "defsubclassproc",
            "loadiconmetric", "loadiconwithscaledown", "initcommoncontrolsex"
        };
        for (auto *n : kV6) if (funcLower == n) return true;
        return false;
    }

public:
    static bool IsKnownRedistDll(const std::string &dllLower, std::string &hint) {
        if (dllLower == "xinput1_3.dll" || dllLower == "xinput1_4.dll") {
            hint = "Install DirectX End-User Runtime (June 2010) or copy System32\\XInput9_1_0.dll as xinput1_3.dll";
            return true;
        }
        if (StartsWithA(dllLower, "msvcp140") || StartsWithA(dllLower, "vcruntime140") || dllLower == "concrt140.dll") {
            hint = "Install Microsoft Visual C++ 2015-2022 Redistributable (x64)";
            return true;
        }
        if (dllLower == "d3d12.dll") {
            hint = "Requires WDDM2Win7 / d3d12on7 if the app statically links Direct3D 12";
            return false;
        }
        return false;
    }

    Resolver(const std::wstring &appDir, const std::wstring &kex64Dir, bool useDwrite, const std::wstring &bundledDir = L"")
        : appDir_(appDir), kex64Dir_(kex64Dir), bundledDir_(bundledDir), useDwrite_(useDwrite)
    {
        wchar_t sys[MAX_PATH] = {};
        GetSystemDirectoryW(sys, MAX_PATH);
        sys32Dir_ = sys;
    }

    void CheckImportList(const std::string &dllOrig, const std::vector<std::string> &funcs, bool delayLoad, ScanReport &report, const std::string &sourceBinary = "") {
        std::string dllLower = ToLowerA(dllOrig);
        auto cands = MapDllCandidates(dllLower, true);

        std::vector<std::wstring> resolvedPaths;
        std::string primaryResolvedName;
        for (const auto &c : cands) {
            bool isKex = StartsWithA(c, "kx") || c == "dwrw10.dll" || c == "ucrtbase.dll" || c == "icu.dll";
            std::wstring p = LocateDll(c, isKex);
            if (!p.empty()) {
                if (primaryResolvedName.empty()) primaryResolvedName = c;
                resolvedPaths.push_back(p);
            }
        }

        if (resolvedPaths.empty()) {
            // Skip api-ms-win-core-* delay-load or missing redist check
            std::string hint;
            bool isRedist = IsKnownRedistDll(dllLower, hint);
            if (!cands.empty() && !isRedist) {
                isRedist = IsKnownRedistDll(ToLowerA(cands[0]), hint);
            }
            if (hint.empty()) {
                hint = "DLL not found in app folder, VxKex\\Kex64, or System32";
            }
            report.missingDlls.push_back({ dllOrig, hint, delayLoad, isRedist, sourceBinary });
            return;
        }

        for (const auto &fn : funcs) {
            ++report.totalImportsChecked;
            std::string fnLower = ToLowerA(fn);

            // WinSxS comctl32 v6 exports aren't in System32\comctl32.dll (v5.82)
            if (StripDllExt(dllLower) == "comctl32" && IsComctl32V6Known(fnLower)) continue;

            bool found = false;
            for (const auto &rp : resolvedPaths) {
                if (CheckExportRecursive(rp, fnLower, 0)) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                report.missingApis.push_back({ dllOrig, primaryResolvedName, fn, delayLoad, sourceBinary });
            }
        }
    }
};

static inline std::wstring GetBaseNameW(const std::wstring &p) {
    size_t pos = p.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? p : p.substr(pos + 1);
}

static inline bool ScanSinglePeWithResolver(const std::wstring &binPath, Resolver &resolver, ScanReport &report, const std::string &sourceLabel, bool isPrimary) {
    MappedFile mf;
    if (!mf.Open(binPath)) {
        if (isPrimary) report.parseError = L"Could not open file for reading.";
        return false;
    }

    PeView pe;
    if (!pe.Parse(mf.base, mf.size)) {
        if (isPrimary) report.parseError = L"Not a valid PE executable.";
        return false;
    }
    if (isPrimary) report.isPe64 = pe.is64;
    if (!pe.is64) {
        if (isPrimary) report.parseError = L"32-bit (x86) executables are not supported by vxkex-gpui (x64 only).";
        return false;
    }

    // 1. Normal Import Directory
    if (pe.numDataDirs > IMAGE_DIRECTORY_ENTRY_IMPORT && pe.dataDirs[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress != 0) {
        size_t off = pe.RvaToOff(pe.dataDirs[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
        while (off != 0 && off + sizeof(IMAGE_IMPORT_DESCRIPTOR) <= pe.size) {
            auto *desc = (const IMAGE_IMPORT_DESCRIPTOR *)(pe.base + off);
            if (desc->Name == 0 && desc->FirstThunk == 0) break;

            std::string dllName = pe.ReadCStrAtRva(desc->Name);
            std::vector<std::string> funcs;
            DWORD thunkRva = desc->OriginalFirstThunk ? desc->OriginalFirstThunk : desc->FirstThunk;
            size_t toff = pe.RvaToOff(thunkRva);
            while (toff != 0 && toff + 8 <= pe.size) {
                ULONGLONG val = *(const ULONGLONG *)(pe.base + toff);
                if (val == 0) break;
                if ((val & 0x8000000000000000ULL) == 0) {
                    size_t ibn = pe.RvaToOff((DWORD)(val & 0x7FFFFFFFULL));
                    if (ibn && ibn + 2 < pe.size) {
                        std::string fn = pe.ReadCStrAtOff(ibn + 2);
                        if (!fn.empty()) funcs.push_back(fn);
                    }
                }
                toff += 8;
            }
            if (!dllName.empty()) {
                resolver.CheckImportList(dllName, funcs, false, report, sourceLabel);
            }
            off += sizeof(IMAGE_IMPORT_DESCRIPTOR);
        }
    }

    // 2. Delay-Load Import Directory (RVA-based descriptors)
    if (pe.numDataDirs > IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT && pe.dataDirs[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress != 0) {
        size_t off = pe.RvaToOff(pe.dataDirs[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress);
        while (off != 0 && off + 32 <= pe.size) {
            DWORD attrs     = *(const DWORD *)(pe.base + off + 0);
            DWORD nameRva   = *(const DWORD *)(pe.base + off + 4);
            DWORD intRva    = *(const DWORD *)(pe.base + off + 16);
            if (nameRva == 0) break;
            if (attrs & 1) {
                std::string dllName = pe.ReadCStrAtRva(nameRva);
                std::vector<std::string> funcs;
                size_t toff = pe.RvaToOff(intRva);
                while (toff != 0 && toff + 8 <= pe.size) {
                    ULONGLONG val = *(const ULONGLONG *)(pe.base + toff);
                    if (val == 0) break;
                    if ((val & 0x8000000000000000ULL) == 0) {
                        size_t ibn = pe.RvaToOff((DWORD)(val & 0x7FFFFFFFULL));
                        if (ibn && ibn + 2 < pe.size) {
                            std::string fn = pe.ReadCStrAtOff(ibn + 2);
                            if (!fn.empty()) funcs.push_back(fn);
                        }
                    }
                    toff += 8;
                }
                if (!dllName.empty()) {
                    resolver.CheckImportList(dllName, funcs, true, report, sourceLabel);
                }
            }
            off += 32;
        }
    }
    return true;
}

static inline ScanReport ScanExecutable(const std::wstring &exePath, const std::wstring &kex64Dir, bool useDwrite, const std::wstring &bundledDir = L"") {
    ScanReport report;
    report.targetPath = exePath;
    Resolver resolver(GetDirPartW(exePath), kex64Dir, useDwrite, bundledDir);
    ScanSinglePeWithResolver(exePath, resolver, report, WideToUtf8(GetBaseNameW(exePath)), true);
    return report;
}

static inline bool ShouldSkipLocalSiblingDll(const std::string &lowerName) {
    if (StartsWithA(lowerName, "api-ms-win-") || StartsWithA(lowerName, "ext-ms-win-")) return true;
    std::string dummy;
    if (Resolver::IsKnownRedistDll(lowerName, dummy)) return true;
    if (lowerName == "ucrtbase.dll" || lowerName == "concrt140.dll" ||
        StartsWithA(lowerName, "d3dcompiler_") || StartsWithA(lowerName, "kx")) {
        return true;
    }
    return false;
}

// Scans the target executable AND sibling PE64 .exe / .dll binaries in the
// same application folder (e.g. helper executables and bundled native modules).
static inline ScanReport ScanExecutableWithSiblings(const std::wstring &exePath, const std::wstring &kex64Dir, bool useDwrite, const std::wstring &bundledDir = L"") {
    ScanReport report;
    report.targetPath = exePath;
    std::wstring appDir = GetDirPartW(exePath);
    Resolver resolver(appDir, kex64Dir, useDwrite, bundledDir);

    std::string primaryName = WideToUtf8(GetBaseNameW(exePath));
    if (!ScanSinglePeWithResolver(exePath, resolver, report, primaryName, true)) {
        return report;
    }

    std::set<std::string> visited;
    visited.insert(ToLowerA(primaryName));

    const wchar_t *patterns[2] = { L"\\*.exe", L"\\*.dll" };
    int extraCount = 0;
    for (int pi = 0; pi < 2 && extraCount < 64; ++pi) {
        WIN32_FIND_DATAW fd;
        HANDLE hFind = FindFirstFileW((appDir + patterns[pi]).c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) continue;
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::string nameUtf8 = WideToUtf8(fd.cFileName);
            std::string lower = ToLowerA(nameUtf8);
            if (visited.count(lower)) continue;
            if (pi == 1 && ShouldSkipLocalSiblingDll(lower)) continue;
            visited.insert(lower);
            if (ScanSinglePeWithResolver(appDir + L"\\" + fd.cFileName, resolver, report, nameUtf8, false)) {
                ++report.binariesScanned;
                ++extraCount;
            }
        } while (extraCount < 64 && FindNextFileW(hFind, &fd));
        FindClose(hFind);
    }

    return report;
}

static inline std::wstring GetFileVersionStr(const std::wstring &path) {
    DWORD handle = 0;
    DWORD sz = GetFileVersionInfoSizeW(path.c_str(), &handle);
    if (sz == 0) return L"(not present)";
    std::vector<BYTE> buf(sz);
    if (!GetFileVersionInfoW(path.c_str(), handle, sz, buf.data())) return L"(unknown)";
    VS_FIXEDFILEINFO *ffi = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\", (LPVOID *)&ffi, &len) || !ffi) return L"(unknown)";
    wchar_t out[64];
    _snwprintf(out, 64, L"%u.%u.%u.%u",
        (unsigned)HIWORD(ffi->dwFileVersionMS), (unsigned)LOWORD(ffi->dwFileVersionMS),
        (unsigned)HIWORD(ffi->dwFileVersionLS), (unsigned)LOWORD(ffi->dwFileVersionLS));
    return out;
}

static inline std::string FormatDiagnosticReport(const ScanReport &r, const std::wstring &kex64Dir) {
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring sysDir = sys;

    std::string out;
    out += "=== vxkex-gpui Missing API Diagnostic Report ===\r\n";
    out += "Target: " + WideToUtf8(r.targetPath) + "\r\n";
    out += "VxKex Kex64: " + WideToUtf8(kex64Dir) + "\r\n";
    out += "System DLL Versions:\r\n";
    out += "  ntdll.dll  : " + WideToUtf8(GetFileVersionStr(sysDir + L"\\ntdll.dll")) + "\r\n";
    out += "  gdi32.dll  : " + WideToUtf8(GetFileVersionStr(sysDir + L"\\gdi32.dll")) + "\r\n";
    out += "  dxgi.dll   : " + WideToUtf8(GetFileVersionStr(sysDir + L"\\dxgi.dll")) + "\r\n";
    out += "  d3d11.dll  : " + WideToUtf8(GetFileVersionStr(sysDir + L"\\d3d11.dll")) + "\r\n";
    out += "  d3d12.dll  : " + WideToUtf8(GetFileVersionStr(sysDir + L"\\d3d12.dll")) + "\r\n";
    out += "  dwrite.dll : " + WideToUtf8(GetFileVersionStr(sysDir + L"\\dwrite.dll")) + "\r\n";
    out += "  dwrw10.dll : " + WideToUtf8(GetFileVersionStr(kex64Dir + L"\\dwrw10.dll")) + "\r\n";
    out += "Binaries scanned: " + std::to_string(r.binariesScanned) + "\r\n";
    out += "Total named imports verified: " + std::to_string(r.totalImportsChecked) + "\r\n\r\n";

    if (!r.parseError.empty()) {
        out += "Parse Error: " + WideToUtf8(r.parseError) + "\r\n";
        return out;
    }

    if (!r.missingDlls.empty()) {
        out += "Missing DLLs (" + std::to_string(r.missingDlls.size()) + "):\r\n";
        for (const auto &d : r.missingDlls) {
            const char *tag = d.isRedist ? " [redistributable]"
                            : (d.delayLoad ? " [optional delay-load]" : " [UNSUPPORTED]");
            std::string src = (!d.sourceBinary.empty() && r.binariesScanned > 1) ? ("[" + d.sourceBinary + "] ") : "";
            out += "  - " + src + d.dll + tag + " -> " + d.hint + "\r\n";
        }
        out += "\r\n";
    }

    if (!r.missingApis.empty()) {
        out += "Missing Entry Points (" + std::to_string(r.missingApis.size()) + "):\r\n";
        for (const auto &a : r.missingApis) {
            std::string src = (!a.sourceBinary.empty() && r.binariesScanned > 1) ? ("[" + a.sourceBinary + "] ") : "";
            out += "  - " + src + a.dll + "!" + a.func
                 + " (resolved via " + a.resolvedDll + ")"
                 + (a.delayLoad ? " [optional delay-load]" : " [UNSUPPORTED]") + "\r\n";
        }
        out += "\r\n";
    }

    if (!r.HasAnyMissing()) {
        out += "Result: ALL IMPORTS RESOLVED! No missing APIs detected.\r\n";
    } else if (r.HasUnsupportedMissing()) {
        out += "Action: Please open an issue at https://github.com/Windroid234/vxkex-gpui/issues/new?template=missing-api.yml\r\n";
        out += "        and attach or paste this report.\r\n";
    } else {
        out += "Result: All required static OS APIs resolved; only optional delay-load or redistributable item(s) above were noted.\r\n";
    }
    return out;
}

} // namespace PeScanner
