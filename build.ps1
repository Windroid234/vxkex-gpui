<#
.SYNOPSIS
    Builds all Windows 7 x64 VxKex GPUI extension DLLs using w64devkit (GCC/G++).
.DESCRIPTION
    Zero-CRT, subsystem 6.01 (Windows 7 x64) builds placed in out\x64\.
    Pass -ToolchainBin to point to a custom w64devkit\bin or MinGW-w64 bin folder.
#>
param(
    [string] $ToolchainBin = (Join-Path $PSScriptRoot 'toolchain\w64devkit\bin'),
    [switch] $BuildTests
)

$ErrorActionPreference = 'Stop'

$gcc     = Join-Path $ToolchainBin 'gcc.exe'
$gxx     = Join-Path $ToolchainBin 'g++.exe'
$dlltool = Join-Path $ToolchainBin 'dlltool.exe'
$windres = Join-Path $ToolchainBin 'windres.exe'

foreach ($t in $gcc, $gxx, $dlltool, $windres) {
    if (-not (Test-Path -LiteralPath $t)) {
        throw "Toolchain binary not found: $t (install w64devkit or pass -ToolchainBin)"
    }
}

$src = Join-Path $PSScriptRoot 'src'
$out = Join-Path $PSScriptRoot 'out\x64'
$obj = Join-Path $out 'obj'
New-Item -ItemType Directory -Force $obj | Out-Null

$utf8NoBom = New-Object System.Text.UTF8Encoding $false

function Invoke-Tool($exe, [string[]] $toolArgs) {
    & $exe @toolArgs
    if ($LASTEXITCODE -ne 0) { throw "$(Split-Path $exe -Leaf) failed with exit code $LASTEXITCODE" }
}

function New-ImportLib([string] $name, [string] $dllName, [string[]] $exports) {
    $defPath = Join-Path $obj "$name.def"
    $libPath = Join-Path $obj "lib$name.a"
    $lines = @("LIBRARY $dllName", 'EXPORTS') + ($exports | ForEach-Object { "    $_" })
    [IO.File]::WriteAllText($defPath, ($lines -join "`r`n") + "`r`n", $utf8NoBom)
    Invoke-Tool $dlltool @('-d', $defPath, '-l', $libPath, '-m', 'i386:x86-64')
}

# Minimal import libraries (all functions exist natively on Windows 7 SP1 x64)
New-ImportLib 'k32' 'kernel32.dll' @(
    'CloseHandle', 'CreateEventW', 'DebugBreak', 'DeleteCriticalSection',
    'DisableThreadLibraryCalls', 'DuplicateHandle', 'EnterCriticalSection',
    'GetCurrentProcess', 'GetEnvironmentVariableW', 'GetLastError',
    'GetModuleFileNameA', 'GetModuleFileNameW',
    'GetModuleHandleW', 'GetProcAddress', 'GetProcessHeap',
    'GetSystemDirectoryA', 'GetSystemDirectoryW',
    'HeapAlloc', 'HeapFree', 'InitializeCriticalSection', 'IsBadReadPtr',
    'IsBadWritePtr', 'LeaveCriticalSection', 'LoadLibraryW', 'OutputDebugStringW',
    'QueryPerformanceCounter', 'QueryPerformanceFrequency', 'SetEvent', 'SetLastError'
)
New-ImportLib 'u32' 'user32.dll' @(
    'CreateWindowExA', 'CreateWindowExW', 'GetClientRect', 'IsWindow'
)
New-ImportLib 'cr32' 'crypt32.dll' @(
    'CertCreateCertificateChainEngine'
)

$cflagsC   = @('-c', '-O2', '-Wall', '-Wextra', '-fno-builtin', '-fno-stack-protector', '-mno-stack-arg-probe')
$cflagsCpp = $cflagsC + @('-Wno-delete-non-virtual-dtor', '-fno-exceptions', '-fno-rtti', '-fno-threadsafe-statics')
$lflags    = @(
    '-shared', '-s', '-nostdlib', '-nostartfiles',
    '-Wl,--entry=DllMain',
    '-Wl,--subsystem,windows:6.01',
    '-Wl,--dynamicbase', '-Wl,--nxcompat', '-Wl,--high-entropy-va',
    '-Wl,--kill-at',
    "-L$obj"
)

function Build-Dll([string] $name, [string] $sourceFile, [bool] $isCpp, [string[]] $libs) {
    $oFile = Join-Path $obj "$name.o"
    $dll   = Join-Path $out "$name.dll"
    $def   = Join-Path $src "$name.def"
    $comp  = if ($isCpp) { $gxx } else { $gcc }
    $cf    = if ($isCpp) { $cflagsCpp } else { $cflagsC }

    Write-Host "Building $name.dll ..." -ForegroundColor Cyan
    Invoke-Tool $comp ($cf + @('-o', $oFile, (Join-Path $src $sourceFile)))
    Invoke-Tool $comp ($lflags + @('-o', $dll, $oFile, $def) + $libs)
    Write-Host "  -> $dll ($((Get-Item $dll).Length) bytes)" -ForegroundColor Green
}

Build-Dll 'kxgdi'   'kxgdi.c'   $false @('-lk32')
Build-Dll 'kxmmdev' 'kxmmdev.c' $false @('-lk32')
Build-Dll 'kxusr'   'kxusr.c'   $false @('-lk32', '-lu32')
Build-Dll 'kxd2'    'kxd2.cpp'  $true  @('-lk32', '-lu32')
Build-Dll 'kxcm2'   'kxcm2.cpp' $true  @('-lk32')
Build-Dll 'kxcr2'   'kxcr2.c'   $false @('-lk32', '-lcr32')
Build-Dll 'kxadv2'  'kxadv2.c'  $false @('-lk32')
Build-Dll 'kxcmsg'  'kxcmsg.c'  $false @('-lk32')
Build-Dll 'kxmf'    'kxmf.c'    $false @('-lk32')
Build-Dll 'kxk32'   'kxk32.c'   $false @('-lk32')

# Native Win32 GUI/CLI setup executable (Windows 7 x64, UAC manifest embedded, static runtime)
Write-Host 'Building VxKexGpuiSetup.exe ...' -ForegroundColor Cyan
$resObj = Join-Path $obj 'setup.res.o'
$setupExe = Join-Path $out 'VxKexGpuiSetup.exe'
Invoke-Tool $windres @('-i', (Join-Path $src 'setup.rc'), '-I', $src, '-O', 'coff', '-o', $resObj)
Invoke-Tool $gxx @(
    '-O2', '-s', '-Wall', '-Wextra', '-municode', '-mwindows',
    '-static', '-static-libgcc', '-static-libstdc++',
    '-Wl,--subsystem,windows:6.01', '-Wl,--dynamicbase', '-Wl,--nxcompat', '-Wl,--high-entropy-va',
    '-o', $setupExe,
    (Join-Path $src 'setup.cpp'), $resObj,
    '-lcomctl32', '-lcomdlg32', '-lshell32', '-ladvapi32', '-lgdi32', '-luser32', '-lversion'
)
Write-Host "  -> $setupExe ($((Get-Item $setupExe).Length) bytes)" -ForegroundColor Green

if ($BuildTests) {
    $testExe = Join-Path $out 'test_kxd2.exe'
    Write-Host 'Building tests\test_kxd2.cpp ...' -ForegroundColor Cyan
    Invoke-Tool $gxx @('-O2', '-o', $testExe, (Join-Path $PSScriptRoot 'tests\test_kxd2.cpp'))
    Write-Host "  -> $testExe" -ForegroundColor Green

    $scanExe = Join-Path $out 'test_scanner.exe'
    Write-Host 'Building tests\test_scanner.cpp ...' -ForegroundColor Cyan
    Invoke-Tool $gxx @('-O2', '-municode', '-o', $scanExe, (Join-Path $PSScriptRoot 'tests\test_scanner.cpp'), '-lversion')
    Write-Host "  -> $scanExe" -ForegroundColor Green

    $diagExe = Join-Path $out 'test_diag.exe'
    $diagChild = Join-Path $out 'test_diag_child.exe'
    Write-Host 'Building tests\test_diag.cpp ...' -ForegroundColor Cyan
    Invoke-Tool $gxx @('-O2', '-municode', '-o', $diagExe, (Join-Path $PSScriptRoot 'tests\test_diag.cpp'), '-lversion')
    Invoke-Tool $gxx @('-O2', '-municode', '-DDIAG_CHILD_ONLY', '-o', $diagChild, (Join-Path $PSScriptRoot 'tests\test_diag.cpp'), '-lversion')
    Write-Host "  -> $diagExe & $diagChild" -ForegroundColor Green
}

Write-Host ''
Write-Host "All 10 DLLs and VxKexGpuiSetup.exe built cleanly in $out" -ForegroundColor Green
