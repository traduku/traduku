# Traduku — architecture

A clipboard translator: select text, press the trigger key twice, and the
translation streams into a DeepL-style window. Any OpenAI-compatible
endpoint works (Ollama, llama.cpp, vLLM, LM Studio, OpenAI, OpenRouter, …).

This document is the orientation guide for future developers. The golden
rule of this codebase is at the bottom; read it first if you contribute.

## Layout

```
src/
  core/        pure business logic — Qt only. No KF6, no X11, no D-Bus.
  interfaces/  abstract contracts (clipboard, hotkey, notifier, autostart,
               instance token, tray)
  platform/    implementations behind the interfaces
    qt/        QtClipboard, QtTray (SNI client), XdgAutostart, SessionInfo
    wl/        WlClipboard (wl-paste/wl-copy), ClipboardFactory (the choice)
    x11/       X11HotkeyBackend (XI2 raw + an X RECORD helper process), X11Clipboard
    evdev/     EvdevHotkeyBackend (/dev/input, the Wayland gesture)
    fdo/       FdoNotifier (freedesktop D-Bus)
    win/       hook, clipboard policy, registry autostart, balloon notifier,
               WMF sound, session facts, console
  ui/          Qt Widgets only: TranslatorWindow, SettingsDialog
  app/         the composition root:
               ShellStartup.cpp — the startup every shell runs (QPA, app
               object, parser, settings file, CLI modes)
               PlatformBackends.{h,cpp} + backends/ — the per-OS choices
               AppController.cpp, BackendInfo.cpp, SelfTest.cpp, cli.cpp,
               AppFlavour.cpp, SingleInstance.cpp, TrayChoice.cpp
               gnome/ windows/ — main(): gesture + notifier + tray wiring
               only, ~40 lines each
  tests/       unit/ (no sockets), integration/ (in-process mock SSE),
               cmake/ (gates: source-text rules the compiler cannot check),
               e2e/ (real desktops in VMs)
tools/         mock-openai.py — streaming dev endpoint; vms/ — the test grid
packaging/     arch/ (PKGBUILD + mkrelease.sh), debian/ (debhelper 13),
               windows/ (portable zip + MSI), udev/
```

Layering is strict and one-directional:

```mermaid
graph TD
    app[app] --> ui[ui]
    app --> core[core]
    app --> platform_qt[platform/qt]
    app --> platform_wl[platform/wl]
    app --> platform_x11[platform/x11]
    app --> iface[interfaces]
    ui --> core
    platform_qt --> iface
    platform_wl --> iface
    platform_x11 --> iface
    iface --> core
```

`core` must stay buildable and testable with Qt alone. If you find
yourself writing `#include <X11/Xlib.h>` (or any KF6 header) inside `core`,
stop: that is the job of `platform/...` via an interface.

## Data flow

```mermaid
sequenceDiagram
    participant U as User
    participant HK as Hotkey backend
    participant AC as AppController
    participant CB as Clipboard (Qt/Wl)
    participant CT as ChunkedTranslator
    participant LLM as LLM endpoint (SSE)
    participant W as TranslatorWindow

    U->>HK: Ctrl+C, Ctrl+C (double press)
    HK->>AC: doublePressed()
    AC->>CB: text() (MIME-typed on Wayland)
    AC->>CT: setSource(text)
    alt short text (≤ MaxWholeTextChars)
        CT->>LLM: ONE whole-text request (full context)
        LLM-->>CT: streamed deltas
        CT->>W: preview lines (chunks aligned client-side)
        CT->>CT: aligner maps whole-text to ledger slots
        CT->>W: rowCommitted(row) per slot
    else long text / align failed / truncated
        CT->>LLM: parallel per-chunk requests
        LLM-->>CT: streamed deltas
        CT->>W: rowStreaming/rowCommitted per chunk
    end
    U->>W: edits source (optional)
    W->>AC: sourceEdited
    AC->>CT: applyEdit (debounced)
    CT->>W: only dirty slots retranslated, unchanged survive
```

## The core pieces

### DoublePressDetector (core)
Pure, clock-injected state machine: same key twice within the interval
fires; the third and later presses in a burst are ignored. Every key
transition releases the arm — the two presses must be *separate* taps.
The single-press global-shortcut adapter (`ShortcutMonitor`, for the
deleted KGlobalAccel fallback) is gone with it: every listener in the tree
observes the literal pair.

### Settings (core)
Plain INI (`[General]`, `Key=Value`), *not* KConfig — the user edits it in
a text editor; KConfig's write-only format disqualifies it. The bytes are ours:
`Settings` reads and writes the file itself (no `QSettings` instance, so no
IniFormat cache to fight), every getter takes an explicit fallback, setters
stage values and `save()` writes atomically. `reload()` re-reads the file and
drops unsaved edits — `Settings` has no watcher of its own, the Linux shell adds a
`QFileSystemWatcher` on the path and calls it, so "an external edit is picked
up" is a shell behaviour, not a core promise. The config path is
`$TRADUKU_CONFIG` → `--config` → `$XDG_CONFIG_HOME/traduku/config.ini`.

### SseParser (core)
Incremental `data:`-line parser. Handles: partial lines, UTF-8 sequences
split across socket chunks (via `QStringConverter` stateful decoder),
`\uXXXX` pairs split across events, `[DONE]`, CRLF, usage chunks. Also
captures `finish_reason` (see truncation below).

### LlmStreamClient (core)
POSTs `stream: true` to `<baseUrl>/chat/completions`, pumps the reply
through `SseParser`, emits `delta`/`completed`/`failed`, exposes `cancel()`
(user-intent cancel suppresses `failed()`), and `truncated()` when the
server reports `finish_reason=length` mid-stream.

### TranslationEngine (core)
Prompt assembly (system prompt with the source-text delimiter guard,
number-format preservation, target-language sentence), one-request
serialization, language-code display names. Pure; mock-testable.

### Chunker → TranslationLedger → ChunkedTranslator (core)
The heart of the live-editing and document-translation design.

- `splitChunks(text, maxChars)` is lossless: paragraphs → sentences →
  words → hard cuts, and `join(split(t)) == t` is a *tested invariant*.
- `TranslationLedger` is the state: slots with separators and per-slot
  translations. On a source edit it diffs old/new text (LCS) and dirty
  only the slots whose source changed — untouched slots keep their
  translations, the paragraph you edited is the only one retranslated.
  The LCS walk reconstructs exact operations from the DP table
  (a greedy walk silently invents deletions — it is tested).
- `ChunkedTranslator` runs a pool of at most `MaxParallel` engines over
  the dirty slots, emits per-row streaming signals, and implements
  **Document mode**: for texts ≤ `MaxWholeTextChars` it sends ONE
  whole-text request (full literary context, faster and better than
  fragmented chunks), shows per-chunk lines live as a client-side prefix
  alignment, then re-aligns the finished text with the aligner and
  commits slot by slot.

### Aligner (core)
Maps a whole-text translation back onto source chunks. DP alignment
(Needleman-Wunsch) over word counts: `match` costs `|ln(source/target
word-ratio)| / 2` (free at 1:1 length, rising as the model compresses/
expands), drops cost `GapSource`, insertions cost `GapTarget` — the
asymmetry lets the algorithm *choose* to drop/insert empty slots. A tail
anchor (the last slot can never be dropped) pins the alignment from
drifting; empty slots get an ε-gradient so ties resolve deterministically.
Quality gate: mean cost ≤ 0.5, sanity gate: >50% empty slots ⇒ reject.
A rejected alignment falls back to per-chunk translation — a bad mapping
never reaches the user.

### Truncation resume
`finish_reason=length` on a document request → the aligned prefix is
committed, the tail chunks continue through the normal chunk pool
(starting exactly where the model stopped). Chunk requests keep their
trailing separator (the prompt asks for a verbatim tail).

### Clipboard (platform/wl + x11 + qt)
`ClipboardFactory::chooseClipboard()` decides once per session:
`WlClipboard` (the `wl-paste`/`wl-copy` tools) on a Wayland session, then
`X11Clipboard` when an X server is reachable (including the XWayland whose
`DISPLAY`/`XAUTHORITY` a background process is not given — they are read out of
`/proc`), then plain `QClipboard`. Qt's clipboard cannot be used from a
background Wayland client (measured: it returns nothing), which is why the tool
reader exists at all.

Type negotiation matters: on `text/html` a KDE sender serialises a *rich*
document as **windows-1251 quoted-printable** (`=D0=9F…`), and ignoring the
offered MIME type gets you `text/plain;charset=utf-8` encoded as *literal*
`\uXXXX` C escapes. That is the "Korean garble" bug: read the offered type
(`pickBestType`), honour its charset (`decodeWithCharset`, `QTextCodec` in
`Qt6::Core5Compat`), and keep an untyped `wl-paste` at the end of the list — an
offer list is another program's claim about itself, the bytes are the fact. As a
final safety net `core/unicodeescapes` decodes `\uXXXX` runs *only* when the text
is predominantly escapes, so translations that legitimately quote JSON survive.

### Hotkeys (platform/x11 + evdev + win)
Linux: `EvdevHotkeyBackend` reads `/dev/input/event*` — the only channel that
sees the literal Ctrl+C+C on Wayland (both GNOME and Plasma), which needs the
packaged udev `uaccess` ACL; the X11/XWayland listener (XI2 raw, with an
`XRecord` helper process where raw events are not generated — a grab would
swallow the user's Ctrl+C) is the fallback for boxes whose devices carry no
ACL. Windows: a `WH_KEYBOARD_LL` hook. There is no global-shortcut fallback:
the KGlobalAccel `Ctrl+Alt+C` one is deleted (Tier 3) because the passive
listeners cover every desktop in the grid. Every backend is a thin event
source; the double-press logic lives in `core`.

### Sounds (core + per-OS profile)
`SoundPlayer` resolves the three cues (start / finish / failure) and plays them
through a detached `pw-play`/`paplay`/`aplay` on Linux, or `QMediaPlayer` (WMF)
over the `%WINDIR%\Media` files on Windows — the only place the tree links Qt
Multimedia. It is core, not shell: on Plasma the cues sound exactly as they do
on GNOME. The old KNotification event-sound remapping (`traduku.notifyrc`,
KDE System Settings) is deleted with the KDE shell — nothing in the tree ever
fired those events, the sounds users heard always came from this player.
Playback is best-effort; `--backend-info` names the player and every
cue, because "switched off", "no theme" and "no player" are invisible otherwise.

### Shell (app/, two main()s)
One startup, two shells: Linux (app/gnome — the historical name of the one
shell that runs on GNOME *and* Plasma, no KF6) and Windows.
`runShellStartup()` (app/ShellStartup.cpp) does the
headless QPA, the app object, `configureApplication`, the parser, the settings
file and every CLI mode; a shell passes hooks for what is its own (`beforeApp`:
the Windows console attach, stderr handler and plugin probe; `displayRefusal`:
the modal a double-click has to show; `notifyTest`; `collectBackends`). What is
left in `main()` is the tray-mode wiring — which gesture backend, which
notifier, which tray, in which order — and the first-run behaviour.

The KDE shell is deleted (Tier 3): everything it added — KDBusService(Unique),
KNotification, KGlobalAccel — has a non-KF6 equivalent in the shared
composition (`SingleInstance`, `FdoNotifier`, the passive listeners), and
the Qt tray matched KdeTray entry for entry in a live Plasma session. Both
Linux shells guard the single instance with `SingleInstance` (a D-Bus name),
like Windows guards it with a named pipe. First run greets; it asks about
autostart on Windows only — the Linux package installs
`/etc/xdg/autostart/traduku.desktop` on GNOME and Plasma alike, so the
question there has an answer the user cannot change.

## UI

`TranslatorWindow`: DeepL-style, non-modal, resizable, frame-visible.
Source pane is an editable `QTextEdit` (plain-text mode), target pane
row-synchronized: one display row per ledger slot, paragraph breaks
render as *blank* rows (`displayRow()` maps slot→row; separators live in
the ledger, never in the widget). Editing the source triggers a debounced
retranslation (0.1–5.0 s, settings-controlled); Ctrl+Enter (window-local
shortcut; global hotkeys must not steal the accelerator while the window
has focus) translates immediately. Programmatic fills are guarded
(`m_programmaticSource`) so feedback loops cannot fire.

`SettingsDialog`: all core settings, *Apply* writes through (hot-reload
picks it up); *Test API* probes `<baseUrl>/models` (falls back to a
minimal chat request).

## Testing (the TDD rule — non-negotiable)

**Every feature lands test-first: write the failing test, see it fail for
the expected reason, implement, see it pass, commit.** No untested
production code; refactors without a failing test are not accepted.

- Unit tests: `QtTest`, offscreen (`QT_QPA_PLATFORM=offscreen` in CI /
  CMake env), no sockets, no `qInfo` in `core` (breaks test output).
- Integration tests: `MockSseServer` binds 127.0.0.1:0 (never the OS
  hostname — `QHostAddress::LocalHost`), per-socket buffers for
  keep-alive, echo mode (JSON-parsed prompt, uppercased words) so
  round-trip properties like `join(split(x)) == x` are asserted
  end-to-end; `setTruncateFirstRequest` exercises the resume path.
- QTest caveat: Latin test data (offscreen test runs mangle Cyrillic).
- `--selftest`: 16+ checks over real classes (core + UI), runs headless;
  `--selftest --live` is the install smoke with the mock.
- `tests/cmake/`: gates — rules a compiler cannot check and a unit test cannot
  see, each one added after the bug it refuses (a UTF-8 byte sequence inside a
  `QStringLiteral`, an ignored `packaging/` file, versions drifting apart, a
  shell that re-implements the startup).

`ctest` is the gate: every row green before any commit. The count differs per
OS by design (the X11/evdev/XDG/FDO rows do not exist on Windows and the hook/
registry rows do not exist on Linux) — `ctest -N` is the truth.

## Diagnostics

`--backend-info` is the support tool, and it runs headless. `fillCommonBackends()` fills
clipboard, clipboard hint, reasoning, the three sound cues and autostart, and
`fillClipboardReport()` is the one place a forced `TRADUKU_CLIPBOARD` is
answered; a shell adds session, desktop, gesture, notifier and tray. The gate
`tests/cmake/test_shell_startup_shared.sh` refuses a shell that re-derives any
of the common rows beside it — three copies is how one shell ended up printing
one sound cue and staying quiet about the other two.

## Packaging

`CMakeLists.txt` VERSION is the single source of truth:
`packaging/arch/PKGBUILD` `pkgver` and `packaging/debian/changelog` must
match it, and `tests/cmake/test_versions_agree.sh` fails the test suite when
they drift (both had already drifted once, silently, from each other).
`mkrelease.sh` builds the source tarball + package; the tarball includes
`packaging/debian/` (upstream source ships it — distro-agnostic).

## Roadmap

The plan, the open questions and the measured reasons behind the platform
choices live in [ROADMAP.md](ROADMAP.md) — one file, deliberately not spread
over plan/pipeline/stage documents. Architecture lives here and does not
track progress: when a decision here stops matching the code, the code is
wrong.
