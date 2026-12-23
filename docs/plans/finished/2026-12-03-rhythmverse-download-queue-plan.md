# RhythmVerse download queue

**Status** — In progress, 2026-12-04. The queue, native dialog and refresh routes are implemented.
Live acceptance of the redesigned dialog and platform performance qualification remain open.

Add **Downloads** below **Search** on the RhythmVerse front menu. Selecting **Download** on a song
adds it to a persistent queue, posts a black side notification, and leaves the offer page ready
for input. Players can keep browsing or start a song while downloads are pending. The Downloads
panel provides progress, pause and cancel controls, and a read-only history. Completed installs
enter Your Songs through the existing native refresh route when the player chooses to refresh.

## Starting point

- The original service accepted validated offer tokens, held up to eight in-memory jobs,
  and ran one worker. It validated and staged packages, serialized the final library write,
  appended install receipts to `store/downloads.tsv`, and requested a host-side library scan.
  Installed songs still needed native discovery.
  [Download service](../../../src/store/store_download_service.cpp),
  [DLC refresh](../../../src/hooks/dlc.cpp)
- The store payload opened a guest progress modal on Download. Its finish action could navigate to
  `server_connect_screen` for discovery. The shared right-side notification used timed delivery.
  The native UI observer distinguished live gameplay from menus and knew the focused panel.
  [Store payload](../../../src/store/store_payload.cpp),
  [Notification overlay](../../../src/ui/notification_overlay.cpp),
  [Native menu observer](../../../src/input/native_menu.cpp)

## Decisions

| ID | Decision |
| --- | --- |
| D1 | Start with two concurrent transfers and the current eight-job capacity. Start runnable jobs in arrival order. Paused jobs keep their places and allow later runnable jobs to proceed. Serialize package commits, deletes, and library mutation. |
| D2 | Persist queue order, manual pause state, job outcomes, and installs awaiting guest discovery in the profile's store data. Restart interrupted transfers from byte zero for the initial release. Preserve manually paused work across relaunch. |
| D3 | Use a dark guest queue with separate title, status, progress and row controls. Use the pause menu's symmetric border fitting for the blue portrait frame. Use the existing black side notification for queue events and the three-second refresh hold. |
| D4 | Allow qualified devices to run at most one throttled transfer during gameplay. Pause transfers automatically on other devices and resume them at a safe menu. Defer queue-driven package verification, installation, scans, and completion notifications during loading and gameplay. |
| D5 | Prompt for native discovery after a completed three-second hold or on entering Your Songs with installed songs pending. Keep the pending set until guest discovery confirms inclusion. **Ignore** applies to the current visit. |

## 1. Persistent queue and transfer scheduling

- Extend the [existing service](../../../src/store/store_download_service.h) with per-job
  cancellation and progress, a bounded transfer pool, and a snapshot for the guest provider.
  Deduplicate by stable RhythmVerse file identity while a job is outstanding. Keep the validated
  offer identity and transfer metadata with the queued job so catalogue eviction or a later
  search cannot invalidate it. Keep guest writes token-based and resolve job actions against a
  current host-issued ID, including when rows move as jobs finish.
- Record queued, transferring, paused, waiting to install, installed, failed, and canceled
  outcomes. Preserve a distinction between manual pause, Pause All, and automatic gameplay or
  suspend pauses. Resume All clears the global pause and preserves earlier per-job pauses.
  Cancel All confirms once and cancels queued, paused, and active transfers. A package already
  committed at the time of cancellation remains installed. Existing package deletion remains
  a separate action through song management.
- Reuse the platform [transfer interface](../../../src/store/store_transfer.h) and
  [staged installer](../../../src/store/store_install.cpp). Give each transfer its own staging
  file and stop signal. Check pause and cancel at transport and commit boundaries. Apply existing
  URL, size, storage, and package validation to restored jobs. Keep retry backoff per job, and
  let a user retry a terminal failure from the offer's Download action. Publish accepted jobs
  only after persistence succeeds. Show a concise reason when enqueue fails or the queue is full.
- Persist with a versioned store record and reuse the repository's atomic-write helper. Save on
  accepted queue mutations, terminal transitions, and shutdown without writing on each progress
  tick. Reconcile interrupted commits by stable job and verified package identity. An installed
  package must recover one history entry and one pending-discovery record even if the process
  exits between final rename and state update. Clean up orphaned staging files owned by the
  queue. Autosuspend or turning RhythmVerse off preserves outstanding jobs and stops dispatch
  until the feature is available again.
- Read older `downloads.tsv` receipts into history idempotently. Show the package name when an
  older receipt has no display title. History can list successful, failed, and canceled jobs
  newest first with timestamps. The live library index still determines whether a song is
  installed, including if the package was deleted after the history entry was recorded.
  [Atomic file writes](../../../src/fs/atomic_file.h),
  [Library index contract](../../../src/store/store_library.h)

## 2. Downloads panel and controls

- Add a local **Downloads** row to the [front-menu provider](../../../src/store/store_metadata.cpp)
  and route it through the [guest store payload](../../../src/store/store_payload.cpp). Open the
  panel without requesting a catalogue page. Replace the offer's blocking progress modal with a
  queue request, and post **Added to download queue** with the song name after acceptance.
  Display the existing job state on a repeated press. Keep the offer's list and selection focused.
- Use a guest-authored scrollable list on a black panel with a single dim backdrop. Rows show title,
  artist, status and progress when known. Use pause/play and cross icons per row. Keep **Pause All**
  or **Resume All** and **Cancel All** together in the panel chrome. The clock-arrow **History**
  button opens the read-only view and stays reachable when the queue is empty.
- In portrait, use a single column with stacked title and status, a scrolling list, and fixed
  actions clear of the footer and safe areas. Place a compact progress ring around the portrait
  pause/play button. In landscape, use a horizontal progress bar and native shortcut glyphs.
  Check at least 44 × 44 logical pixels for hit targets. Support keyboard and controller focus,
  wheel and scrollbar dragging, right-stick scrolling, and touch swipe and tap. Keep row focus by
  job ID when progress updates, and pick the nearest remaining
  row when the selected job leaves the list. Back from History restores the queue selection.
  Back from Downloads restores the originating menu list and row. Consume the opening or closing
  press through release, and keep background input out of the top modal.
- Localize all labels, messages, and action names through the existing catalogs. Measure the
  longest strings and test icon focus, disabled states, scroll bounds, and the Cancel All
  confirmation's initial safe focus. Reuse the native list layout and hit-test patterns.
  [Guest scene geometry](../../../src/ui/input_font_scene.cpp),
  [Native mouse and touch](../../../src/input/native_menu.cpp)

## 3. Completion notifications and native discovery

- Post **Download complete** with the song name once its package is verified, committed, and
  recorded. Use per-job notification keys so parallel completions remain distinct. Defer delivery
  in loading, live play, and the gameplay pause menu. Release notices once a stable pre-song
  menu such as Your Songs or Powerups is visible. Feed deferred completions into the shared
  notification queue as it has room so a burst cannot displace the final reminder. If the final
  job fails or is canceled after other installs completed, a **Songs ready to add** notice can
  carry the refresh action when the queue drains. Paused or restarting jobs still count as
  outstanding.
- When the queue drains with songs pending, put **Hold Start to refresh** on the final completion
  notice. Map the controller label and keyboard key through the current interface bindings.
  Use a continuous three-second hold and draw the progress ring inside the existing notification.
  A deliberate mouse press-and-hold or touch-and-hold on the ring invokes the same action.
  Scope input to the visible action target and eligible menu context. Keep the reminder visible
  through a hold that starts before expiry. Reset the hold on release, drag away, loss of focus,
  screen change, a modal opening, or a new job. Where Start already performs an action, dispatch
  a short press once on release while the reminder is eligible. The completed hold opens a guest
  **Refresh Songs?** confirmation with **Refresh** and **Ignore**, and consumes the held input
  through release.
- Gate intentional entry into **Your Songs** from header navigation and the main-menu **Play**
  route, including mouse and touch entry. If songs are pending, show the same confirmation before
  the list opens. **Ignore** and Back continue to the requested view for this visit. A subsequent
  intentional entry can ask again. Keep return routes from gameplay, pause, powerups, and the
  discovery screen free of duplicate prompts.
- Reuse the existing `server_connect_screen` route and wait for the host library snapshot to be
  published before guest enumeration. Snapshot the pending job IDs and intended destination when
  refresh begins. Clear only identities confirmed by guest discovery, including successful boot
  discovery after relaunch. Leave failed, interrupted, or later installs pending and return to
  the requested menu when discovery finishes. Coalesce simultaneous install scans and carry a
  follow-up scan when a package commits after the current scan's snapshot.
  [Native discovery hook](../../../src/hooks/dlc_refresh.cpp),
  [DLC library refresh](../../../src/hooks/dlc.cpp)

## 4. Gameplay scheduling and performance

- Feed the download scheduler a title lifecycle signal from the existing screen observer and
  platform suspend hooks. Limit qualified gameplay to one lower-priority, rate-limited transfer
  with bounded buffers and staged disk writes. Park transfers during the loading transition.
  Hold completed staged transfers for menu-time validation and commit. Resume full concurrency
  at a stable pre-song menu, preserving manual pauses and the global pause.
- Compare the same warmed full-song run with the queue idle, with menu transfers proceeding into
  gameplay, and with the automatic-pause fallback. Use representative storage, a dense chart,
  audio streaming, and repeated runs at the target frame rate. Record p95 and p99 frame times,
  missed frame deadlines, audio underruns, input and scoring parity, and worker I/O. Qualify
  gameplay transfer only with zero additional audio underruns, matching input and scoring,
  p95 and p99 frame times within 5% of baseline, and deadline misses within baseline run-to-run
  variance. Use the automatic-pause policy where evidence is missing or the comparison fails.
  Capture Windows and Xbox Dev Mode first, then record desktop and mobile qualification per
  tested target.
  [Matched performance harness](../../../scripts/diagnostics/matched_performance.py),
  [Cross-platform performance plan](2026-11-29-cross-platform-performance-plan.md)

## 5. Delivery and acceptance

1. Land the scheduler and durable state, then exercise two simultaneous transfers with a fake
   transport, FIFO order, duplicate requests, individual and global controls, failure recovery,
   clean exit, forced exit around commit, and legacy receipt import. Verify no duplicate
   package, history event, or pending record after recovery.
2. Wire the guest queue, history, and notification events. Verify generated front-menu and
   detail records and all four input methods in landscape and narrow portrait. Include empty
   state, long song titles, rapidly updating rows, Cancel All, and focus after closing the
   queue, history, or confirmation.
3. Wire refresh and gameplay policy. Exercise short Start, interrupted holds, a full hold,
   notification expiration, a new job arriving mid-hold, and both Your Songs entry routes.
   Verify **Ignore**, discovery cancellation or failure, a late install during refresh, and
   next-launch discovery. Check that gameplay plays through, suppressed notices appear in the
   next safe menu, and only eligible transfers resume after pause or relaunch.
4. Run the focused `store_download`, `store_payload`, `store_serve`, `notifications`,
   `refresh_discovery`, `input_gates`, and `native_mouse` suites. Build with
   `cmake --build --preset win-amd64-release` and build the Xbox UWP preset. Record console
   hardware, other platform builds, controller/keyboard/mouse/touch and orientation results,
   and gameplay comparisons separately. Live game navigation follows the workspace's testing
   preference once the updated build is ready.

### Implementation evidence

- 2026-12-03, scheduler and state. The download service uses two workers, a profile-local
  `store/download-queue.json` journal, and a verification record before the final package rename.
  `store_download` passed simultaneous transfers, durable order and pause states, cancellation,
  persistent discovery acknowledgement, and interruption recovery after a verified rename.
  Gameplay uses the automatic-pause policy until a device qualifies for continued transfer.
- 2026-12-03, first Windows UI pass. The Downloads route reached the guest panel, and the
  queue fixture loaded from the test profile. The first scene inherited offer-page chrome
  and displayed blank rows. The revised scene uses the stock error dialog's three neon layers
  with a blue tint, a black backing, and the shared portrait button material. It removes the
  offer picture and View Item hint. Landscape keyboard and mouse input changed the fixture's
  global pause and canceled an individual download. The first blue-frame capture exposed
  excessive control widths. The layout now insets the panel content, uses native ellipsis for
  narrow rows, and gives History and Cancel All an explicit Back control.
- 2026-12-03, offscreen Windows portrait. The 304 × 720 guest render reached the refresh prompt
  through Play and continued to Your Songs after Back with the fixture still pending.
  A `dlc_top_xbox_ptb.dta` request exposed a missing built-in front menu. The front menu now
  accepts the six supported locale IDs and retains the shared provider paths.
- 2026-12-03, narrow layout and empty queue. The offscreen Windows portrait run matched the
  queue and history row outlines to the native frame and exercised individual cancellation,
  global pause, Cancel All, the empty state and return to RhythmVerse. Empty data stays out of
  the native list widget after the last download is removed. Screens and the input trace are
  under `out/rhythmverse-queue-qa/portrait/`.
- 2026-12-03, offscreen Windows landscape. The 1707 × 720 guest render kept the title, rows,
  and controls inside the blue frame. History, Play refresh and Ignore, Cancel All, and
  restored RhythmVerse focus passed using the same fixture. An earlier keyboard and mouse
  run verified individual cancel and global resume. Screens and traces are under
  `out/rhythmverse-queue-qa/landscape/`. Physical controller, touch, console testing and
  in-song performance qualification remain unverified.
- 2026-12-04, redesigned guest panels. Downloads and History use a fixed header and footer around
  a four-row viewport. Landscape uses horizontal bars and binding glyphs. Portrait uses smaller
  progress rings and shares the pause menu's symmetric border-fitting routine. The list supports a
  draggable scrollbar, wheel, right stick and touch swipe. Progress updates leave the viewport
  in place and row actions resolve the displayed job's durable ID. Explicit refresh captures pending
  IDs before navigating to discovery, and later installs stay pending. The Xbox UWP release build
  passed. See `out/rhythmverse-queue-qa/build-xbox.log`.
- 2026-12-04, Windows release build and focused checks passed. The ten suites include
  `store_download`, `store_payload`, `store_serve`, `notifications`, `refresh_discovery`,
  `input_gates`, `native_mouse`, `portrait_layout`, `menu_payload`, and `settings_screen`.
  Coverage includes durable queue IDs, retained paused progress, the explicit discovery snapshot
  and scroll input boundaries. See `out/rhythmverse-queue-qa/build-win-final.log` and
  `out/rhythmverse-queue-qa/focused-ctest.log`.
- 2026-12-04, installed record check. `check-download-queue game` passed 24 checks against the
  retail templates, covering landscape and a 304 × 720 portrait aspect. The broader runtime header
  fixture stopped at the tutorial button-names template before queue generation. Live render and
  device input checks remain open, along with the matched gameplay performance runs.
