# To-do plans

Plans awaiting work, including plans paused after an initial investigation. Each carries its `YYYY-MM-DD-` creation date in the filename.

| Plan | What it covers |
| --- | --- |
| [Finish the opt-in DLC loader](2026-12-30-indexed-dlc-loader-plan.md) | Large-library startup, cache reuse, menu playback, package diagnostics and rollback qualification. |
| [iOS and iPadOS performance and thermal optimization](2026-12-26-ios-performance-thermal-plan.md) | Matched thermal and cadence captures, GPU ring waits, adaptive resize work, Vulkan copies, audio contention and Metal profiling. |
| [`2026-12-13-end-to-end-testing-plan.md`](2026-12-13-end-to-end-testing-plan.md) | Automated gameplay, settings, input, and release qualification on every supported target. |
| [`2026-12-05-portable-desktop-plan.md`](2026-12-05-portable-desktop-plan.md) | Windows ZIP, Linux tarball, and macOS DMG with portable data, first-launch import, and an Advanced launcher. |
| [`2026-10-31-engine-compatibility-closeout-plan.md`](2026-10-31-engine-compatibility-closeout-plan.md) | Ultimate scripted acceptance, shader preparation, compile-trace counts, selective RB3 porting and first-release evidence. Planning only (E1–E6, with E3/E5 split into prompts). |
| [`2026-10-31-content-and-music-closeout-plan.md`](2026-10-31-content-and-music-closeout-plan.md) | Current-build DLC list fault, same-session store refresh, Search header, and menu-music listening routes. Planning only (C1a–C5). |
| [`2026-10-31-runtime-ui-acceptance-plan.md`](2026-10-31-runtime-ui-acceptance-plan.md) | HUD, Ultimate setting restart, graphics recovery note, Load Guard and remaining live input acceptance. Planning only (U1–U6b). |

The Load Guard document moved to [`../in-progress/`](../in-progress/) when its controller work started
on 2026-10-25; its merge record is in [`../in-progress/README.md`](../in-progress/README.md). The
background-music navigator plan moved there on 2026-10-26, when its session/mount-cache foundation
was implemented; the navigator controls themselves are not started.

When work starts on one of these, `git mv` it to [`../in-progress/`](../in-progress/).

See [`../README.md`](../README.md) for the status taxonomy.
