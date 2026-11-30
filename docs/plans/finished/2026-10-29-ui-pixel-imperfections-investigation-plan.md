# UI pixel imperfections: source and rendering investigation

**Delivered 2026-11-29.** The owner reported
small breaks or uneven pixels in menu text and star icons at 1920×1080 and 2560×1080, on both
D3D12 and Vulkan. At draw scale 2, the legacy resolve copied a neighboring column over the
first column of the right tile. SDK patch 0104 and the Blitz title default preserve that
column and retain half-pixel fill at the outer left and top edges (§6).

## 1. Goal and current evidence

| Id | Requirement |
| --- | --- |
| R1 | Reproduce the reported pixels in named UI elements and record their exact output coordinates, resolution, renderer, AA, filtering, and capture stage. |
| R2 | Separate defects in source assets or font rasterization from guest GPU rendering, resolution scaling, and host presentation. |
| R3 | Change code or assets only after a cause is demonstrated by a controlled comparison; verify the fix on both renderers and at 16:9 and ultrawide sizes. |

**[owner report, 2026-10-29]** The examples are the second R in *Play Current Song*, the M in
*RhythmVerse*, the G in *Exit Game*, the slash in *Audio/Video*, and the start of the third gray
star on each *Your Songs* row. Six close-up PNGs (`01.png`–`06.png`) and three 2560×1080 screen
images were supplied in the conversation. Their original full-resolution files are not in this
repository. Renderer and 1920×1080 claims are owner observations, not independently captured in
the investigation below.

**[measured, 2026-10-29]** Disposable D3D12 runs with AA `none` saved the game's guest output
before host presentation. Evidence is gitignored under `out/_swap/graphic-issues/`:

| Capture | Guest/output plan | What it shows |
| --- | --- | --- |
| `wide_menu2/guest-output.png` | 1280×540 × 2 → 2560×1080 | Main menu text, including *Play Current Song* and *RhythmVerse*. |
| `wide_options/guest-output.png` | 1280×540 × 2 → 2560×1080 | Highlighted *Audio/Video*. The supplied `03.png` crop matches a region at output `(1261, 700)` with at most one 8-bit channel level of difference. |
| `wide_songs/guest-output.png` | 1280×540 × 2 → 2560×1080 | Three rows of repeated gray stars. No distinct full-height center seam was established. |
| `720_menu/guest-output.png` | 1280×720 × 1 → 1280×720 | Main-menu text control at scale 1. |
| `1080_none/guest-output.png` | 960×540 × 2 → 1920×1080 | Title screen only; it does **not** validate the reported 16:9 menu examples. |

The close-up match places at least that reported pixel pattern in the guest output. It rules out
the host presenter as the *sole* source of that example, but does not distinguish authored pixels,
glyph sampling, guest rasterization, or a guest render-target/resolve error. The temporary frame
capture and timed input code used for these runs was removed; the final release build passed.

## 2. Investigation decisions

| Id | Decision |
| --- | --- |
| D1 | Keep the original crops and full-size reference images together in an ignored `out/_swap/graphic-issues/reference/` evidence directory when available. Record original pixels; do not diagnose from the chat preview, which may be resized. |
| D2 | Capture the same settled UI state at each stage that is accessible: original/decoded font or icon texture, guest output, and presented window. A guest-output match alone does not prove the upstream source. |
| D3 | Test the position claim directly: compare identical stars across one row and across rows, and repeat after a controlled guest UI position or resolution change. A defect that follows the same asset pixel suggests source/sampling; one fixed to output X suggests a render path. |
| D4 | Keep production fixes narrowly scoped. An SDK change needs a shared Xbox 360 rendering error with a reproducible regression; otherwise use the title's asset or project route as appropriate. Do not add a host overlay to mask the pixels. |

## 3. Work packages and evidence gates

| Package | Work | Done when |
| --- | --- | --- |
| P0. Reproducible corpus | Save the user's original-resolution examples; build a disposable-profile capture route that reaches main menu, Help & Options, and Your Songs without timing-dependent key pulses. Respect the repository's UI-testing preference. Record checksums, config and a settled-frame marker. | The five named examples can be captured twice in one build at 2560×1080; captures and logs live under `out/_swap/graphic-issues/`. |
| P1. Locate pixels | Mark exact anomalous output `(x,y)` values in each capture. Compare the same icon instance at other rows/columns and the same glyph at another position. Repeat the relevant menu states at 1920×1080 and 1280×720. | A table states whether each candidate follows the asset, the guest coordinate, or the output coordinate; ambiguous examples stay labeled ambiguous. |
| P2. Isolate stage | Decode the relevant font atlas/icon source if possible. Compare source texels, guest output and presented-window pixels at the marked sites. Hold scene and settings constant while testing D3D12/Vulkan, AA `none`/`fxaa`/`fxaa_extreme`, and the available filtering modes. Native AA is tested only when offered by the device. | The earliest stage containing each confirmed defect is recorded, with a same-build control capture and no reliance on a moving background pixel diff alone. |
| P3. Fix and regression | If P1–P2 isolate a reproducible error, implement the smallest correction and compare before/after captures at both 16:9 and 21:9, scale 1 and 2 where applicable, on both backends. Check fonts, repeated stars, background and title art for regressions. | The named pixels improve without new seams, a release build passes, and the evidence supports the cause. If the shapes are authored or expected rasterization, close with that finding and no speculative code change. |

## 4. Questions from the first pass

- Are the reported text edges defects in the game's font atlas or normal antialiasing of small
  glyphs? The same question applies to the star's left rim.
- Do any anomalies remain at one fixed screen column after changing UI placement, or does the
  apparent center pattern come from centered labels and the middle of a five-star row?
- Does the 1920×1080 menu reproduce the same asset pixel pattern? Only its title screen was
  captured in the first pass.

The evidence directory is local and ignored. Regenerate it as needed; do not add game dumps,
full-resolution owner screenshots, or temporary probe binaries to source control.

## 5. Archived pixel measurements, 2026-11-29

**[measured] P0/P1.** Every archived PNG matches its raw capture byte for byte in RGB.
Each raw file has an 8-byte little-endian width and height header followed by row-major RGBA.
All eight scale-2 D3D12 frames with AA `none` and native filtering repeat columns 1280/1281 at
2560×1080 or 960/961 at 1920×1080 across all 1080 rows. Rows 0/1 also repeat across the full
width. The midpoint rows are distinct. The two 1280×720 scale-1 controls have no full-height
midpoint repeat and no exact adjacent row across the full width. The eight captures include
different menu states and the title screen. These facts place the repeat at fixed guest output
coordinates, including across the animated background.

The saved `01-8x.png` through `06-8x.png` consist of constant 8×8 blocks. The analyzer
recovers their pixel grids under `out/_swap/graphic-issues/pixel-analysis/recovered-reference/`.
Original file bytes and full-screen reference images remain unavailable. Recovered crop 02 repeats
local columns 17/18 and matches the *RhythmVerse* M form at `(1263, 800)`. Crop 03 repeats local
columns 19/20 and matches *Audio/Video* at `(1261, 700)` with 1,420 of 1,443 RGB pixels identical
and a one-level difference in a single channel at the remaining pixels. Both repeats correspond
to guest output columns 1280/1281.

| Candidate | Scale-2 guest capture | Output coordinates and observation |
| --- | --- | --- |
| Second R in *Play Current Song* | `wide_menu2` | Red at x1279–1282, y788 is `254,104,104,0`. The two center pixels repeat in the glyph. |
| M in *RhythmVerse* | `wide_menu2` | Red at x1279–1282, y813 is `0,27,27,187`. Crop 02 independently contains the repeat. |
| G in *Exit Game* | `current/d3d12-wide-on/frames/guest_000003.bmp` | Red at x1279–1282, y891 is `0,45,45,167`. The current main-menu frame contains the row. |
| Slash in *Audio/Video* | `wide_options` | Red at x1279–1282, y717 is `254,124,124,7`. Crop 03 independently contains the repeat. |
| Left rim of third gray star | `wide_songs` | Red at x1279–1282 is `76,7,7,2` at y399, `76,29,29,2` at y534, and `76,22,22,2` at y670. The first and fifth stars agree at corresponding sites in each row. At y399 both read `76,64,8,2`, retaining a transition across the rim. |
| Right end of L in *Play* | `current/d3d12-wide-a/menu-current-highlight-1.bmp` | Red at x1279–1282, y755 is `87,253,253,16`. This is the right edge of the L's foot in the new reference. |

The analyzer, full RGB samples and SHA-256 checksums are in
`out/_swap/graphic-issues/pixel-analysis/analyze-corpus.py` and `results.txt`. The earliest
measured occurrence is the guest output before window presentation.

**[decoded] P2.** The retail `list_splash` and `list_options_main` scenes reference the
1024×1024 Pentatonic BC3 atlas. `list_mysongs` embeds a BC3 texture sourced from `list_star.bmp`.
The matching archives were extracted locally, decoded with `scripts/assets/hmx_milo.py`, and
checked against the retail ARK. Neither scene or atlas is replaced by the Ultimate patch.
The runtime input-icon override affects the bottom atlas band. The tested slash source lies
outside that band. A bilinear fit to the retail slash leaves its strongest residual at x1280.
Fitting the star's decoded mips while holding out x1280 yields 1.53–1.68 RGB levels RMSE across
the comparison stars. At x1280 the absolute residual reaches 59 levels while immediate neighbors
at those rows differ by under four. The models and decoded mips are in
`out/_swap/graphic-issues/source-analysis/`.

**[tree] P2.** The title builds two screen tile rectangles. Its horizontal arrangement places
the second rectangle at half the guest width. `src/hooks/render_settings.cpp` preserves that
layout when applying a replacement profile. The native frame begins tiling with those rectangles
([resolution transition integrity](2026-11-18-resolution-transition-integrity.md)).
The SDK's `GetResolveInfo` in `rexglue-sdk/src/gpu/xenos/draw_state.cpp` enables half-pixel
edge fill per resolve for scaled DX9 pixel centers. Both graphics backends use this calculation.
At scale 2 the fill copies the next pixel at each resolve's left edge and row below at its top
edge. The horizontal tile boundary predicts the observed center repeat. A current-build A/B
with only `resolve_resolution_scale_fill_half_pixel_offset` toggled is needed to confirm causality
and check for gaps when fill is disabled.

**[measured] Current-build position control.** The disposable capture executable reuses the
SDK's `IGraphicsPresentation::CaptureGuestOutput` and the title's uncompressed screenshot writer.
The pilot `current/d3d12-wide-fill/frames/guest_000002.bmp` is 1708×720 at scale 2. Its full-height
duplicate begins at x896 while its screen midpoint is x854. The profile allocator rounds the
first guest tile from 427 to 448 pixels, predicting the duplicate at 448×2 = 896. The native
2560×1080 profile reproduces the repeat at x1280. Capture logs record effective dimensions and
mailbox/present counters. The disposable profile is driven by named, stable native UI contexts.

**[build]** The Windows AMD64 release build passed. Eight focused CTests passed
(`scaled_resolve_segments`, `vulkan_resolve_scale`, `graphics_preparation`, `screenshots`,
`display_mode`, `settings_screen`, `menu_payload`, `settings_graphics`).

## 6. Controlled comparisons and correction, 2026-11-29

**[measured] P0.** `out/_swap/graphic-issues/start-probe.ps1` starts disposable Ultimate
profiles with explicit renderer, AA, filtering and resolution. `capture-arm.ps1` checks the
native UI screen/focus state before capturing two guest frames per scene. It records each
capture's SHA-256 and its guest output and present counters. Direct messages go to the
disposable game's SDL window. `current/d3d12-wide-a/` contains the main menu, the
highlighted *Play Current Song* row, Help & Options and both default and selected
Your Songs rows, each captured twice at 2560×1080. The new reference crops identify the
right tip of the *Play* L and left rim of the third highlighted star in addition to the R and M.

**[measured] P2.** In the Windows release-based probe, D3D12 and Vulkan repeat all 1080
RGB samples at x1280/x1281 at 2560×1080 with the legacy fill on. Holding AA `none` and
filtering `native`, disabling only the SDK half-pixel resolve fill makes the pair distinct.
It also exposes a top-row discontinuity on both backends. On the D3D12 main menu the
mean largest channel difference for adjacent samples increases from about 2.8 in the
nearby rows to 16.7 between rows 0 and 1. The top row remains populated, but the
whole-fill-off configuration is rejected as a correction. Evidence is in
`out/_swap/graphic-issues/current/{d3d12-wide-a,d3d12-wide-b,vk-wide-on2,vk-wide-off2}/`.

**[tree] P3.** SDK patch `0104-scaled-resolve-outer-edge-fill.patch` keeps the existing
fill enable at bit 29 and adds independent X/Y suppression at bits 30/31 for aligned
resolve origins away from zero. The SDK default preserves the legacy behavior. Blitz
enables the new policy at the title layer so file, environment and command-line values
can still override it. This applies to scaled Xenos copies on both backends, including
MoltenVK. It changes neither unscaled resolve shaders nor clear shader bytecode.

The original 18 scaled copy arrays match Xenia revision
`dfa1b3fae174def5204ca6e9cd2d47a92c83a156`. The Windows 10.0.26100.0 FXC compiler
reproduces all nine original D3D12 binaries. Vulkan regeneration uses the SDK's
glslang `f4f1d8a3` and SPIRV-Tools `9a49b088`, whose output differs from the historical
compiler and remapper. All nine new SPIR-V modules pass Vulkan 1.0 validation.
Both backends retain their original resource bindings and push/root constant layout.
Regeneration commands, checksums and disassembly are in
`out/_swap/graphic-issues/upstream-match/`.

**[measured] First candidate rejected.** Testing only the aligned source origin left
the full-height x1280/x1281 repeat in the candidate captures. The D3D12 trace shows
both halves resolving the same local rectangle `[0,0,640,544)`. The second half is
written with a destination base 0x14000 bytes higher, which is the tiled offset for
640 pixels of RGBA8 in X. The trace excerpt is in
`out/_swap/graphic-issues/current/d3d12-resolve-trace/resolve-excerpt.tsv`.
The native `EndTiling` method sets a separate two-bit bin mask per tile and rebases
the destination inside the predicated command stream. The CPU policy must account
for that tile identity because the copy shader's local origin is zero in both halves.

The Windows AMD64 candidate build and 13 focused host suites passed. A clean
checkout replayed all 76 SDK patches and found zero files needing updates. These
checks validate patch and shader integration independently of the rejected pixel test.

**[trace] Revised origin calculation.** The two 640×544 local copies target a
1280×540 output. The left uses `PA_SC_WINDOW_OFFSET=(0,0)` and the right uses
`(-640,0)`. Both have `vtx_window_offset_enable=1` and the opt-in policy active.
This is the same negative offset the title writes when constructing the predicated
resolve. The revised code undoes this translation when choosing fill axes, while
retaining local coordinates for the existing copy and EDRAM addresses. The
trace is retained in `out/_swap/graphic-issues/current/d3d12-resolve-metadata/tile-origins.txt`.

**[measured] Marked pixels after the correction.** The D3D12 2560×1080 captures with
AA `none` and native filtering show these red-channel samples at x1279 through x1282.
Each legacy sample repeats x1281 over x1280. The revised fill recovers the x1280
sample while retaining the top and left outer fill in all 12 frames from this arm.

| Element | Output y | Legacy | Revised |
| --- | --- | --- | --- |
| *Play* L foot | 755 | `87,253,253,16` | `87,233,253,16` |
| *Play Current Song* second R | 788 | `254,104,104,0` | `254,223,104,0` |
| *RhythmVerse* M | 813 | `0,27,27,187` | `0,0,27,187` |
| *Exit Game* G | 891 | `0,45,45,167` | `0,3,45,167` |
| Highlighted *Audio/Video* slash | 638 | `254,108,108,7` | `254,249,108,7` |
| Highlighted third star's left ring | 399 | `76,7,7,2` | `76,64,7,2` |

Matching scenes and selections are under `out/_swap/graphic-issues/current/d3d12-wide-a/`
and `d3d12-wide-fixed-r2/`. The side-by-side crop
`current/d3d12-wide-before-after-detail.png` shows the sampled glyphs and selected star.

**[measured] Cross-renderer resolution checks.** Two frames each of the main menu,
the highlighted Play Current Song, Help & Options, Your Songs, the highlighted star
row and the title screen passed at each scale-2 configuration below. `Equal rows`
counts RGB equality between the two center columns. The legacy repeat was 1080/1080.
Every corrected frame retained exact outer-edge fill for x0/x1 and y0/y1.

| Backend | Guest output | Equal rows after correction | Evidence arm under `current/` |
| --- | --- | --- | --- |
| D3D12 | 2560×1080 | 332–404 of 1080 | `d3d12-wide-fixed-r2` |
| Vulkan | 2560×1080 | 328–401 of 1080 | `vk-wide-fixed-r2` |
| D3D12 | 1920×1080 | 325–422 of 1080 | `d3d12-1080-fixed-r2` |
| Vulkan | 1920×1080 | 331–419 of 1080 | `vk-1080-fixed-r2` |

Both 2560×1080 arms also captured the presented main menu in a 2370×1032 fitted
window including decorations. OCR verified the menu labels in both window captures.
The exact pixel comparisons use guest BMPs captured before host presentation.

The 1280×720 scale-1 controls passed on both backends. Ten captures per backend
showed 160–229 equal center rows out of 720 on D3D12 and 156–228 on Vulkan.
With the policy disabled in the same revised SDK, the Vulkan 1920×1080 control
repeats all 1080 center samples in each of its 12 captures. This exercises the
legacy behavior independently of the archived build.

The final Windows AMD64 release build and all 13 focused CTests passed.
The CTests cover the packed fill bits, graphics settings, screenshot writing,
texture conversion and resolve helpers. An independent checkout replayed the 76
registered SDK patches and then reported zero files needing updates. The evidence
root contains `final-build.log`, `final-tests.log`, `final-patch-replay.log` and
`fixed-frame-checks.txt`.

The regular Windows release executable started with a disposable D3D12 profile
and neither fill switch overridden. Its active graphics identity `F4AB21EE4837914B`
matched the explicit corrected capture arm. The two startup records are in
`current/production-default-d3d12/comparison.txt`.

**[measured] Graphics modes.** The 2560×1080 main menu passed two captures per
mode on both renderers. With native filtering, both FXAA and FXAA Extreme produced
distinct center columns. With AA `none`, each offered filtering choice (`native`,
`none`, `1x`, `2x`, `4x`) also produced distinct center columns and retained exact
outer fill. The logs verify the active AA or anisotropic setting. The title did not
offer Native AA on this setup. The 24 additional comparisons and their hashes are
in `out/_swap/graphic-issues/fixed-mode-checks.txt`.

Runtime coverage is Windows AMD64 Ultimate. Linux, macOS and iOS builds and runtime
coverage remain unverified, including MoltenVK. Other title variants and hardware
were outside the capture matrix. The shared SDK setting defaults to legacy behavior
for other consumers and the ordinary title configuration still honors explicit overrides.
