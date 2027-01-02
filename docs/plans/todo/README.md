# To-do plans

Plans awaiting work, including plans paused after an initial investigation. Each carries its `YYYY-MM-DD-` creation date in the filename.

| Plan | What it covers |
| --- | --- |
| [Public test readiness](2027-01-02-major-refactoring-plan/2027-01-02-1-public-test-readiness.md) | Start here. Evidence rules, the GTX 970 reference PC, acceptance budgets and the public test decision. |
| [Engine boundaries and rollback](2027-01-02-major-refactoring-plan/2027-01-02-2-engine-boundaries.md) | SDK maintenance, graphics policy ownership, allocation recovery and rollback tests. |
| [Rhythm, audio and frame delivery](2027-01-02-major-refactoring-plan/2027-01-02-3-rhythm-and-frame-delivery.md) | Frame stalls, audio continuity, input timing, library previews and first-note reliability. |
| [Renderer replacement trial](2027-01-02-major-refactoring-plan/2027-01-02-4-renderer-replacement-trial.md) | Profile one costly operation group and prove parity and whole-frame savings before adoption. |
| [Device efficiency and recovery](2027-01-02-major-refactoring-plan/2027-01-02-5-device-efficiency.md) | Independent integrated GPU, Xbox, iOS, Android and Quest qualification. |
| [End-to-end testing](2026-12-13-end-to-end-testing-plan.md) | Reusable gameplay, settings and input coverage across targets. |
| [Portable builds and updates](2026-12-28-portable-builds-and-auto-update-plan.md) | Desktop distribution, updates, first launch and recovery. |

When work starts on one of these, `git mv` it to [`../in-progress/`](../in-progress/).

See [`../README.md`](../README.md) for the status taxonomy.
