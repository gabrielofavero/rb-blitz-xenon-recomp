# Xbox first-launch importer

**Status** — In progress, 2026-12-03. The signed importer AppX passed its
content audit. Console acceptance remains pending.

## 1. Scope

Ship an asset-free Xbox Dev Mode AppX. The builder supplies the verified Xbox
360 XEX to ReXGlue on the PC. The Xbox user supplies their retail game and can
optionally add Ultimate 2.11 from a local ZIP or the pinned GitHub release.
Setup verifies and installs those inputs once. A valid installation opens the
game directly on subsequent Game-mode launches.

The [Xbox Dev Mode port record](../finished/2026-11-25-xbox-dev-mode-release-plan.md)
documents the private bundled build and the precompiled first-launch approach
in X5. The [Xbox build and setup guide](../../../installer/xbox/README.md)
describes the package and upload commands.

## 2. Decisions

| ID | Decision |
| --- | --- |
| D1 | Build the guest's translated PowerPC code and the runtime as native x64 code on the PC. `RBBlitz.DevModeImporter` packages that code and project resources. `RBBlitz.DevModeBundled` continues to stage the verified retail files and Ultimate archives for private testing. |
| D2 | Receive a retail STFS package or an extracted retail folder and an optional Ultimate Xbox ZIP in `LocalState/Import`. Verify the retail XEX and archive files against the embedded fingerprint catalog. Use the shared installer pins for the optional ZIP and its extracted Ultimate archives. |
| D3 | In App mode, an uninstalled importer shows the Game-mode instructions. The setup overlay in Game mode creates the upload folder, reports missing input, offers local or downloaded Ultimate when applicable, and reports import progress and outcome. The GitHub download starts after the player chooses it. |
| D4 | Install into `LocalState/Game`. Once verification completes, a versioned setup marker and the sizes of required files determine whether setup can be skipped on a later launch. The user can remove their upload originals from `LocalState/Import` after setup succeeds. |

## 3. Delivery and evidence

| Step | Implementation | Acceptance |
| --- | --- | --- |
| I1 | [Importer manifest](../../../installer/xbox/AppxManifest.Importer.xml) and [packager](../../../installer/xbox/package.ps1). | 2026-12-03 SignTool signed `out/xbox-dev-mode/RBBlitz.DevModeImporter.x64.appx`. The archive audit covered 1,240 entries and matched the packaged executable to the UWP build. It confirmed the importer identity, internet capability, project resources and absence of game inputs. Build output is in `out/xbox-dev-mode/importer-package.log`. |
| I2 | [Xbox importer](../../../src/platform/xbox_importer.cpp) and [embedded importer configuration](../../../installer/xbox/importer.cmake). | 2026-12-03 `portable_import` passed. The import-session fixture passed 108 checks with the Xbox build define, covering retries, strict Ultimate checks and warm launches after source deletion. `xbox-uwp-amd64-release` built the title. |
| I3 | [Startup routing](../../../src/main.cpp) and [Xbox setup overlay](../../../src/ui/xbox_app_mode.cpp). | All six catalogs passed validation. First-launch and warm-launch controller, network and storage checks are pending on Xbox. |
| I4 | [Xbox build and setup guide](../../../installer/xbox/README.md). | Includes native configuration embedding, Store compilation, AppX packaging, input upload, and source cleanup. |

The `win-amd64-release` game executable linked and six focused settings tests
passed. The remaining Windows test and tool relinks were stopped after the game
and focused checks. See `out/xbox-dev-mode/importer-windows-build.log`.

## 4. Console acceptance

- On a fresh installer package, start in App mode and confirm the Game-mode
  instructions. Switch to Game mode. With no input, confirm the upload folder
  and restart instruction.
- Test a retail STFS file without an extension and the extracted-folder route.
  Check invalid input feedback and retry after a complete upload.
- Check both optional Ultimate routes with the pinned ZIP, including an
  interrupted download and an interrupted import. Confirm setup can be retried
  by relaunching. Check out-of-space feedback on an incomplete installation.
- After success, verify the game starts in the selected version. Remove only
  the upload originals, then relaunch and confirm direct startup with the
  existing configuration and saves. Check an in-place AppX update with the
  same package identity and a successful return to Game mode.

Console hardware results are pending for the importer. Record the console
model, AppX version, setup route and logs from `LocalCache/Diagnostics` under
`out/xbox-dev-mode/` for each checked case.
