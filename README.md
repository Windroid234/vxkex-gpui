# vxkex-gpui

Windows 7 SP1 (x64) compatibility extension DLLs and standalone Win32 setup utility for [i486/VxKex](https://github.com/i486/VxKex) (`1.2.0+`) that enable modern **Rust / GPUI** applications to run with **hardware Direct3D 11 GPU rendering** on Windows 7 (no CPU/WARP fallback).

## Verified Rust / GPUI Capabilities (Windows 7 SP1 x64)

Verified on Windows 7 Ultimate SP1 x64 with i486/VxKex `1.2.3.2383` and hardware Direct3D 11 (`NVIDIA GeForce RTX 4050 Laptop GPU`, WDDM2Win7):

| Subsystem | Status | Details |
|---|---|---|
| **GPU Rendering (Direct3D 11 + DirectComposition)** | **Working** | Hardware D3D11 rendering via `kxd2.dll` (on-GPU `CopyResource` + hardware `IDXGISwapChain::Present`, `software=false`), `WS_EX_NOREDIRECTIONBITMAP` stripped via `kxusr.dll`, and DirectManipulation COM stubs via `kxcm2.dll`. |
| **Text & Font Rendering** | **Working** | Modern DirectWrite font rasterization via VxKex's `dwrite:dwrw10`. |
| **Windowing, Input & Native Dialogs** | **Working** | Mouse hover/tracking, keyboard input, and native Win32 file open/save dialogs. |
| **TLS / HTTPS Networking** | **Working** | `CERT_CHAIN_ENGINE_CONFIG.cbSize` clamping via `kxcr2.dll` for `rustls-platform-verifier` / `reqwest`. |
| **Audio (WASAPI)** | **Working** | Full playback, microphone capture, and OS loopback via `IAudioClient2` / `IAudioClient3` wrapped over Windows 7's native `IAudioClient` in `kxcm2.dll`. *(Per-process loopback via `ActivateAudioInterfaceAsync` is a Windows 10 21H1+ kernel feature and is stubbed as `E_NOTIMPL`.)* |
| **Video Decoding & Hardware Acceleration** | **Working** | Media Foundation H.264 / AAC decoding via `kxmf.dll` (`MFTEnum2` over `MFTEnumEx`) plus CUDA/NVDEC & NVENC System32 path compatibility via `kxk32.dll`. |
| **Other Rust / GPUI Apps** | **Supported** | Use **Scan APIs** and **Launch & Diagnose** in `VxKexGpuiSetup.exe` — if an app needs an unimplemented API or hits a runtime failure, it generates a diagnostic log you can submit via [GitHub Issues](https://github.com/Windroid234/vxkex-gpui/issues/new?template=missing-api.yml). |

## Requirements

- **Windows 7 SP1 (64-bit / x64)** with a Direct3D 11-capable GPU and driver
- **[i486/VxKex](https://github.com/i486/VxKex) (`1.2.0+`)** installed (provides core Win8/10/11 APIs such as `KxBase`, `KxNt`, `KxUser`, `KxDx`, `KxCom`, `KxAdvapi`, and `dwrw10.dll`)
- *(Optional / App-dependent)* **WDDM2Win7** if a target app requires Windows 10 `d3d12.dll` or `d3d11.dll!CreateDirect3D11SurfaceFromDXGISurface`
- *(App-dependent)* Standard runtimes such as the **Microsoft Visual C++ 2015–2022 Redistributable (x64)** and DirectX runtime (`xinput1_3.dll`)

## Quick Start

1. Download and extract the latest `vxkex-gpui-win7-x64.zip` release (or build from source below) so that `VxKexGpuiSetup.exe` and all 10 `*.dll` files are in the same folder.
2. Run **`VxKexGpuiSetup.exe`** (native Windows 7 Aero GUI, prompts for UAC elevation automatically):
   - Click **Add .exe...** to select any 64-bit Rust / GPUI executable (or click **Auto-Detect** to list apps already configured with `vxkex-gpui`).
   - Click **Apply to Selected** (or **Apply to All**). The tool will:
     1. Copy all 10 extension DLLs into `<VxKex>\Kex64`.
     2. Enable VxKex for each target executable via `KexCfg.exe`.
     3. Configure `KEX_DllRewriteEntries` (plus optional `dwrite:dwrw10` and Windows 10 version spoofing).
     4. Automatically run the **built-in PE import scanner** to check if any Windows 8/10/11 APIs are still missing.
3. Launch your application normally.

### Built-in Missing API Scanner & "Launch & Diagnose" Tracer

Trying a new Rust / GPUI or modern Windows 10/11 app on Windows 7?

- **Scan APIs (Static + Sibling Binaries):** Parses the target `.exe` **and** sibling `.exe`/`.dll` binaries in its app folder (static and delay-load PE64 import tables + recursive export forwarders) across the bundled DLLs, `<VxKex>\Kex64`, the app folder, and `System32`. Writes `vxkex-gpui-missing-apis.log` if unsupported static APIs are missing.
- **Launch & Diagnose (Full Runtime Tracer):** Static PE scanning alone cannot catch dynamic `LoadLibrary`/`GetProcAddress` failures, missing COM/WinRT CLSIDs (`REGDB_E_CLASSNOTREG`), unsupported DXGI/DComp `QueryInterface` IIDs (`E_NOINTERFACE`), rejected Win32 flags/struct sizes, or DLL crashes. Clicking **Launch & Diagnose** runs the app (and any child processes) under a lightweight Win32 debugger with `VXKEX_GPUI_DIAG=1`:
  - Captures dynamic `STATUS_DLL_NOT_FOUND` (`0xC0000135`) and `STATUS_ENTRYPOINT_NOT_FOUND` (`0xC0000139`) loader errors
  - Captures unhandled crashes resolved to `module.dll+0xOFFSET`
  - Captures opt-in `[vxkex-gpui]` runtime failure logs from our DLLs (failed `CoCreateInstance` CLSIDs, WinRT `RoGetActivationFactory` class names, DXGI/DComp `QueryInterface` IIDs, `CreateWindowEx` flags, `CertCreateCertificateChainEngine` sizes)
  - Logs all dynamically loaded DLL paths and versions (and flags known-bad `dwrite.dll` 1.x loads)
  - Saves a combined static + runtime report to **`vxkex-gpui-diag.log`** and prompts to open a pre-filled [GitHub Issue](https://github.com/Windroid234/vxkex-gpui/issues/new?template=missing-api.yml) alongside Notepad so you can paste or attach it.

### CLI Usage

`VxKexGpuiSetup.exe` also supports command-line automation:

```cmd
VxKexGpuiSetup.exe /apply "C:\path\to\app.exe"
VxKexGpuiSetup.exe /scan "C:\path\to\app.exe"
VxKexGpuiSetup.exe /diagnose "C:\path\to\app.exe" 15
VxKexGpuiSetup.exe /remove "C:\path\to\app.exe"
VxKexGpuiSetup.exe /uninstall-all
VxKexGpuiSetup.exe /status
```

## Included Extension DLLs

All 10 DLLs are standalone, zero-CRT, Windows 7 x64 (`subsystem 6.01`), and plug into VxKex via `KEX_DllRewriteEntries`:

| DLL | Rewrites | Purpose |
|---|---|---|
| `kxd2.dll` | `dxgi:kxd2`, `dcomp:kxd2` | Wraps VxKex `KxDx.dll` and bridges DirectComposition (`IDCompositionDevice` / `IDCompositionDesktopDevice` / `IDCompositionDevice3`, targets, visuals, transforms, clips) + `IDXGIFactory2::CreateSwapChainForComposition` (`IDXGISwapChain3`) onto native hardware `CreateSwapChainForHwnd` via on-GPU VRAM-to-VRAM `ID3D11DeviceContext::CopyResource` + hardware `Present`. |
| `kxusr.dll` | `user32:kxusr` | Wraps VxKex `KxUser.dll` and strips the Windows 8+ `WS_EX_NOREDIRECTIONBITMAP` (`0x00200000`) extended style in `CreateWindowExW` / `CreateWindowExA` (which otherwise fails with `0x80070057` on Windows 7). |
| `kxcm2.dll` | `ole32:kxcm2`, `combase:kxcm2` | Wraps VxKex `KxCom.dll`, provides COM stubs for Windows 8+ `CLSID_DirectManipulationManager`, and wraps `CLSID_MMDeviceEnumerator` → `IMMDevice` → **`IAudioClient2` / `IAudioClient3`** over Windows 7's native `IAudioClient` for full WASAPI audio playback, microphone capture, and loopback. |
| `kxmf.dll` | `mfplat:kxmf` | Forwards Windows 7 `MFPlat.dll` + VxKex `mfdevmgr`/`KxDx` DXGI Media Foundation exports and implements Windows 10's **`MFTEnum2`** over `MFTEnumEx` so H.264 & AAC decoders enumerate cleanly. |
| `kxk32.dll` | `kernel32:kxk32` | Wraps VxKex `KxBase.dll` and normalizes `GetModuleFileNameW/A` for VxKex system DLL rewrites (`kxbase`/`kxk32` → `System32\kernel32.dll`, `kxmf` → `System32\mfplat.dll`) so System32 directory checks (CUDA/NVDEC and Media Foundation loaders) succeed. |
| `kxcr2.dll` | `crypt32:kxcr2` | Clamps `CERT_CHAIN_ENGINE_CONFIG.cbSize` from `88` (Windows 8+ SDK) down to `80` (Windows 7 max) in `CertCreateCertificateChainEngine` so `rustls-platform-verifier` / `reqwest` succeeds on Windows 7. |
| `kxgdi.dll` | `gdi32:kxgdi`, `api-ms-win-dx-d3dkmt:kxgdi` | Implements `D3DKMTGetMultiPlaneOverlayCaps` (`STATUS_NOT_SUPPORTED` + zeroed caps) and `D3DKMTOpenAdapterFromLuid` (native passthrough if present, SetupAPI/GDI adapter enumeration fallback on stock Win7 SP1). |
| `kxmmdev.dll` | `mmdevapi:kxmmdev` | Stubs `ActivateAudioInterfaceAsync` (`E_NOTIMPL`) for Windows 10+ process loopback audio capture. |
| `kxadv2.dll` | `advapi32:kxadv2` | Wraps VxKex `KxAdvapi.dll` and stubs `TraceQueryInformation` (`ERROR_NOT_SUPPORTED`). |
| `kxcmsg.dll` | `coremessaging:kxcmsg` | Stubs `CreateDispatcherQueueController` (`E_NOTIMPL`) for Rust / GPUI apps that statically link `CoreMessaging.dll`. |

Full `KEX_DllRewriteEntries` string applied by `VxKexGpuiSetup.exe` (including VxKex's bundled `dwrw10.dll` for modern DirectWrite font rasterization):

```text
gdi32:kxgdi|api-ms-win-dx-d3dkmt:kxgdi|mmdevapi:kxmmdev|user32:kxusr|dxgi:kxd2|dcomp:kxd2|ole32:kxcm2|combase:kxcm2|crypt32:kxcr2|advapi32:kxadv2|coremessaging:kxcmsg|mfplat:kxmf|kernel32:kxk32|dwrite:dwrw10
```

## Building from Source

Requires [w64devkit](https://github.com/skeeto/w64devkit) (MinGW-w64 x64 GCC/G++, natively compatible with Windows 7):

```powershell
# Default expects w64devkit extracted under .\toolchain\w64devkit
.\build.ps1

# Or specify a custom toolchain bin directory and also build test executables:
.\build.ps1 -ToolchainBin "C:\path\to\w64devkit\bin" -BuildTests
```

Outputs all 10 DLLs and `VxKexGpuiSetup.exe` (plus `test_kxd2.exe`, `test_scanner.exe`, and `test_diag.exe` when `-BuildTests` is passed) to `out\x64\`.

## License

[MIT](LICENSE)
