# Xbox startup device reset

Current status: the repeated guest-heap startup crash was isolated to shared
mapped commitment. Importer 1.0.10.0 uses private reservations for unaliased
virtual heaps and is deployed for console verification. Its headless regression
test passes 85 checks. The December 25 runtime reproduced the GPU reset during
the first UI-only paint. Full console boot acceptance is still pending.

Read-only Device Portal collection on 2026-12-20 captured two startup crashes
from importer package `RBBlitz.DevModeImporter_1.0.6.0_x64__z3p2k8zyxrehm`, build
`rexglue-v0.11.0-xbox-uwp-amd64-Release@20261220_1728`, on Xbox Series S.
Raw evidence is in `out/diagnostics/xbox-series-s/startup-crash/` (ignored).
Times below are the timestamps written by the game.

## Observed failure

| Capture | Failure timestamp | Result |
| --- | --- | --- |
| `previous.log` | 14:15:04.649 | Swap-chain presentation returns `0x887A0005`, device removal reason `0x887A0007`; graphics-device-loss handling aborts the process. |
| `game.log` | 14:15:18.634 | The same presentation and device-removal errors, followed by `SIGABRT`. |

`0x887A0005` is `DXGI_ERROR_DEVICE_REMOVED`; `0x887A0007` is
`DXGI_ERROR_DEVICE_RESET`. These identify a lost/reset graphics device, but do
not identify the responsible GPU command or resource. See Microsoft's
[DXGI error reference](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/dxgi-error).
The CPU backtrace records the renderer's fatal handling of that loss.

Both sessions report a 5120 MiB Game memory limit and approximately 5110 MiB
headroom at startup. The latest session loads the retail XEX with the expected
identity, mounts the Ultimate payload, and starts the guest. The import marker,
retail executable, base archive directory and Ultimate directory are present in
`LocalState/Game`. This collection did not rehash the complete installed archives.

The earlier session fails during controller-package discovery and the native
loading display, before the guest graphics command processor initializes. The
later session fails while initializing graphics helpers. Its subsequent depth
store root-signature and render-target-cache failures occur after device loss;
they do not establish the cause of the reset.

Both sessions start Performance at 1080p with a 1440p ceiling. Neither reaches
an adaptive resize. The evidence does not establish that resolution scaling,
shader-cache contents, or the Performance default caused the failure.

## Evidence limits and next diagnostic

The portal's crash-dump inventory contains only a zero-byte dump dated
2026-12-06. There is no usable current dump or GPU breadcrumb/page-fault report
in the collected logs. A diagnostic build should capture available D3D12
validation and device-removal data before fatal handling, then reproduce a
startup and correlate the first GPU fault with the submitted commands. Existing
logs alone cannot justify a renderer fix or a rendering-quality restriction.

No console files, settings, package installation or runtime policy were changed.
No game launch or UI navigation was performed during collection. No executable
code changed, so no build or unit-test run was required.

## Acceptance coverage

The existing `XBOX-RENDER-01` cold/warm launch journey in
`scripts/acceptance/adaptive_video_coverage.json` covers this failure boundary;
`ADAPTIVE-01` remains blocked before a usable menu. Existing-install startup
after successful import and a second launch both need console verification
after a fix. Full-song, input, saves and adaptive-rendering acceptance remain
unverified. No new E2E case is required for this diagnostic-only collection.

## Diagnostic build 1.0.7.0

Importer 1.0.7.0 adds SDK patch 0143 and was installed in place through Device
Portal. The portal returned successful deployment and listed
`RBBlitz.DevModeImporter_1.0.7.0_x64__z3p2k8zyxrehm`. The package identity and
publisher subject are unchanged. Configuration, saves and the prior signed
importer were backed up under the capture's `build/` directory before deployment.
No uninstall was performed. The imported game marker, executable, archive
directory and Ultimate directory remain present after the update.

`LocalState/Config/rb_blitz.toml` now enables
`gpu.d3d12.device_lost_diagnostics`; its uploaded bytes were read back and
verified. Remove that key or set it to false after the investigation.
CPU validation and DRED tracking may affect timing, so this configuration is
for fault diagnosis rather than performance measurements.

The option defaults off in the SDK. It requests DRED and CPU validation before
device creation, checks interface availability, logs validation warnings/errors
when available, names paint objects and UI textures, and reports initial paint
submissions. Device loss in the presenter now collects diagnostic data before
the fatal callback, including nodes with zero completed operations. The richer
report includes nearby command operations, page-fault addresses and matching
live/recently freed allocations. Guest-processor loss uses the same report when
the option is enabled. Ordinary guest diagnostics are retained otherwise.
Unsupported console interfaces are logged explicitly and do not block startup.

Validation receipts are in `out/diagnostics/xbox-series-s/startup-crash/build/`:

- Xbox UWP AMD64 Release and Windows AMD64 Release builds passed.
- Full SDK replay passed: 115 SDK patches and the nested FFmpeg patch, with
  zero files needing updates.
- `d3d12_fence_sync` and `crash_diagnostics` CTests passed (2/2). These cover
  existing fence/crash handling, not Xbox DRED availability or the root cause.
- Importer audit, packaging and signing passed. All 17 packaged runtime binaries
  matched the Xbox build by SHA-256; the manifest version is 1.0.7.0.
- Device Portal installation and diagnostic-config readback passed.

The implementation applies only to D3D12 on Windows and Xbox; no Vulkan or
MoltenVK behavior changes. Other native targets were not built. No new
player-visible flow or E2E case was added: `XBOX-RENDER-01` remains the affected
startup case and `ADAPTIVE-01` remains blocked pending boot acceptance.
Console execution is pending a manual launch. No startup fix or root-cause
finding is established by these build/deployment checks.

## First diagnostic launch

The manual 1.0.7.0 launch produced a new session at 14:31:56, build
`rexglue-v0.11.0-xbox-uwp-amd64-Release@20261220_1926`. Its DRED settings,
debug layer, info queue, validation callback and device DRED interfaces all
returned `S_OK`. Evidence is under `diagnostic-run/` in the local capture.

This attempt has a different first failure. At 14:32:01.383,
`VirtualAllocFromApp` could not commit 160038912 bytes at host `0x140800000`
(guest `0x40800000`), returning Win32 1455 (`ERROR_COMMITMENT_LIMIT`). The guest
heap allocation failed, then the title wrote to guest address zero at
14:32:01.389 and raised an access violation. CPU validation emitted only
buffer initial-state warnings before this failure. The presenter continued
successfully presenting loading-screen frames afterward. No device-reset
report is present in this capture, so it does not establish the cause of the
earlier GPU resets.

Immediately before guest launch the logged App memory usage was 940609536
bytes against an App limit of 5368709120 bytes. That receipt does not contain
the actual commitment limit at the failing allocation. Microsoft documents
that Xbox may initially grant a smaller commitment limit that grows as memory
is released; the expected limit is separate from the current one. See
[ExpectedTotalCommitLimit](https://learn.microsoft.com/en-us/uwp/api/windows.system.appmemoryreport.expectedtotalcommitlimit).
Transient commitment pressure and validation overhead remain hypotheses until
the current/expected commitment and actual usage are captured at failure.

The next diagnostic iteration records those counters before guest launch and
on failed Xbox host allocations, preserving the original Win32 error. It also
allows CPU validation to be disabled while retaining DRED, to compare a path
closer to the ordinary build. The allocation receipt is folded into its
existing owner, SDK patch 0105; 0143 retains D3D12 fault capture. An exact-link
map is enabled for the Xbox diagnostic binary to resolve future CPU frames.
These are diagnostic changes; they do not lower render quality, reduce the
guest heap or impose a new memory budget.

## Diagnostic build 1.0.8.0

The second diagnostic iteration passed Xbox UWP AMD64 Release and Windows
AMD64 Release builds. Full-stack replay again passed with 115 SDK patches
and the nested FFmpeg patch, zero updates. Importer audit, signing and the
17-file runtime hash comparison passed. The Xbox executable's exact-link
map is retained at `out/build/xbox-uwp-amd64-release/rb_blitz.map`; the
executable/map hash receipt is in `build/r2-symbol-receipt.json`.

Device Portal reported installation success for 1.0.8.0. Before the next
launch, it listed 1.0.8.0 for DefaultAccount and the prior 1.0.7.0 for UserMgr0;
the next session's executable path must confirm the active version. No user
registration was removed. The configuration was read back with both
`device_lost_diagnostics = true` and `device_lost_validation = false`.
The next manual launch remains pending; no root cause for the original GPU
reset has yet been established.

## Second diagnostic launch

The session beginning at 14:48:08 confirms importer 1.0.8.0 and build
`rexglue-v0.11.0-xbox-uwp-amd64-Release@20261220_1934`. CPU validation was off;
DRED tracking and the device DRED interface were available. The same host
commitment failed at 14:48:13.521, followed by the guest null write.

At the failed 160038912-byte request, the current and expected commitment limits
were both 5368709120 bytes. Total commitment was 1746378752 bytes, private
commitment 1123631104 bytes, and App usage also 1746378752 bytes. The evidence
does not support an exhausted 5 GiB App commitment cap or a temporarily smaller
current commitment limit in this run. It also reproduces without CPU validation.

The exact-link map resolves the CPU fault to `sub_8246F948+0x117`, called from
`sub_82459D58+0x3b3`. Generated code shows the heap initializer derives its
first block from the allocation pointer and writes through it; a zero result
reaches that code. The host executable, map and resolved frame receipt are
retained under `diagnostic-run-r2/` so subsequent links cannot invalidate them.

A headless Windows FromApp API smoke (`build/commit-smoke.cpp` and its log)
passed the same nine-view layout, 512 MiB physical precommit, physical alias
coherence and the exact 160038912-byte mapped commit. A second region committed
in 1 MiB calls, including its shorter last call, and an equivalent temporary
private allocation also passed. That establishes host functional behavior,
not Xbox acceptance.

## Controlled allocation probe

Diagnostic 1.0.9.0 adds default-off `diagnostics.xbox_commit_probe` in the
existing Xbox memory owner, patch 0105. On the first bounded read/write mapped
commit failure it records `VirtualQuery` and global memory counters, attempts
and releases an equivalent temporary private allocation, retries the original
span with `VirtualAlloc2FromApp`, then tries 1 MiB mapped commits if necessary.
Only the full original span counts as success. Partial mapped commitment stays
owned by the existing section until shutdown, and the original failure is
returned if the span cannot be completed. The probe runs at most once and only
for requests between 1 and 256 MiB. It does not reduce the requested bytes or
alter guest addresses, renderer quality or the App budget.

The corrected 1.0.9.0 Xbox UWP build and the Windows AMD64 Release build
passed. SDK replay passed again (115 patches, zero updates, plus nested
FFmpeg). The first Xbox compile receipt contains a warning-as-error from an
incomplete Windows structure initializer; the corrected retry receipt is
`build/xbox-build-r3-retry.log`. The headless FromApp smoke passed.
Importer audit/signing and all 17 packaged binary hashes passed, and Device
Portal listed 1.0.9.0 after successful deployment. Uploaded configuration
readback confirmed DRED on, CPU validation off and the commit probe on.
The next manual launch is pending. The existing `XBOX-RENDER-01` launch case
remains blocked; these diagnostic-only changes introduce no player flow.

## Root cause and 1.0.10.0 correction

The 1.0.9.0 session confirms the allocation problem is specific to mapped
backing, rather than a lack of equivalent private commitment. At 15:02:25.133,
the failed host range was reserved `MEM_MAPPED` memory with 796917760 bytes
available in that region. Global counters reported 4290781184 bytes of free
physical memory and 4193804288 bytes of available commitment. An equivalent
160038912-byte private reserve-and-commit succeeded and released successfully.
The same mapped span failed through `VirtualAlloc2FromApp`; smaller mapped
commits stopped after 148897792 bytes, short of the requested span. The title
then wrote through the failed allocation's zero result during heap initialization.

The runtime unnecessarily placed its two unaliased virtual heaps in the shared
section used by physical and executable aliases. Patch 0144 reserves only those
unaliased views privately on Xbox. Backing-interval overlap determines sharing,
with compile-time checks that the existing physical and executable views keep
their aliases. Guest addresses, requested heap size, protections and renderer
settings retain their values. Address-space cleanup releases private views once;
individual virtual-heap allocations no longer try to release the containing view.
Partial setup cleanup clears released pointers before another base is attempted.

Patch 0144 is a distinct storage-policy responsibility from 0105's platform API
integration and 0143's GPU fault capture. The temporary allocation comparison
code and `diagnostics.xbox_commit_probe` setting are retired from 0105. The
console configuration no longer contains that setting. Allocation-failure
counter reporting and opt-in DRED diagnostics remain available.

Validation:

- Xbox UWP AMD64 Release and Windows AMD64 Release builds passed.
- Full replay passed: 116 SDK patches, zero updates, plus the nested FFmpeg patch.
- `xbox_guest_view_backing` passed all 85 checks. It verifies interval edges,
  nine exact-address views, the original 160038912-byte private commitment,
  protection, decommit/recommit, physical/executable coherence and complete cleanup.
  The test is headless and uses the same allocation/release helpers as Xbox.
- Importer audit/signing and all 17 packaged runtime hashes passed. Device Portal
  reported successful installation and listed 1.0.10.0. Diagnostic-config readback
  confirmed DRED enabled, CPU validation disabled and no allocation probe.

Evidence uses `build/*-fix.*`, `build/private-views-tests-final.log` and
`build/package-verification-fix.json`. The changed backing policy is Xbox-only;
desktop Windows compiled and ran the helper regression, while Linux, macOS,
iOS and Android native builds were not run. The existing `XBOX-RENDER-01`
cold/warm launch case now includes the private-view receipt and host regression.
Its device adapter and synchronized recording remain unavailable; manual console
boot verification is pending. `ADAPTIVE-01` and full-song acceptance remain open.

## December 25 Series S session

Device Portal confirmed importer 1.0.10.0 and runtime build
`rexglue-v0.11.0-xbox-uwp-amd64-Release@20261225_1942`. Both virtual heap views
used private backing. On paint submission 1, the UI geometry pool could not
create its 2 MiB upload buffer. That failure occurred while recording the
command list, before its submission. Presentation then reported
`DXGI_ERROR_DEVICE_REMOVED` with reason `DXGI_ERROR_DEVICE_RESET`. DRED returned
no breadcrumb nodes or page-fault address.

The December 20 1.0.9.0 diagnostic session had presented the same 2560x1440
UI-only surface successfully before the later guest heap failure. The
December 25 upload error could reflect a device already lost or a failure
during resource creation. Patch 0143 now records the upload HRESULT and samples
device status before and after a failed upload allocation. The first four Xbox
paints also sample device status around UI recording and queue submission.
These samples use the existing opt-in device-loss diagnostics.
