# To-do plans

Plans awaiting work, including plans paused after an initial investigation. Each carries its `YYYY-MM-DD-` creation date in the filename.

| Plan | What it covers |
| --- | --- |
| [`2026-11-29-android-release-plan.md`](2026-11-29-android-release-plan.md) | ARM64 Android port, first-launch asset import, Vulkan and mobile gameplay acceptance, and signed GitHub APK release gates. |
| [`2026-11-29-translation-plan.md`](2026-11-29-translation-plan.md) | Six translation catalogs for Ultimate and recomp text, automatic system language, and an in-game language override. |
| [`2026-11-26-apple-performance-plan.md`](2026-11-26-apple-performance-plan.md) | Planning only: sustained 60 FPS at real 1080p on iOS/macOS, measured CPU/GPU/presentation attribution, resolution and memory policy, upload/pass reduction, ARM64 math, scheduling and device acceptance. |
| [`2026-10-25-framerate-expansion-plan.md`](2026-10-25-framerate-expansion-plan.md) | Paused after P0/P1 diagnostics and gameplay pilots. No higher rate passed the in-song performance gate; the diagnostic code and results remain recorded for a later attempt. |
| [`2026-10-31-engine-compatibility-closeout-plan.md`](2026-10-31-engine-compatibility-closeout-plan.md) | Ultimate scripted acceptance, shader preparation, compile-trace counts, selective RB3 porting and first-release evidence. Planning only (E1–E6, with E3/E5 split into prompts). |
| [`2026-10-31-content-and-music-closeout-plan.md`](2026-10-31-content-and-music-closeout-plan.md) | Current-build DLC list fault, same-session store refresh, Search header, and menu-music listening routes. Planning only (C1a–C5). |
| [`2026-10-31-runtime-ui-acceptance-plan.md`](2026-10-31-runtime-ui-acceptance-plan.md) | HUD, Ultimate setting restart, graphics recovery note, Load Guard and remaining live input acceptance. Planning only (U1–U6b). |

The Load Guard document moved to [`../in-progress/`](../in-progress/) when its controller work started
on 2026-10-25; its merge record is in [`../in-progress/README.md`](../in-progress/README.md). The
background-music navigator plan moved there on 2026-10-26, when its session/mount-cache foundation
was implemented; the navigator controls themselves are not started.

When work starts on one of these, `git mv` it to [`../in-progress/`](../in-progress/).

See [`../README.md`](../README.md) for the status taxonomy.
