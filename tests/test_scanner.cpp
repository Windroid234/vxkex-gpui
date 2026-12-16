#include "../src/pe_scanner.hpp"
#include <stdio.h>

int wmain(int argc, wchar_t **argv) {
    std::wstring kex64 = L"C:\\Program Files\\VxKex\\Kex64";
    std::wstring bundled;
    if (argc < 2) {
        wprintf(L"Usage: test_scanner.exe <exe_or_dll> [kex64_dir] [bundled_dll_dir]\n");
        return 1;
    }
    if (argc >= 3) kex64 = argv[2];
    if (argc >= 4) bundled = argv[3];
    auto report = PeScanner::ScanExecutable(argv[1], kex64, true, bundled);
    std::string text = PeScanner::FormatDiagnosticReport(report, kex64);
    printf("%s", text.c_str());
    return report.HasUnsupportedMissing() ? 2 : 0;
}
