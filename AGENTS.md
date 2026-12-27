# Agent notifications

- When `NTFY_URL` is set in the environment or the repository's ignored
  `.env`, run `scripts/send-ntfy.ps1 -Title '<short outcome>' -Message '<handoff>'`
  immediately before the final chat reply. Use a short, action-oriented title
  and a body that conveys the same outcome, verification, and blockers as the
  chat handoff. Summarize to fit ntfy's 4,096-byte UTF-8 body limit and keep the
  title below 1 KB. Leave credentials and private data out of the notification.
- When `NTFY_URL` is configured, run `scripts/send-ntfy.ps1` immediately
  before asking the user a question in chat or through an input tool. Use
  the title `Reply needed in Codex` and include the actual question, any
  answer options, and a prompt to return to the PC to reply. If publishing
  fails, still ask the question in Codex.
- For code changes, include a suggested Conventional Commit title in the final
  chat reply, such as `feat: add build notifications`. Keep it out of ntfy.

# User preferences

- For every game and target, build and package versions without bundled game
  assets by default. Include game assets only when the user explicitly requests
  a bundled build for that game and target.
- For Xbox Dev Mode, use the importer by default. Pass `--bundled` to
  `build-xbox` only for an explicitly requested bundled build.
- Preserve dynamic resolution on iOS when fixing rendering crashes. Never force
  a 720p fallback as a crash fix. A user-selected fixed mode remains valid.
- Before making a change that would constrain game performance, resolution,
  frame rate, dynamic resolution, or an existing feature, explain the tradeoff
  and why it is needed, then ask for approval and wait before implementing it.
  This applies whenever one capability must be sacrificed or limited to make
  another work. Do not introduce the constraint until it is approved.
- Keep documentation, code comments, and other project text focused on functionality,
  behavior, and technical rationale. Do not quote user prompts, reference prompt
  identifiers such as P1 or P2, attribute changes to owner requests, or mention AI
  involvement unless that information is necessary to explain the functionality.
- Before testing behavior by navigating the game or driving its UI (manually or
  through automation), ask whether the user wants to perform the test themselves.
  Wait for their answer before driving the UI. This does not block independent
  code inspection, builds, or tests that do not navigate the game/UI.
- If the user asks you to work autonomously, drive the game/UI as needed without
  asking about manual testing. Honor that authorization for its stated scope
  until the user changes it.
- During authorized live UI tests, capture screenshots of the changed views and
  include them in the delivery. For dialog design and verification, use the
  [custom-dialogs skill](.agents/skills/custom-dialogs/SKILL.md).
- Always build before asking the user to test something, unless you are sure the
  current build already contains the most recent change. An unbuilt change means
  the user tests stale binaries. Build command:
  `cmake --build --preset win-amd64-release`.
- For Xbox Dev Mode build work, use the local Device Portal at
  `https://xbox:11443/` directly to check logs, transfer app files, and deploy
  builds. The hostname works from this PC. If the workspace sandbox blocks the
  connection, use the available network escalation. Portal operations may
  require sign-in.
- For iOS builds, reuse the same build and packaging directories on every run.
  Build the importer IPA by default.
  Write IPA artifacts directly to `out/ios/packages/` using the established
  filename for the package mode, overwriting the previous IPA. Do not create
  timestamped, feature-specific, or numbered directories or IPA copies under
  `out/`; keep one current IPA per package mode.
- On Windows, run payload test executables through
  `out/build/win-amd64-release/rb_blitz_windows_test_runner.exe <test.exe> [args...]`
  so crashes go to the agent's console or CTest log without desktop dialogs.
  The CTest registrations for `menu_payload`, `store_payload`, and `payload_overlay`
  already use this launcher.
- Overlays (owner directive, 2026-10-24): drawing directly on the guest's own UI
  (authored DTA, the title's own widgets/labels, records we serve) is always
  authorized. A new host-side overlay over the guest's screen — a panel, box,
  button, or a label/text the guest did not draw — needs the owner's explicit
  authorization first; ask and wait. Exception: a feature that already uses
  overlays keeps them, so the overlay a new item expects there (e.g. a new
  Help & Options setting and its label/caption) needs no new ask. Never use an
  overlay to dodge an inconvenient guest route.

- Settings descriptions: keep authored captions to at most 96 ASCII characters,
  including any added apply/restart suffix. Use one short sentence where possible;
  no manual line breaks. Keep option names concise (28 characters maximum including
  the displayed value). Settings Labels has Normal, Big, and Biggest sizes: measure
  wrapped text with the actual font and keep the caption and background within the
  reserved strip below the six-option list and above the footer icons. Shorten long
  captions instead of covering options or Start/Back hints. Preserve the six-entry
  maximum on every settings page. See `src/ui/help_layout.h`.

# Local build and scratch cleanup

- Reuse the configured CMake preset outputs and standard package paths. Keep the
  current verified package per target and package mode. Once a replacement is
  verified, remove superseded local copies unless they were retained for release
  or rollback.
- Use an ignored directory such as `out/_scratch/` for one-off builds and test
  runs. On completion, failure, or cancellation, remove disposable profile
  copies under `out/dev-mobile/`, test payload copies, unpacked installers,
  raw captures, logs, and probes the run created. Check project-owned Windows
  temp paths for leftover Android and live-display staging.
- Reuse the original game and DLC inputs, SDK checkout, and build caches. Keep
  player profiles, signing material, active build trees, and the small evidence
  needed for open investigations. Verify the exact paths before clearing old
  output and check free space on both the project and Windows temp drives.

# End-to-end testing

- Run authorized Windows live tests on a separate, inactive Win32 desktop by
  default. Use `scripts/diagnostics/run_background_windows.py` with an isolated
  test profile, cache, and log path. Keep one below-normal-priority game session
  at a time and mute only that process. Keep the user's desktop, focus, keyboard,
  mouse, and audio settings available throughout the run.
- Drive background sessions through `RBBLITZ_PROBE_PAD_FILE` and capture guest
  frames through `RBBLITZ_PROBE_CAPTURE_FILE`. Read the per-run log and capture
  files without switching desktops. Do not use foreground input injection,
  window activation, or desktop screenshots for background runs. Verify the
  isolation, input, and guest capture on a short run before starting a batch.
  If a route requires a visible interactive window, get explicit approval for
  that route before using the user's desktop.
- Run background batches under a bounded launcher and stop the whole batch and
  its test processes when asked to stop. Retain relevant captures and timing
  receipts according to the scratch cleanup rules. If the workstation stays
  busy and the below-normal test repeatedly fails to initialize, keep its
  priority, record the blocked cases, and stop the batch.
- Use `D:\Games\Rock Band DLCs` as the large Windows DLC stress fixture. Keep the
  source files and directory untouched. If the scanner writes reports, stage
  same-volume hard links in an ignored fixture directory and keep all report
  writes there. Apply add, edit, and remove cases to independent scratch copies.
- For every feature or bugfix, review the affected player journeys, settings,
  input paths, and target-specific behavior against the
  [E2E plan](docs/plans/todo/2026-12-13-end-to-end-testing-plan.md) and the coverage
  inventory as it becomes available. Add or update an automated E2E case and its
  coverage entry when the change introduces a player-visible behavior or fixes
  a regression that the existing cases would miss.
- Record the affected cases and targets in the change summary. If no E2E change
  is needed, give the reason. If a needed case cannot be added yet, record the
  uncovered behavior, targets, and blocker. Report which cases ran and which
  remain unverified.
- Keep game-driving E2E suites opt-in. Run relevant cases on demand or for
  release qualification, outside routine builds and default CTest runs. Follow
  the UI testing authorization and evidence rules above when running them.

# ReXGlue SDK patch changes

Before creating or extending a patch under `patches/rexglue-sdk/`:

- Decide whether a new patch file is necessary. Inspect the existing patch that
  owns the behavior and its later corrections. Prefer updating that patch when
  the change belongs to the same responsibility; use a new file for a distinct
  responsibility and explain the boundary.
- Check whether the change supersedes an existing patch, implementation or API.
  Search current consumers, tests and reachable launch routes before removing
  anything. Fold corrections into the owning patch where practical, retire only
  confirmed obsolete code, regenerate dependent contexts and update the lineage
  in `patches/README.md`. Preserve unrelated changes and verify full-stack replay.
- Define the platform scope before editing. Consider Windows, Linux, macOS and
  iOS, their supported architectures and applicable D3D12/Vulkan/MoltenVK paths.
  State whether the change is shared or specific to a platform, backend, version
  or title variant. Guard specific behavior at the appropriate boundary and
  preserve other configurations, defaults and dependencies. Validate the
  available affected configurations and explicitly record those not tested;
  success on one platform does not establish correctness on the others.
