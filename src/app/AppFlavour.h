/*
 * This file is part of Traduku.
 * Copyright (C) 2026 Traduku contributors
 * Licensed under the GNU General Public License v3.0
 */

#pragma once

#include <QString>
#include <QStringList>

namespace lt {

class SoundPlayer;

/*
 * The rules that decide what a shell does with its environment, kept out of
 * main() because each shell had its own copy of them and only one copy grew
 * the headless branch: `traduku --backend-info` aborted with "no platform
 * plugin could be initialized" on any box without a display. Each rule is pure
 * and pinned by tests/unit/tst_appflavour.cpp.
 *
 * Console modes run as a QGuiApplication, never a bare QCoreApplication: the
 * backend report and the clipboard factory speak QClipboard and
 * QGuiApplication::platformName(), which need a QGuiApplication to exist.
 */

/// True when this invocation draws a window (the tray app, or --selftest,
/// which screenshots itself).
bool needsWidgets(const QStringList &argv);

/// True for every console mode, --selftest included. The tray app is the one
/// thing that is not, and that distinction is what decideConsoleAttach needs.
bool printsToTerminal(const QStringList &argv);

/// True if Qt can choose a platform integration on its own: WAYLAND_DISPLAY or
/// DISPLAY in this process's environment. Deliberately not "is an X server
/// reachable" - the clipboard finds XWayland through /proc over ssh, the xcb
/// plugin only reads the environment, and conflating them is what made
/// --backend-info abort.
bool qtCanPickAPlatform();

enum class QpaDecision
{
    LeaveAsIs,        ///< a GUI mode, a human chose the QPA, or Qt can pick one
    ForceOffscreen,   ///< console mode, no QPA set, nothing for Qt to pick
};
QpaDecision decideQpa(const QStringList &argv, bool qpaSetByHuman, bool qtCanPickPlatform);

/// Give a console mode a QPA when the machine has none. A GUI mode with no
/// desktop is a broken desktop and must fail visibly; a QT_QPA_PLATFORM of the
/// user's own outranks our guess.
///
/// `qtCanPickPlatform` is the platform's answer, not a variable reading: the
/// Windows shell passes its window-station fact, because the Unix reading on a
/// logged-in Windows box forced offscreen and made `--backend-info` report
/// "tray: none (no tray host)" on a machine with a tray.
void prepareCliEnvironment(const QStringList &argv,
                           bool qtCanPickPlatform = qtCanPickAPlatform());

/// True if the call above is what put QT_QPA_PLATFORM=offscreen there: the
/// session line then says "(no display here)", because what is missing is our
/// knowledge of the session, not the session.
bool qpaWasForcedByUs();

/// A GUI-subsystem Windows binary has no stdout, so a console mode has to
/// attach to the parent console - and only when it has none of its own.
enum class ConsoleDecision { Attach, LeaveAsIs };
ConsoleDecision decideConsoleAttach(bool onWindows, bool hasConsole,
                                   bool trayApp);

/// Qt's default Windows handler routes qWarning() to OutputDebugString when the
/// process has no console: `--selftest` with no usable desktop exited 2 having
/// printed nothing at all.
QString qtConsoleMessage(const QString &type, const QString &text);

/// Why an absent QPA plugin must be refused before Qt is asked: Qt answers with
/// a fatal message and, for a GUI-subsystem binary, a modal dialog - a process
/// waiting for a hand that is not there (a scheduled task, an ssh session).
QString platformPluginProblem(const QString &requestedQpa,
                              const QStringList &installedBaseNames);

/// What to tell the user - and rc 2 - when a mode draws and this machine cannot
/// give Qt a platform to do it in. `traduku --selftest` over plain ssh produced
/// "Aborted (core dumped)", rc 134: a Qt fatal is a message about Qt, not
/// something to act on. `onWindows` picks which missing variables to name.
QString displayAdviceForMissingDisplay(const QStringList &argv,
                                       bool canPickPlatform, bool onWindows);

/// A double-clicked process has no stderr: the sentence is only a refusal if it
/// can be read, so with no console it becomes a dialogue - and with one, a
/// modal in front of a terminal or a CI runner would be worse than silence.
bool guiRefusalNeedsDialog(bool consoleAvailable);

/// The tray's status line. A UTF-8 byte sequence inside QStringLiteral() arrives
/// as one QChar per byte, so the middle dot became "A with circumflex" plus a
/// control character, and the tray menu advertised a broken build to every user
/// who looked at it.
QString trayStatusLabel(const QString &version, const QString &trayKind);

/// Sound for `--backend-info`, built for every shell at once: three copies sat
/// in three main()s, each asking about SoundEvent::Finished alone, so "the start
/// cue is silent" was indistinguishable from "the finish cue is silent".
struct SoundReport {
    QString summary;   ///< the "audio:" line: profile + the player that would run
    QStringList cues;  ///< one line per cue: "started: <file>", or the advice
};

/// Asked of one player: resolves nothing new and plays nothing, so it is safe
/// to call on the app's own player.
SoundReport soundReport(const SoundPlayer &player);

/*
 * What the first launch of an installed app should do, decided in one place:
 * deciding it per shell is how the KDE first-run dialog ended up the only one
 * in the tree. The Linux package installs /etc/xdg/autostart/traduku.desktop
 * on GNOME and Plasma alike, so asking there is a question the user cannot
 * answer; the Windows build ships no package at all, so only it may ask - and
 * GNOME's panel icon exists only with the appindicator extension, so the
 * greeting is the one moment a user learns Ctrl+C twice is the whole
 * interface.
 */
struct FirstRunPlan
{
    bool greet = false;               // notify: what to press
    bool askAboutAutostart = false;   // modal yes/no, Windows only
    bool explainMissingIcon = false;  // how to get a panel icon, GNOME only
    /// An app that autostarts at login and demands its API endpoint is an app
    /// that does not start; one that demands it when the endpoint is already
    /// set is a nag - a modal at login is how people learn to switch autostart
    /// off.
    bool openSettings = false;
};

/// `trayAvailable` is ITray::isAvailable() as measured at startup, not a guess
/// about the desktop.
FirstRunPlan planFirstRun(const QString &shell, bool trayAvailable,
                          bool endpointConfigured = true);

/// `traduku --autostart=on|off|status`, driving the same IAutostart the tray
/// menu drives: two implementations of "start at login" is how a menu and a
/// command end up disagreeing.
int runAutostartCommand(const QString &action);

/// "traduku": the autostart file name, the .desktop name, the WM_CLASS Qt
/// derives from applicationName and the StartupWMClass the package must carry.
/// Four spellings of one identity; without StartupWMClass the launcher icon and
/// the window are two entries in the dash, which is the first complaint GNOME
/// users file.
QString desktopBaseName();

/// The startup sentence the e2e harness waits for. It used to `sleep 4` per
/// test on both desktops and still went red on a loaded VM; now a startup that
/// hangs fails naming the backend it never got. Pure, so the format is tested
/// (tests/unit/tst_appflavour.cpp) rather than learned by timing out.
struct ReadyInfo
{
    QString shell;              ///< "gnome" (the Linux shell) | "windows"
    QString session;            ///< sessionType(), e.g. "wayland"
    QString clipboard;          ///< IClipboard::backendName()
    QString hotkey;             ///< IHotkeyBackend::backendName(), empty = none
    bool trayAvailable = false;
};

/// "traduku: ready (gnome, wayland; clipboard=x11 hotkey=x11-record tray=yes)"
QString readyLine(const ReadyInfo &info);

/// qInfo() of readyLine(), so every shell logs the same sentence.
void logReady(const ReadyInfo &info);

/// "Traduku is already running" is true for exactly one of
/// SingleInstance::start()'s failures - the bus name being owned. A bus-less
/// run (env -i, ssh, a broken session) used to print it and exit 0, sending the
/// user to look for a copy that was never there.
struct SingleInstanceVerdict
{
    QString message;   ///< what to print, with the reason that was measured
    int exitCode = 0;  ///< 0 for a duplicate (nothing went wrong), 1 otherwise
    bool duplicate = false;
};

SingleInstanceVerdict singleInstanceVerdict(const QString &errorText);

} // namespace lt
