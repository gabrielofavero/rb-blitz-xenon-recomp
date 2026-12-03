# Xbox Dev Mode release plan

**Status: In progress, 2026-11-29.** The signed X0 probe deployed and ran outside
the debugger on Xbox Series X. [The platform probe](../../../installer/xbox/README.md)
exercised presentation, input, audio, guest-memory mapping, and LocalState
transfer on that console. The private bundled game built, passed its package
audit and installed on the same Series X. The first launch reached guest execution,
then failed. A stable Game-class launch is the next acceptance gate.

## 1. Goals and delivery order

Deliver an x64 UWP homebrew build for retail Xbox consoles in Developer Mode.
Start with Xbox Series S/X; assess Xbox One separately after the first hardware results.

1. **Bundled build:** compile the game and runtime on a development PC and package the
   verified game assets with the application. This is the first delivery goal.
2. **First-launch build:** check a documented input folder, prepare the supplied game once,
   and reuse the result on later launches. Investigate literal native-code compilation on
   the console as a separate gate. Precompiled code with first-launch asset importing is
   the practical baseline, but does not count as implementing on-console CPU compilation.

DLC support belongs to both builds. Adding songs must not require rebuilding native code.
Public asset-free packaging and private bundled packaging must have distinct asset audits.

## 2. Existing foundations and gaps

The following findings are from static inspection on 2026-11-25; Xbox behavior is unproven.

| Area | Existing foundation | Remaining work |
| --- | --- | --- |
| Native game code | [SDK project integration](../../../rexglue-sdk/cmake/rexglue_project.cmake) generates and compiles code during the host build. | Separate PC build-time tools from UWP target outputs; add an Xbox toolchain record and preset. |
| Windowing, audio, input | The SDK provides SDL3 UI, audio and input modules. | Upstream SDL3 dropped UWP support; select native providers, a compatibility layer, or a maintained fork, including direct SDL use in the title. |
| D3D12 | [Device provider](../../../rexglue-sdk/src/gpu/xenos/host/d3d12/d3d12_provider.cpp) requests feature level 11.0. | Probe actual capabilities and remove or guard desktop-only API assumptions. |
| Presentation | [D3D12 presenter](../../../rexglue-sdk/src/gpu/xenos/host/d3d12/d3d12_presenter.cpp) creates an HWND swap chain. | Add a UWP surface and swap-chain route, such as CoreWindow. |
| Memory | [Windows memory implementation](../../../rexglue-sdk/src/base/memory_win.cpp) has several FromApp allocation and mapping branches. | Validate guest address-space reservation, alias mappings, protection changes and committed memory on console. |
| Platform services | [Application bootstrap](../../../src/rb_blitz_app.h) configures platform paths and runtime services. | Audit DLL loading, restart, HTTP, image decoding, diagnostics, filesystem calls and auxiliary processes for UWP. |
| Asset setup | [iOS importer](../../../installer/ios/README.md) ships precompiled code and imports verified assets once. | Reuse portable import/session policy with Xbox storage and lifecycle handling; UIKit is platform-specific. |
| DLC | [DLC implementation and contract](../../tech-guides/dlc.md) support recursive flat libraries and structured roots, with in-place STFS mounting. | Adapt accessible roots and transfer/install destinations; validate discovery and playback on Xbox. |

Xbox UWP uses x64. Microsoft documents a foreground memory limit of 5 GB for games
and 1 GB for apps; verify the allocation available to the deployed package outside the debugger.
Feature level 11.0 alone does not prove renderer compatibility or performance.

## 3. Decisions

| ID | Decision |
| --- | --- |
| D1 | Use the retail Dev Mode UWP route. GDK console development is a separate platform route. |
| D2 | Deliver the bundled build before adding first-launch preparation. Use D3D12 for the initial graphics route; preserve other platforms and backend defaults. |
| D3 | Keep packaged assets read-only. Place mutable state in application storage obtained through platform APIs, without hard-coded console paths or drive letters. |
| D4 | Keep literal on-console native compilation distinct from asset extraction, hashing, generated menu preparation and graphics shader compilation. |
| D5 | Begin DLC acceptance with internal application storage. Add external USB libraries only after access and file-API compatibility are demonstrated on hardware. |
| D6 | Preserve existing flat and structured DLC formats and read-only package mounting. Keep saves, download staging and generated data outside external source packages. |
| D7 | Scope SDK changes by responsibility and platform. Follow the patch ownership, lineage and replay requirements in the repository instructions before modifying SDK patches. |
| D8 | Let Xbox own display mode and output resolution. Keep the game landscape and offer the device-relative interface and gameplay Render Scale controls shared with mobile. |
| D9 | Default to the Xbox Series button scheme. Keep the guest-authored Exit Game actions and shut down through CoreApplication after runtime teardown. Use the iOS-style manual relaunch prompt until an automatic Xbox restart passes on hardware. |

## 4. Tooling prerequisites

- [x] Verify Visual Studio C++ UWP tools and the x64 Store CRT libraries.
- [ ] Verify remote debugging support for the bundled game.
- [x] Retain Clang 20+ and prove the probe compiler/linker configuration against UWP imports and runtime libraries.
- [x] Build the probe with Windows SDK 22621 or newer, MakeAppx, SignTool, CMake and Ninja.
- [x] Add the probe manifest, package identity, signing procedure, dependency staging and deployment scripts.
- [x] Deploy to a retail Series console in Dev Mode and document Device Portal pairing and deployment.
- [x] Measure the game-class allocation on Series X and record the console model, OS, SDK and compiler versions.

The probe and the Xbox SDK built with Visual Studio 2022 Build Tools 17.14.37,
LLVM 20.1.8, Ninja 1.13.2, the x64 Store CRT and Windows SDK 26100. The probe
deployed with the retail x64 UWP framework and used Device Portal for local
storage transfers. The installer guide records the required tools and commands.

## 5. Storage and DLC contract

Proposed application-relative layout; actual paths must come from platform APIs:

```text
Package/
  Game/                    Bundled variant's verified base assets
  Assets/                  Packaged project resources

LocalState/
  Import/                  User-supplied first-launch input
  Game/                    Importer variant's verified base assets
  DLCs/                    Writable internal library and download destination
  Updates/                 Optional compatible Ultimate content
  Saves/
  Config/
  setup.json               Versioned successful-preparation record

LocalCache/
  shaders/
  generated/
  logs/
```

LocalCache is disposable: clearing it must not remove imported assets, DLC, settings or saves.
Document backup/export because application-local persistent data is tied to the installation.

- [ ] Resolve game, user, cache, update and DLC roots before configuring runtime mounts.
- [ ] Support flat recursive STFS libraries and structured `<title_id>/<content_type>/<package>` roots.
- [ ] Preserve CON, LIVE and PIRS containers; do not require extracting each song.
- [ ] Retain package identity, metadata validation, collision policy and existing enumeration semantics.
- [ ] Provide a documented PC upload path into application storage using Device Portal; report transfer failures and incomplete uploads.
- [ ] Keep download staging outside discovery and atomically publish completed installs.
- [ ] Verify Refresh Songs sees additions and preserves already open package lifetimes.
- [ ] Probe USB enumeration, permissions and compatibility with the scanner's native file APIs; extensionless containers must remain usable.
- [ ] Handle missing or disconnected external storage without losing saves or modifying source packages.

Xbox does not support broadFileSystemAccess or standard folder-picker scenarios.
Do not base setup on either feature. Device Portal upload is the initial transfer candidate;
USB is a later hardware gate, including whether accessible files require import into local storage.

## 6. Implementation checklist and acceptance gates

| Step | Deliverable | Completion evidence |
| --- | --- | --- |
| X0 | Reproducible UWP toolchain and a minimal signed x64 package. | Build/package commands and a console deployment log; capabilities and available memory recorded outside the debugger. |
| X1 | Chosen UWP windowing, controller, audio and lifecycle architecture, including the SDL3 replacement boundary. | A console prototype presents D3D12 frames, reads a controller, plays continuous audio, and survives suspend/resume and reconnect. |
| X2 | Runtime compatibility port: memory mappings, packaged modules, UWP surface/presenter, writable paths, network and restart behavior. | Import/API audit, memory and graphics capability results, focused host tests, SDK patch replay, and desktop regression build. |
| X3 | First goal: bundled game package generated from verified local inputs. | Audited package contents; cold and warm boots, Xbox Series default glyphs, render scale and fixed display controls, song playback, Exit Game process shutdown, settings restart or manual relaunch, save persistence and compatible Ultimate acceptance on Series hardware. |
| X4 | Internal DLC storage and transfer workflow. | Flat and structured samples enumerate and play; refresh, download staging, duplicate handling and a representative large library pass on hardware. |
| X5 | First-launch asset importer with versioned setup state. | Missing/invalid input, valid import, interruption, insufficient space, warm reuse and application update cases pass without replacing a valid installation on failure. |
| X6 | Optional external USB library support. | Discovery and playback from an accessible USB root, reconnect/removal recovery and large-library measurements; record any copy-to-local requirement. |
| X7 | Literal on-console compilation feasibility spike described in section 7. | Explicit go/no-go result with executable-code, persistence, memory and compile-time evidence; asset importing alone cannot close this step. |
| X8 | Release documentation and platform acceptance matrix. | Reproducible packaging/deployment guide, save backup instructions, cache invalidation rules and per-model results; Xbox One remains unclaimed until independently tested. |

Run X0-X4 before treating the bundled build as delivered. X5 depends on that runtime
foundation. X6 and X7 are separate follow-on investigations; neither blocks the first goal.

For game/UI acceptance, first offer the test to the owner and wait before driving the UI,
unless autonomous testing has been authorized for that scope. Build the latest relevant target
before handing it over. No new host overlay is authorized by this plan; obtain explicit
authorization if a new host overlay is needed, and retain guest-native routes where applicable.

## 7. Literal on-console compilation research

The current build runs code generation and native compilation on the development host.
An Xbox-hosted compiler is a separate implementation with these gates:

- [ ] Prove Xbox support for the required generated-code capability and writable-to-executable transitions using UWP APIs and instruction-cache synchronization.
- [ ] Build a small in-process compilation and linking prototype; identify compiler, headers, runtime libraries and code-generator dependencies that must ship.
- [ ] Resolve generated code imports, relocations, function registration and exception/unwind metadata within the application sandbox.
- [ ] Persist compiled output and reload it after a full process restart, without assuming a DLL written into LocalState can be loaded through normal package-library APIs.
- [ ] Key cached output by input XEX fingerprint, compiler/code-generator version, runtime ABI and target architecture; reject stale or corrupt output.
- [ ] Measure total compiler/runtime memory, package size, storage usage, cold compilation time and warm load time against the deployed console's actual limits.
- [ ] Prove the full supported game can be compiled and reused before adopting the route as a delivery target.

Microsoft documents generated-code support through VirtualProtectFromApp with codeGeneration,
but writable/executable permissions cannot be enabled simultaneously. LoadPackagedLibrary
uses the package dependency graph. These API contracts establish design constraints, not proof
that a complete compiler and persistent loader will work on Xbox.

If the spike fails, record the specific blocker and retain the precompiled importer as a
separate deliverable. Never describe asset preparation or shader caching as CPU recompilation.

## 8. Validation and open questions

Record console model/OS, package mode, SDK patch stack, renderer capabilities, memory peaks,
frame-time distribution, audio continuity, startup times, DLC count and storage route.
Include cold/warm launches, cache deletion, app update, suspension, save recovery and library
refresh. Runtime performance and the full graphics feature set are currently unproven.

The first runtime uses native CoreWindow, Windows.Gaming.Input and XAudio2 with
D3D12. The title reports when a change takes effect on manual relaunch from
Dev Home. Open decisions include USB access, default import transfer format,
large-library memory limits and deployment of any native compiler prototype.

Capture implementation evidence under ignored `out/xbox-dev-mode/` and reference the exact
logs in step notes. Maintain the Windows release regression build with
`cmake --build --preset win-amd64-release`; that build is not Xbox validation.
Record Linux, macOS, iOS and unaffected graphics routes as tested or explicitly untested
when shared SDK code changes. Update build, toolchain, DLC and distribution guides as their
behavior becomes available, rather than presenting planned commands as working instructions.

## 9. Platform sources

Sources reviewed for the initial assessment on 2026-11-25; recheck during X0/X7:

- [Microsoft: Xbox UWP system resources](https://learn.microsoft.com/en-us/previous-versions/windows/uwp/xbox-apps/system-resource-allocation).
- [Microsoft: UWP development environment](https://learn.microsoft.com/en-us/windows/uwp/xbox-apps/development-environment-setup).
- [DirectX and UWP on Xbox Series X/S](https://walbourn.github.io/directx-and-uwp-on-xbox-series-x-s/), including the newer SDK requirement.
- [SDL3: Windows platform support](https://wiki.libsdl.org/SDL3/README-windows).
- [Microsoft: unsupported Xbox UWP features](https://learn.microsoft.com/en-us/uwp/extension-sdks/uwp-limitations-on-xbox).
- [Microsoft: Device Portal APIs](https://learn.microsoft.com/en-us/windows/uwp/debug-test-perf/device-portal-api-core), including application file uploads.
- [Microsoft: VirtualProtectFromApp](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualprotectfromapp).
- [Microsoft: LoadPackagedLibrary](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-loadpackagedlibrary).

## 10. Implementation evidence

### 2026-11-29

- **X0.** The standalone x64 WindowsStore/Ninja probe built with Visual Studio
  2022 Build Tools 17.14.37, x64 Store CRT libraries, clang-cl 20.1.8 and SDK
  26100. The 1.0.0.0 signed AppX passed the file inventory and signer check and
  deployed through Device Portal with the Microsoft-signed x64 VCLibs
  14.0.33519.0 framework. Device Portal returned install success and launched
  the probe outside the debugger on Xbox Series X, OS 10.0.26100.9673. The probe
  reported a 1 GiB memory limit and 4,661,248 bytes in use, successful D3D12
  feature-level 11.0 device creation, shader model 6.4 at the probe ceiling,
  resource binding tier 3, tiled resources tier 1 and 40 GPU virtual-address bits
  per resource and per process. After changing the probe's Dev Home app type
  to Game and relaunching, the same console reported 5,368,709,120 bytes
  (5 GiB) outside the debugger. A later Device Portal update restored the
  probe to the 1 GiB limit, so recheck its app type after updating. Series S
  validation remains open.
  Evidence in `out/xbox-dev-mode/` includes
  `probe-build.log`, `package-audit-x0.log`, `device-install-status.json`,
  `device-os.json`, `xbox-probe-x0.txt` and `xbox-probe-game-mode.txt`.
- **X1.** The 1.0.1.0 probe added a CoreWindow D3D12 swap chain, native
  Windows.Gaming.Input gamepad polling, and an XAudio2 looping PCM source.
  Device Portal updated and launched it on the same Series X. One foreground
  sample counted 1,086 successful presents, one connected gamepad and 872,640
  audio samples played. All three reported zero HRESULTs. The console check
  reported expected behavior when prompted to check the color, tone, controller
  reconnect and return from Home. The 1.0.2.0 report recorded 3,765 presents,
  three A presses and 3,016,800 audio samples. Its lifecycle counters remained
  zero, so an observed OS suspend/resume pair remains open. Evidence in
  `out/xbox-dev-mode/` includes `probe-x1-build.log`,
  `device-install-x1-status.json`, `xbox-probe-x1.txt`, and
  `xbox-probe-owner-check.txt`.
- **X2 memory validation.** The 1.0.2.0 probe created a named
  `0x120010000`-byte sparse section, mapped all nine guest views at
  `0x100000000`, and committed one 4 KiB page at section offset
  `0x100001000`. Writes through the raw and E-range views were coherent
  across all five physical aliases. The E-range view reported read-only
  protection while the raw view stayed writable, then restored read/write
  protection. The full title's peak budget remains open. See `probe-x2-build.log`,
  `device-install-x2-status.json` and `xbox-probe-x2.txt` in
  `out/xbox-dev-mode/`.
- **X2 runtime services validation.** The signed 1.0.3.0 probe precommitted
  the 512 MiB raw GPU view and verified its first and last pages in the
  1 GiB App configuration. It read the packaged manifest and completed
  native filesystem write, rename, readback and cleanup in both LocalState
  and LocalCache. It loaded a packaged x64 DLL and called its ABI export
  through `LoadPackagedLibrary` and `GetProcAddress`. These tests pass on the
  Series X probe. The game runtime and full-title memory measurements remain
  open. See `probe-services-build.log`, `device-install-services-status.json`
  and `xbox-probe-services.txt` in `out/xbox-dev-mode/`. The asset-free
  archive, signature and two packaged binary hashes passed the final
  `package-audit.log` check.
- **X1/X2 design, static.** Start with CoreWindow and
  `CreateSwapChainForCoreWindow`, Windows.Gaming.Input and a native audio
  provider. Preserve the SDK's separate UI, input and audio interfaces.
  The desktop D3D12 presenter exposes HWND surfaces and the D3D12 provider
  dynamically loads system DLLs. A UWP route needs a CoreWindow surface and
  permitted graphics imports. The title itself links SDL for parts of boot,
  display and input, so those call sites also need a platform boundary.
  The next runtime step is to integrate the native UI, input and audio
  providers and CoreWindow graphics surface into a UWP SDK target, then
  validate representative translated DXBC 5.1 pipelines. The SDK module
  loader needs the packaged-library route. Windows process launch, restart,
  WinHTTP and image decoding each require an API audit. The Windows release import inventory records SDL3,
  `CreateWindowExW`, `CreateProcessW` and `ShellExecuteW` in the title
  and `LoadLibraryW` in the SDK base and D3D12 modules. Those dependencies
  define part of the UWP port boundary. See
  `out/xbox-dev-mode/desktop-import-audit.log`.
- **X3–X5 design, static.** Resolve package, LocalState and LocalCache roots
  before the title configures mounts and scans DLC. Reuse the host tool and
  fingerprint split, the transactional STFS/extracted-source importer, and the
  existing DLC scan and staging rules. Device Portal can upload into an
  app-created inbox. Verify the completed input there and publish atomically to
  the live DLC root so recursive discovery cannot see an incomplete transfer.
  Probe native file access in the AppContainer before reusing the desktop
  filesystem and importer utility objects. [Device Portal file API](https://learn.microsoft.com/en-us/windows/uwp/debug-test-perf/device-portal-api-core#upload-a-file).
- **X2 implementation.** The `xbox-uwp-amd64-release` preset uses the x64
  Store CRT, WindowsApp imports and native host code generation and verification
  tools. SDK patch 0105 builds the CoreWindow UI and D3D12 swap-chain route,
  Windows.Gaming.Input and XAudio2. It selects packaged DLL loading,
  app-compatible file and fiber calls, and structured exception handling on
  guest execution stacks. The title prepares package, LocalState and LocalCache
  paths before mounting content. Xbox fixes fullscreen, uses the system text
  input pane and applies restart-required settings on manual relaunch.
  The standalone SDK Release build and install passed (`sdk-build-ffmpeg.log`,
  `sdk-install.log`). In a disposable pinned checkout, the standard applier
  replayed 77 SDK patches and the nested FFmpeg patch. A second check found
  zero files needing updates (`sdk-clean-replay.log`). A host smoke exercised
  a handled guest exception and continuation on a fiber (`sdk-seh-host-smoke.log`).
  The console still needs
  full runtime validation of translated pipelines, frame/audio continuity,
  AppContainer network access, memory and guest behavior. Native thread redirect
  is unavailable on this route. The app event pulse uses set/reset. No new
  Linux, macOS or iOS build was run for this port.
- **X3 private bundle.** The full title passed the WindowsStore Release build
  with strict toolchain checks against the locally installed patched SDK and
  cached codec sources (`game-build-verified.log`). MakeAppx and
  SignTool produced `RBBlitz.DevModeBundled.x64.appx` version 1.0.0.0. The audit
  verified the signature, matching hashes for all 17 runtime images and the
  three retail inputs, and the blocked desktop import list. The packager
  validated 12 controller schemes and staged the offline feed and notices
  (`bundled-package.log`, `bundled-package-audit.log`). Xbox Device Portal
  confirmed installation and the registered package identity on Series X
  (`device-install-bundled-status.json`, `device-package-bundled.json`). The
  device still needs Game-class launch, cold and warm boots, menu and playback,
  save and relaunch, and compatible Ultimate acceptance.
- **X3 first game launch.** The Series X log shows the package opening its
  content and creating the D3D12 presentation path and guest address space.
  Guest thread creation then returned `ERROR_COMMITMENT_LIMIT` (`0x5AF`) and
  the GPU command thread recorded a write access violation in `XBSC_XS.dll`
  (`first-crash/game.log`). The log did not include the package's memory
  limit. SDK patch 0105 now uses a 16 MiB reservation with lazy commitment
  for the Xbox guest host threads. A Windows host smoke measured commit for
  four suspended threads dropping from 67,272,704 to 114,688 bytes
  (`stack-commit-host-smoke.log`). The title logs memory usage and limit before
  starting the guest. [Microsoft thread stack size](https://learn.microsoft.com/en-us/windows/win32/procthread/thread-stack-size).
- **X3 follow-up bundle.** The WindowsStore build and clean SDK patch replay
  passed after the stack change (`game-build-stack-fix.log`,
  `sdk-stack-budget-replay.log`). Signed version 1.0.1.0 passed the package
  audit and Device Portal confirmed the in-place update
  (`bundled-stack-fix-audit.log`, `bundled-stack-fix-deploy.log`). This build
  uses the mobile Render Scale profiles, the Xbox Series default, a native
  exit request after teardown, and the manual restart prompt. The Windows
  Release build and all six focused settings, menu and restart tests passed,
  including the new Xbox policy case (`windows-stack-fix-build.log`,
  `windows-stack-fix-tests.log`). The next launch must confirm the Game-class
  limit and determine whether the driver failure remains.
- **X3 second launch.** Version 1.0.1.0 started the guest at 899,022,848 bytes
  in use with the 1,073,741,824-byte App limit. The earlier thread-creation
  errors did not recur. The Xbox Series scheme loaded, then the GPU command
  thread hit a breakpoint in `umd12ddi_arden.dll`. The SDK return address
  `rexgpu-xenos-d3d12.dll+0xA6C34` is immediately after the command queue's
  `UpdateTileMappings` call from the sparse shared-memory allocation path.
  The run confirms a later failure at the App limit. Retry after setting this
  package to Game and confirm the granted budget in the new startup log.
  See `second-crash/game.log` and `second-crash/session-info.txt`.
- **X3 verified Game-mode retry.** Version 1.0.1.0 started the guest at
  900,800,512 bytes in use out of 5,368,709,120. The same `UpdateTileMappings`
  breakpoint recurred with the Game budget (`game-mode-retry/game.log`).
  A temporary `LocalState/Config/rb_blitz.toml` sets
  `gpu.d3d12.tiled_shared_memory = false` for the next launch. The setting
  selects the existing committed 512 MiB shared buffer. Device Portal readback
  matched the uploaded config (`committed-buffer-trial/config-readback.toml`).
- **X3 committed-buffer trial.** Game mode reached Press A and completed
  native content discovery. The log recorded 440 boot frames and successful
  extraction of 210 shaders and 437 D3D12 RTV recipes. During post-A pipeline
  preparation, the first warm-up PSO succeeded. Three milliseconds later the
  GPU thread observed `DXGI_ERROR_DRIVER_INTERNAL_ERROR` (`0x887A0020`). The
  remaining PSO failures followed device removal (`committed-cache-failure/game.log`).
  The successful PSO path calls `ID3D12PipelineState::GetCachedBlob` when native
  blobs are enabled. Another Series X UWP hardware investigation documents
  device removal from that call. The next trial disables native PSO blobs and
  retains portable shader preparation. Device Portal verified both runtime
  settings in `native-blob-off-trial/config-readback.toml`.
  [Series X UWP driver investigation](https://github.com/temamumtaza/eden-xbox/blob/xbox/%64ocs/xbox/xbox_internal.md#L329-L337).
- **X3 graphics package.** Version 1.0.2.0 sets committed shared memory and
  disables driver-native PSO blobs on Xbox. The Xbox and Windows Release
  builds, six focused Windows tests and the signed AppX audit passed
  (`game-build-native-blob-off.log`, `windows-native-blob-off-build.log`,
  `windows-native-blob-off-tests.log`, `bundled-native-blob-off-audit.log`).
  The Game-mode test uses the installed 1.0.1.0 package and the verified
  temporary config. Console cache completion remains open.
- **X3 portable-cache acceptance.** With native PSO blobs disabled, the
  installed 1.0.1.0 reused the extracted shader data and all four recipe sets.
  D3D12 prepared 437 of 437 required pipelines in 31,726 ms, with zero
  failures or missing entries. The game released the startup gate, reached
  the splash menu and entered Settings. Device Portal still listed the title
  process (`native-blob-off-trial/game.log`). The trace attributed 34,464
  microseconds of cumulative CPU time to shader translation and 126,701,486
  microseconds across workers to graphics pipeline creation. Measure a full
  warm relaunch before evaluating a separate Xbox-local D3D12 pipeline library.
- **X4 transfer validation.** Device Portal uploaded a text canary to the
  probe's `\LocalState`. Its downloaded SHA-256 matched the source and
  the canary was removed. Device Portal's `path` query needs the leading
  backslash for this folder. See `out/xbox-dev-mode/device-transfer-audit.log`.
  A second canary confirmed size reporting and same-folder rename, then
  returned the original SHA-256 after the rename and was removed
  (`device-transfer-rename.log`). App-side staged publishing is open, along
  with game checks for flat and structured enumeration and playback.
- **Series X rendering.** The UWP x64 release uses a 1440p default with the
  Series X Game memory budget and offers 4K as a manual preset. The active
  HDMI mode limits the selected back buffer. The render-policy check covered
  all four preset sizes, the 1080p CoreWindow fallback, and legacy native
  preferences. The Xbox Release build and replay of 93 SDK patches plus the
  FFmpeg patch passed. Locked Ninja dependency files blocked the full
  Windows x64 regression build. This pass did not build Linux, macOS or iOS.
  Device Portal registered the signed update as Rock Band Blitz and its
  settings file matched the pre-update copy. The game release is 0.1.0 and
  the AppX identity version is 1.0.2.0.
  Console gameplay cadence at 1440p and 4K remains open.
- **Series X scaled resolve breakpoint.** After the first presented frame,
  the GPU thread hit a driver breakpoint while mapping tiles for a scaled
  resolve at 2x. The installed 1.0.2.0 was using a 1920x1080 render profile,
  Game-class memory, and committed guest shared memory. The prior 1.0.1.0
  log also recorded a breakpoint on this startup route. Device Portal
  readback verified a temporary 1x override on both axes in the runtime
  config. The saved render presets remain available and relaunch
  verification is pending.
- **Xbox Ultimate and committed resolves.** The recovery session logged
  about 59 gameplay frames per second at 1x. The follow-up UWP x64 build
  uses committed D3D12 buffers for the active scaled-resolve ranges. Replaced
  ranges remain allocated until their submission fence completes and count
  toward the 768 MiB ceiling. The signed build contains the verified
  Ultimate 2.11 archives and uses Ultimate as the Xbox default. The Xbox
  Release builds, signed AppX checks, range allocator test and replay of
  94 SDK patches plus FFmpeg passed. The Windows x64 D3D12 module also
  built, and the settings service and range allocator tests passed.
  Linux, macOS and iOS were outside this validation pass. Native 4K
  gameplay timing remains open.
- **Ultimate deployment and app classification.** Device Portal installed
  AppX identity 1.0.2.1 in place. Both 4K profiles and Ultimate were selected
  and verified. The launch mounted Ultimate with patch mask `0x7` and
  requested a 3840x2160 surface. The console granted the 1 GiB App budget
  after the update. The base 512 MiB shared buffer allocation failed before
  the first scaled resolve. A 4K run requires the Game classification.
- **X6 design, static.** The documented removable-storage API depends on a
  manifest capability and file-type associations. An extensionless STFS sample
  and direct native file access both remain hardware checks.
  [Removable storage API](https://learn.microsoft.com/en-us/uwp/api/windows.storage.knownfolders.removabledevices).
- **X7 research, static.** Rechecked `VirtualProtectFromApp` and
  `LoadPackagedLibrary`. The documented route requires `codeGeneration`,
  separate write and execute transitions, and an instruction-cache flush.
  The package dependency graph limits normal dynamic loading, so a warm
  re-launch must prove a distinct persisted-code loading route. Feasibility
  on retail Xbox hardware remains open. [Memory protection API](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualprotectfromapp) ·
  [Package library loading API](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-loadpackagedlibrary).
- **Windows regression.** The Windows AMD64 release preset completed
  with serial build scheduling after a runtime DLL copy failure during the
  parallel retry. All eight focused CTests passed after the build, covering
  shader asset resolution, display modes, DLC layout and library, restart,
  and the three payload tests. See `windows-release-serial.log` and
  `windows-focused-tests.log` under `out/xbox-dev-mode/`.
- **Post-port Windows regression.** `win-amd64-release` completed with
  parallel compilation and serialized linking/runtime copies. All 13 selected
  CTests passed, covering controller input, display mode, DLC, restart, crash
  diagnostics, toolchain, payloads, shader resolution and coverage, and
  native song audio. See `windows-runtime-final.log`, `windows-runtime-tests.log`
  and `windows-runtime-media-tests.log` under `out/xbox-dev-mode/`.
- **Documentation.** The checker reports 13 existing errors for stale links
  to the Linux/macOS plan. Xbox links resolve and `git diff --check` passed.
  See `out/xbox-dev-mode/docs-check.json`.
