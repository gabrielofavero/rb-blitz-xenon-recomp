# Xbox Dev Mode builds

The x64 UWP probe reports process memory, sparse guest mappings, D3D12
capability, presentation, controller input and audio on a retail Xbox in
Developer Mode. It builds independently of ReXGlue and needs no game files.
The [Xbox port record](../../docs/plans/finished/2026-11-25-xbox-dev-mode-release-plan.md)
covers the probe and bundled build. The [first-launch importer plan](../../docs/plans/finished/2026-12-03-xbox-first-launch-importer-plan.md)
tracks the importer and its console acceptance.

## Build the game

On Windows, `./dev.ps1 build-xbox` builds and signs the importer, installs it
through Xbox Device Portal at `https://xbox:11443/`, and verifies the installed
AppX version. Use `./dev.ps1 build-xbox -DeployOnly` to install the existing
signed AppX, or `./dev.ps1 build-xbox -NoDeploy` to build and sign locally.
Add `--bundled` to select the private bundle or `-ConsoleIp HOST` to target
another console.

Use the tools listed below and the LLVM `clang` and `clang++` drivers. Prepare
the SDK patch stack and the verified local base game using the Windows
[build guide](../../docs/tech-guides/build-and-run.md). Build the native desktop
tools before opening the Store environment. The Xbox build runs the desktop
ReXGlue generator, fingerprint, toolchain, controller artwork and importer
configuration tools. ReXGlue reads the verified Xbox 360 `game/default.xex`
on the PC and generates source from its PowerPC code. The Store toolchain
compiles that source and the runtime into native x64 binaries shared by both
game package modes.

From a native x64 developer command prompt at the checkout root:

```bat
cmake --build --preset win-amd64-release
cmake --build --preset win-amd64-release --target rb_blitz_native_embed_config
```

From a fresh command prompt at the checkout root, initialize the Store target:

```bat
call "<Visual Studio>\VC\Auxiliary\Build\vcvarsall.bat" x64 store 10.0.26100.0
cmake --preset xbox-uwp-amd64-release
cmake --build --preset xbox-uwp-amd64-release --target rb_blitz
```

## First-launch importer

Build the AppX with the Xbox binaries and project resources from a prepared
checkout. The package audit checks the AppX inventory for game input before
signing.

The Xbox shell displays the standalone logo during launch. Both game package
modes continue into their regular startup screens without an extended artwork
screen. UWP centers the shell image at its prescribed size.

```powershell
pwsh -NoProfile -File installer/xbox/package.ps1 -Mode Importer -SdkVersion 10.0.26100.0
```

The output is `out/xbox-dev-mode/RBBlitz.DevModeImporter.x64.appx` with a
matching public `.cer`. Install the AppX in Xbox Device Portal with the x64
UWP VCLibs framework if requested. The command-line alternative is
`installer/xbox/deploy.ps1 -Mode Importer -Address <Xbox IP>` with `-Pin` if
the console requests pairing. For repeat deployments, use a development
signing certificate with subject `CN=RB Blitz Dev Mode Importer` and supply
its `-SigningThumbprint` when packaging.

1. In Dev Home, highlight Rock Band Blitz, press **Menu**, and open **View
   details**. Set **App type** to **Game**. The first-launch screen in App mode
   gives these instructions. If it is open, quit from the Xbox guide before
   setting the app type. Check it again after updating the package.
2. Launch the importer in Game mode to create `LocalState/Import`. If input
   is missing, leave the setup screen open while you upload the files.
3. In Device Portal's file explorer, open the importer
   package's `LocalState/Import`. Copy one full retail Xbox 360 STFS package,
   with or without a filename extension. You can also use an extracted retail
   folder containing `default.xex`, `gen/main_xbox.hdr`, and
   `gen/main_xbox_0.ark`. Keep that folder structure. To install Ultimate from
   a local archive, upload the pinned Ultimate 2.11 Xbox ZIP alongside the
   retail source.
4. Wait for the uploads to finish. Setup checks the import folder while it waits
   for the retail source. If a ZIP is also present, it shows both inputs and offers to install
   them. With only retail present, choose **Download Ultimate** to download the
   pinned release from GitHub, or **Skip Ultimate** to install retail. Setup then
   offers **Use Default** for `LocalState/DLCs` or **Choose DLC Folder** to open the
   Xbox picker. Setup shows progress while it verifies and imports the
   selected data. If you quit or cancel, relaunch to retry setup. Keep the
   input files available until setup reports success.
5. Continue into the game after setup succeeds. The game reads the verified
   copies from `LocalState/Game` and opens directly on subsequent Game-mode
   launches while that installation is valid. To reclaim space, remove the
   original STFS package or extracted folder and optional ZIP you uploaded to
   `LocalState/Import`. Keep `LocalState/Game` and your configuration, saves,
   DLC, and updates.

## Private bundled build

Use the same Xbox game binaries and package the verified base game and
Ultimate files from your local checkout.

```powershell
pwsh -NoProfile -File installer/xbox/package.ps1 -Mode Bundled -SdkVersion 10.0.26100.0
```

The packager verifies the retail XEX and two base-game archives from `game/`
and the Ultimate 2.11 archive pair from `game/ultimate/gen/`. The bundle
starts in Ultimate by default and applies the mod's executable changes to
the verified retail entrypoint at runtime. Use `-GameDir` to stage another
local copy of the same files. Keep the private
`out/xbox-dev-mode/RBBlitz.DevModeBundled.x64.appx` local. For repeat deployments, use a development signing
certificate with subject `CN=RB Blitz Dev Mode Bundled` and supply its
`-SigningThumbprint`.

Install the bundled AppX from Xbox Device Portal with the VCLibs framework if
required. The command-line alternative is `installer/xbox/deploy.ps1 -Mode Bundled`
with `-Address` and, when requested by the console, `-Pin`. In Dev Home set
**App type** to **Game** before starting the package. An in-place update
can reset the classification to App. When the Xbox reports an App-sized memory
budget, startup stops at a warning on Series X|S. Close the game through Xbox,
change **App type** to **Game**, and relaunch. The private bundle reads
`Game/` in the AppX.

## Data, rendering, and diagnostics

Both game packages store configuration, saves, DLC by default, and optional
updates in LocalState. Logs and shader data use LocalCache. Download the
current session log from `LocalCache/Diagnostics/game.log` in Device Portal.

For a startup GPU fault investigation, add this to
`LocalState/Config/rb_blitz.toml` before launching a diagnostic-capable build:

```toml
[gpu.d3d12]
device_lost_diagnostics = true
# Keep true for validation messages; false captures DRED without CPU validation.
device_lost_validation = true
```

The log records `gpu_fault:` capability checks, initial paint submissions,
available DRED breadcrumbs and page-fault allocations, plus `gpu_validation:`
warnings/errors when the system exposes a validation layer. Unsupported
interfaces are reported explicitly. This includes loading-screen failures
before the guest graphics processor starts. Diagnostic validation and tracking
can change timing; use ordinary builds/settings for performance measurements.
Remove the key or set it to false after capture and restart the game.

Xbox host allocation failures also log the current and expected commitment
limits, actual commitment, and App memory usage. The expected Game budget can
differ from the commitment available during startup.

The Xbox runtime reserves the two unaliased virtual heaps as private memory.
Executable and physical aliases retain shared backing. This avoids the mapped
commitment failure observed below the overall App memory cap without reducing
the guest heap or render settings.

The Xbox App-mode screen offers **Exit Game**. When the game is installed,
**Advanced** contains **DLC Path**, **Restore default settings**, and **Restore
Performance+**. Restoring settings keeps DLC and saves. **DLC Path** opens the
Blitz folder browser. Choose a folder on the drive to read DLC in place. If Xbox
requires permission to see the folder, select **Grant Folder Access** and grant
Blitz access to the folder. The grant is saved for future launches.

The selected path is saved in `LocalState/dlc-path.txt`. If the folder is
read-only, in-game downloads go to `LocalState/DLCs`. Blitz also scans that
folder for previously downloaded DLC. Reconnect a disconnected drive and
relaunch Blitz to use its library again. Remove `dlc-path.txt` while the game is
closed to restore the default permanently.

### Video presets

**Video → Resolution** selects a fixed internal resolution for menus and gameplay.
The caption shows the requested dimensions. Manual choices survive upgrades.
Changing modes takes effect during play when the new resources fit in memory.
Frame rate changes alone never trigger a resolution switch.

| Console | Default | Other internal heights |
| --- | ---: | --- |
| Series X | 1440p | 1080p, 2160p (Test), 720p (Safe) |
| Series S | 1440p | 1080p, 720p (Safe) |
| One X | 1080p | 720p (Safe) |
| One, One S and unidentified models | 720p | 1080p |

These are the maximum preset heights with a Game memory allowance of at
least 4 GiB. Lower allowances use 720p. Display limits apply except that
Series S supports 1440p supersampling on 1080p displays. Each height appears
once. The importer's **Restore Performance+** action still selects 720p.

Series S uses a 1080p presentation surface even on a 4K signal. At 1440p,
the game downsamples the image into that surface to smooth edges. The overlay
shows the internal and HDMI heights, so it can read 1440p / 2160p in this
configuration. See the [model review](../../docs/performance/xbox-video-presets.md)
for measured results and limits on other consoles.

**Video → Display** contains **FPS Limit**, **Overlay**, **V-Sync**, and
**Overscan**. The optional overlay shows FPS, the current internal render
resolution, the active HDMI output resolution, and application memory usage.
The FPS limit applies live to menus and gameplay. The options are 30 FPS,
recommended 60 FPS, 120 FPS, and Unlocked. Turn V-Sync off to exceed the standard
60 Hz guest pacing.

### Package and renderer diagnostics

Rock Band Blitz reports game version **0.1.0** from the shared release pin.
The importer and private bundle have independent AppX identities and versions
listed in their respective manifests. Keep the same identity and signing
publisher for in-place updates.

The Xbox build uses a committed D3D12 shared buffer and prepares shaders from
portable recipes. It disables driver-native pipeline cache blobs. A 32 MiB
snapshot budget skips redundant guest-memory uploads, and eligible stencil
transfers can skip draws when their source bits are already zero.
Start the title as a Game so the console grants the larger memory budget.

The Xbox backend uses committed GPU buffers for scaled resolves, including
at 1440p and 4K. Series X testing found a driver breakpoint in the earlier
tiled path. If needed, force unscaled rendering on the next launch with
these overrides in `LocalState/Config/rb_blitz.toml`. Add the
two keys to the existing `[gpu]` table if it already exists.

```toml
[gpu]
resolution_scale_x = 1
resolution_scale_y = 1
```

These overrides keep the saved render presets in `settings.toml`. Remove
both overrides to try scaled rendering with the committed-buffer build.

Before replacing an installation, quit the game and use Device Portal's file
explorer to copy the package's `LocalState/Config` and `LocalState/Saves` files
to the PC. Keep a local copy of any DLC, Updates, and importer source files you
want to restore. For a fresh importer installation, complete setup again with
your source files. Restore the saved files to their original subdirectories
while the game is closed. LocalCache is regenerated.

For the first internal DLC check, quit the game after its initial launch and
upload a known-good STFS file to `LocalState/DLCs` through Device Portal. Wait
for the upload to finish and compare a downloaded copy's SHA-256 with the
source before relaunching. A failed transfer must be removed or retried before
opening the library. The release plan tracks staged transfers, structured DLC
and USB acceptance.

## Build and sign the platform probe

Use Visual Studio 2022 with x64 C++ Store libraries, Windows SDK 22621 or later
(including C++/WinRT headers, MakeAppx, and SignTool), clang-cl 20 or later,
CMake 3.25 or later, Ninja, and PowerShell 7.4 or later.

From a command prompt at the checkout root:

```bat
call "<Visual Studio>\VC\Auxiliary\Build\vcvarsall.bat" x64 store 10.0.26100.0
cmake -S installer/xbox --preset xbox-x64-probe
cmake --build out/xbox-dev-mode/build
pwsh -NoProfile -File installer/xbox/package.ps1 -SdkVersion 10.0.26100.0
```

The package is `out/xbox-dev-mode/RBBlitz.DevModeProbe.x64.appx`. The script emits
the public signing certificate alongside it. The default development certificate
is created for the build without adding it to Windows' certificate trust stores.
To reuse a signing certificate, pass its `-SigningThumbprint`. The
certificate needs a private key in the current user's Personal store and subject
`CN=RB Blitz Dev Mode Probe`.

The probe requires the x64 UWP Microsoft Visual C++ framework. If the Xbox lacks
`Microsoft.VCLibs.140.00` at the version declared in the manifest, supply its
Microsoft-signed x64 retail AppX to the packaging command with `-VCLibs`. The
script checks the package identity, architecture, version, and signature before
staging it under `out/xbox-dev-mode/dependencies/`. Microsoft lists the retail
UWP framework under its Visual Studio side-loading redistributables.
[Visual Studio 2022 redistribution](https://learn.microsoft.com/en-us/visualstudio/releases/2022/redistribution#universal-windows-apps-and-windows-store-apps).

## Deploy and collect evidence

1. In Xbox Dev Home, open **Remote Access Settings**, enable Xbox Device Portal,
   and configure authentication. Use the URL shown by Dev Home to sign in from
   the PC. [Microsoft's Device Portal setup](https://learn.microsoft.com/en-us/previous-versions/windows/uwp/xbox-apps/device-portal-xbox).
2. Use Device Portal's app deployment page to add the probe AppX and the x64
   framework if the console requires it. Save the deployment result.
3. Launch the probe from Dev Home with the debugger detached. Record the console
   model and whether Dev Home classified the package as an app or a game.
4. In Device Portal's file explorer, open the probe's local app data and download
   `xbox-probe.txt`. It reports device family, OS version, the memory limit and
   usage in bytes, the result of creating a feature-level 11.0 D3D12 device, and
   the highest shader model found up to 6.4. It also records D3D12 resource tiers
   and GPU virtual-address widths when the driver reports them. The guest
   memory check maps the nine SDK views, tests alias coherence and protection
   on one committed page, and precommits the raw GPU view. The report also
   records native storage and packaged DLL loading checks. Save the report and
   deployment evidence under `out/xbox-dev-mode/`.

While the probe is in the foreground, it clears the screen blue with a
controller connected and green while **A** is held. The probe plays a soft
400 Hz tone. The report records presented frames, controller count changes,
A presses, audio samples, and suspend/resume events. To check the lifecycle,
switch away from the probe, wait for suspension, and return. Confirm that
frames and audio start advancing again. Disconnect and reconnect the
controller to confirm that the background and input counters respond.

To measure the game-class memory limit, open the probe's **View details** menu
in Dev Home, change **App type** to **Game**, and relaunch the probe. Check the
app type again after updating the package.
[Game Mode on Xbox UWP](https://walbourn.github.io/directx-and-uwp-on-xbox-one/#game-mode).

For command-line installation, run `pwsh -NoProfile -File installer/xbox/deploy.ps1`
from the checkout root with `-Address` set to the Xbox IP and `-Pin` if the Xbox
requests pairing. The script uses WinAppDeployCmd and the staged framework.
[Microsoft's deployment command reference](https://learn.microsoft.com/en-us/windows/uwp/packaging/install-universal-windows-apps-with-the-winappdeploycmd-tool).
