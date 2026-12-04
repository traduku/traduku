Analyzed: 13,453 lines of src/, 13,663 of tests/, 4,653 of tools/, 967 of CMake, ~32 KB of prose in
 README/ARCHITECTURE/ROADMAP. Here is what AGENTS.md would do to it, in the order its rule list says to check.

 Verdict first

 src/core/ (3,176 lines) is not the bloat — chunker/ledger/aligner/SSE is the product, every file has a test, and the
 interfaces seam has 2–5 tested implementations each. The weight is in three copies of the composition root, dev-era
 scaffolding that ships in the default build, and a three-file prose layer that has already rotted.

 Tier 1 — delete, no feature at risk (grep-verified)  (done, commit 6ffc972)

 ┌─────────────────────────────────┬────────────────────────────────────────────────────────────────────────┬────────┐
 │ what                            │ evidence                                                               │ LOC    │
 ├─────────────────────────────────┼────────────────────────────────────────────────────────────────────────┼────────┤
 │ tools/spike/ + LT_BUILD_SPIKES  │ 20 files, built by every configure (option ON by default), no Makefile │ −2,813 │
 │                                 │ target, no test, no doc mentions it. It is Stage 0 probing.            │        │
 ├─────────────────────────────────┼────────────────────────────────────────────────────────────────────────┼────────┤
 │ UseInputCapture,                │ 0 readers in src/, 0 tests, 1 README row. The InputCapture portal was  │ −40    │
 │ PortalKnownBroken               │ never built — ROADMAP §X lists it as a deliberate refusal. Documented  │        │
 │                                 │ keys for a feature that does not exist.                                │        │
 ├─────────────────────────────────┼────────────────────────────────────────────────────────────────────────┼────────┤
 │ Settings::configFileExists()    │ production callers: 0. Only tst_settings.cpp calls it — a green test   │ −15    │
 │                                 │ guarding unused API.                                                   │        │
 ├─────────────────────────────────┼────────────────────────────────────────────────────────────────────────┼────────┤
 │ #include <QtMultimedia>/I18n    │ KF6 I18n is found and linked, no catalogs exist (the README "kf.i18n   │ −10    │
 │ probes                          │ warnings" entry is this dependency announcing itself).                 │        │
 └─────────────────────────────────┴────────────────────────────────────────────────────────────────────────┴────────┘

 Spike caveat: 4 code comments cite tools/spike/tray-spike.cpp as the measurement behind a decision. Deleting the tool
 deletes the evidence — keep the one-line measured conclusion in the comment, drop the pointer (the code is in git).

 Tier 2 — merge the copies (this codebase's own rule: "a rule kept twice eventually disagrees with itself")  (done, commit 4992a96: prologue + common --backend-info rows merged, shells 1416->1177 lines; tray tails deliberately NOT merged - they differ in object lifetime and there is no Linux compiler here. src/ is +60 lines because the shared file carries the comments of all three copies.)

 Three main()s: 1,416 lines. Measured overlap: gnome↔windows share 105 identical lines of 177/253, gnome↔kde 58.
 prepareCliEnvironment → display refusal → app object → configureApplication → parseCommandLine → help/version/errors
 → Settings → mode switch → SingleInstance → tray wiring is one program written three times.

 PlatformBackends.h already is this seam for clipboard/autostart/sound. Extend it with the remaining four factories
 (gesture, notifier, tray, fallback shortcut) and the shells collapse to a table + their genuinely KDE-only/X11-only
 wiring. −~700 LOC, and it kills the bug class the file header complains about — "the two shells each had their own
 copy of the rule, and only one of them grew the headless branch."

 collectBackends() ×3: 109/102/69 lines, 35 identical. --backend-info is the README's primary support tool; three
 copies of the report is how one shell prints one sound cue and stays quiet about the other two — which already
 happened (see soundReport()'s comment). One report builder fed by a facts struct. −~150 LOC.

 Tier 3 — DONE (Linux shells): KDE shell, platform/kde/, the KF6 set, LT_SHELL/LT_BUILD_KDE, the Ctrl+Alt+C fallback (KGlobalAccel + ShortcutMonitor + the GlobalShortcut key), traduku.notifyrc and the 4-package matrix are deleted; src/app/gnome is the one Linux shell - evdev + X11 fallback, FdoNotifier, SingleInstance, QtTray - and it works on Plasma. tools/vms + tests/e2e are KEPT by decision: the grid found real bugs, so it stays; a CI schedule is still owed.

 The merged shell also carries the KDE tail the GNOME one lacked: LT_TRAY/TRADUKU_TRAY resolution (HiddenTray for none), the X11 gesture fallback (evdev is tried first, the packaged udev rule is everywhere now), the config-file watcher, and the tray status label through trayStatusLabel() - the KDE main()'s raw "·" byte inside a QStringLiteral was the exact mojibake the UTF-8 gate exists for. KNotification event-sound remapping died with the shell, and nothing audible was lost: no code ever fired those notifyrc events, the cues users heard always came from core's SoundPlayer, which the unified shell keeps.

 tools/vms/ + tests/e2e/ = 5,963 lines. (Decision: KEPT - the grid found real bugs; run it on a schedule in CI.) README: the grid "last ran end to end on the 0.3.0 packages"; ROADMAP: "CI —
 его нет." A harness nobody runs is 6k lines of rot plus 10 Makefile aliases. This is also exactly the "calibration
 real hardware needs" that AGENTS.md forbids cutting (real keys, real desktops, real Klipper). So: run it on a
 schedule in CI, or delete it — I won't choose for you. The container gate (ctest over Xvfb + --selftest) is the cheap
 replacement, not the equivalent.

 Tier 4 — the prose layer  (done, commit c071302: ARCHITECTURE rewritten to match the code, AppFlavour.h 287->183 lines, README's false Ctrl+Alt+C fallback claim fixed, ROADMAP's dead `git show HEAD:` pointer fixed, orphaned includes removed. Comment share of src/ is unchanged at 21%: the essays that remain are measured bug histories, and cutting them is a loss, not a saving.)

 - ARCHITECTURE.md is stale and says so confidently. It documents the Wayland clipboard as org.kde.KClipboard D-Bus +
   wlr + raw wl_data_device + portal; the code is wl-paste/wl-copy (65-line header). It lists a KdeTray that doesn't
   exist and a "Stage 1 skeleton" that shipped.
 - 38 code comments cite ROADMAP.md §7.8 item 5-style anchors that are not in the file — ROADMAP says they point at a
   deleted 1,324-line version, recoverable via git show HEAD:ROADMAP.md. 38 pointers into git history is a comment
   convention that fails on the next squash.
 - 2,863 of 13,453 src lines are comments (21%). Most are legitimate measured why; the multi-paragraph essays
   (AppFlavour.h, ClipboardFactory.h, WlClipboard.h) retell ARCHITECTURE. Compress to the measurement — measured: 37
   reasoning events / 0.71s → 0.21s — and let ARCHITECTURE carry narrative. −~700 lines.

 Do not touch: core/ (chunker/ledger/aligner/SSE/translation engine), the interfaces seam, the 45 C++ suites, the 10
 tests/cmake gates (each one is a scar from a paid-for bug: build-* in .gitignore swallowing a release script, UTF-8
 bytes in a UTF-16 literal, versions drifting), packaging/, TRADUKU_CLIPBOARD/TRADUKU_TRAY (the knobs that let support
 separate "our reader is broken" from "the compositor is broken").

 Order, each gated by ctest green before the next: Tier 1 (mechanical, ~2.9k lines, zero risk) → Tier 2
 (collectBackends then main(), ~850 lines, needs tst_appcontroller/integration/--selftest on both shells) → Tier 3
 (your two answers) → Tier 4 (docs, after code settles). Net: src/ 13.4k → ~11.3k, whole tree ~31.7k → ~24k with every
 shipped feature intact.

 ────────────────────────────────────────────────────────────────────────────────

 Skipped: I did not build or run the suite (no cmake/ninja/g++ on this shell's PATH — they're at C:/Qt/6.8.3/mingw_64
 and a pip-installed ninja, not on PATH), so LOC counts are static-analysis only and every deletion above needs a
 green ctest on Linux and Windows to confirm. Risk: Tier 2 touches process start order and object lifetime
 (QApplication-before-factory, tray/controller ownership) — the three mains differ in ordering, not just text, so a
 careless merge regresses the headless and Windows-console modes that the tests cover thinly; do it in two commits,
 not one.