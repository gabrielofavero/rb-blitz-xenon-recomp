# Engine boundaries and rollback

**2027-01-02 · Planning.** Required before the [Windows preview](2027-01-02-1-public-test-readiness.md).
Begin after freezing READY-01. Preserve the current game and SDK behavior in
this change. Land one independently reversible change per step. No new runtime
language, upstream upgrade or renderer rewrite in this series.

## Devices and test locations

| Where | Required equipment |
| --- | --- |
| ENG-01 inventory and ENG-02 policy fixtures | GTX 970 PC, local Git trees and synthetic adapter records. No console or mobile device needed. |
| ENG-02 driver receipts and ENG-03 recovery | Same PC, D3D12 and Vulkan. Replay other device policies with recorded capability and failure fixtures. |
| ENG-04 rollback | Same PC, isolated checkout and copied settings. |

Hardware-specific changes require the corresponding plan 5 device before
promotion there. Keep other routes unchanged and mark fixture-only coverage.

## Why this boundary

On 2027-01-02 a Git blob comparison of `ac92bdd8:rexglue-sdk` against the
[declared upstream base](../../../../rexglue-sdk/AGENTS.md) found 116 of 388
upstream GPU files changed and 56 added. The original D3D12 directory had 14
of 19 files changed, Vulkan 17 of 21. Counts overlap. They measure exposure,
not conflict severity. Reproduce with recursive Git tree listings at the
two pins, strip the local SDK prefix and group matching paths by blob identity.
Exclude uncommitted edits from that comparison and inventory them separately.

Policy currently spans [app startup](../../../../src/rb_blitz_app.h),
[settings boot](../../../../src/settings/boot.cpp), [AA mapping](../../../../src/settings/cvars.cpp),
[live rendering](../../../../src/hooks/render_settings.cpp) and backend capability
selection. A full Rust port would still have to reproduce Xenos memory,
graphics and timing behavior. No profile identifies the language as the cost.
Keep the C++ ABI and generated guest code. Replace a component only behind
a measured interface with replay tests and a fallback.

## ENG-01 · Make the fork auditable

- Generate a reproducible path and change inventory against the pinned tree.
  Group by subsystem, owner module, public consumers, reachable targets,
  correctness requirement, evidence, test, fallback and upstream equivalent.
  Cover all changed and added SDK files. Allow groups for generated files.
  Never equate an absent upstream checkout with zero differences.
- Start with presentation, render targets, guest memory, audio and filesystem.
  For each identify portable mechanism, platform workaround, title policy or
  diagnostics. Link the [SDK changelog](../../../../rexglue-sdk/CHANGELOG.md).
  Keep driver quirks with the backend and title defaults with Blitz.
- Add a read-only check reporting new unclassified changes and stale paths.
  Test with a synthetic added file, upstream rename, deletion and changed API.
  Demonstrate one upstream fix review on paper including affected consumers,
  dependencies, conflict sites and tests. Do not merge it as part of this step.

**Exit:** the checker accounts for the pinned delta, catches each seeded drift
case and produces identical sorted output twice. All shipping workarounds
have a reproduction or a recorded gap. A missing reproduction blocks removal.

## ENG-02 · Resolve graphics policy once

1. Capture golden effective settings before extraction. Cover missing settings,
   legacy profiles, conflicting explicit sources, safe graphics, failed device
   initialization, fallback, display change, pause, relaunch and context switch.
   Include Windows NVIDIA/AMD/Intel, Xbox models, Linux, macOS, Android and iOS.
2. Extract a pure title decision from startup. Inputs are requested settings
   with origins, context, platform and adapter facts. Output is a typed intent
   with reason codes. The backend reports actual capabilities and allocations.
   Reconcile requested and effective values without overwriting saved choices.
   Keep boot-only settings separate from live actions. Route logs and diagnostics
   through this result so the selected and actual renderer cannot be confused.
3. Migrate snapshot budget, known-zero stencil, Vulkan batching/write-through
   and AA backing first. Replace duplicated decisions at their callers.
   Avoid a second registry. Keep runtime overrides, safe mode, unknown adapters
   and existing hardware fallbacks. Follow existing precedence exactly.
4. Inventory the [optimization switches](../../../engine/toggles.md). Record one
   owner, default scope, evidence, override and rollback per switch. Classify
   as broadly validated, device-specific, experimental or candidate for removal.
   No new player-facing toggle for an experiment. Removing or constraining an
   existing capability requires separate approval and compatibility treatment.

**Exit:** every migrated decision has one title owner, zero unexplained golden
differences and tests for both eligibility and rejection. Verify actual driver
receipts on the GTX 970 PC. Mark simulated devices explicitly.

## ENG-03 · Make resource transitions recoverable

Extract the transition decision from the render hook, separate from native
allocation. Model request, prepare, publish, retire and abort with a generation
ID. The old complete frame remains usable until the new generation is ready.
Retire after the last GPU and presentation reader. A superseded request,
allocation failure, background event or device loss cannot publish stale data.
Use existing memory admission and iOS settling policies. Preserve dynamic
resolution, orientation, context ceilings and user-selected fixed modes.

Build deterministic tests that inject failure at every stage, submit an older
completion after a newer one, lose focus during publication and alternate
100 generations. Verify one published owner, no premature reuse, bounded
outstanding resources and return to the warmed allocation plateau after fences.
Add E2E routes to [adaptive coverage](../../../../scripts/acceptance/adaptive_video_coverage.json)
for any missed scenario. Validate with the device plan before promoting a
change on each affected platform. Keep unqualified replacements isolated.

## ENG-04 · Prove reversibility

Replay READY-01 before and after each extraction. Require identical settings,
score, image and audio behavior, no new long gaps, no increase above 3% in
median or p99 frame cost or 5% in peak committed memory across matched runs.
Resolve noise with repeat pairs. Revert the extraction in an isolated checkout
and replay a saved configuration. Keep the previous path reachable until
rollback passes. Document dependency direction, the decision table, failure
transitions, changed SDK surface and platform evidence in the owning guides.
Unexplained drift or two permanent policy implementations block completion.
