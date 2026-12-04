// traduku: GNOME shell around the platform-agnostic core.
//
// Composition only, and only the part that is GNOME's own: which gesture
// backend (/dev/input), which notifier (freedesktop D-Bus), which tray, in
// which order. Everything from argv to the CLI modes is app/ShellStartup.cpp.
//
// Deliberately NO KF6 (ROADMAP.md §2): GNOME ships none of it, and every
// layer this shell needs - tray (SNI + dbusmenu), notifications (FDO),
// gesture (/dev/input), clipboard (wl-clipboard) - is plain D-Bus/ioctl/exec,
// so the GNOME build links Qt and nothing else.
//
// A box without keyboard ACLs has no gesture, and the shell refuses to start
// rather than running deaf: an app whose only interface is a key gesture is
// not an app that ignores the key.

#include "app/AppController.h"
#include "app/AppFlavour.h"
#include "app/BackendInfo.h"
#include "app/SelfTest.h"
#include "app/ShellStartup.h"
#include "app/TrayChoice.h"
#include "app/SingleInstance.h"
#include "app/cli.h"
#include "core/chunkedtranslator.h"
#include <QDebug>
#include "core/settings.h"
#include "core/soundplayer.h"
#include "platform/wl/ClipboardFactory.h"
#include "platform/wl/WlClipboard.h"
#include "platform/evdev/EvdevHotkeyBackend.h"
#include "platform/fdo/FdoNotifier.h"
#include "platform/qt/SessionInfo.h"
#include "platform/qt/QtTray.h"
#include "platform/qt/XdgAutostart.h"
#include "ui/SettingsDialog.h"

#include <QTimer>
#include "ui/TranslatorWindow.h"

#include <QApplication>
#include <QShortcut>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QTextStream>

using namespace lt;

namespace {

/// Which QApplication flavour: widgets need QApplication, and one cannot be
/// created after a QGuiApplication, so the choice is made from argv before the
/// first app object exists. The rule itself is shared with the KDE shell -
/// app/AppFlavour.cpp - because two copies of it is how KDE ended up with no
/// headless path at all.
/// The gesture stack (ROADMAP.md §2): /dev/input is the primary because
/// it is the only channel that sees the literal Ctrl+C+C on Wayland. There is
/// no fallback here by design (ROADMAP.md §X: the gsettings one is written only
/// when a system appears where /dev/input is closed by policy), so a box
/// without keyboard ACLs has no gesture and the shell refuses to start
/// rather than running deaf.
struct GestureSetup
{
    std::unique_ptr<EvdevHotkeyBackend> evdev;
    IHotkeyBackend *chosen = nullptr;
};

GestureSetup createGesture(Settings &settings, BackendReport &r)
{
    GestureSetup g;
    g.evdev = std::make_unique<EvdevHotkeyBackend>();
    g.evdev->setIntervalMs(qint64(settings.pressInterval() * 1000.0));
    if (g.evdev->start()) {
        g.chosen = g.evdev.get();
        r.hotkeyAttempts.append({QStringLiteral("evdev"),
                                 QStringLiteral("chosen (%1 keyboard(s)")
                                     .arg(g.evdev->openKeyboardCount())
                                 + QStringLiteral(")")});
        r.hotkeyChosen = QStringLiteral("evdev");
        r.gestureSource = QStringLiteral("evdev /dev/input/event*");
        r.inputAccess.clear();
    } else {
        r.hotkeyAttempts.append({QStringLiteral("evdev"), g.evdev->lastError()});
        r.inputAccess = g.evdev->lastError();
    }
    return g;
}

BackendReport collectBackends(Settings *settings)
{
    BackendReport r;
    r.shell = QStringLiteral("gnome");
    // Under a forced offscreen QPA (CI, --selftest on a headless box) the
    // platform name says nothing about the real session, so fall back to
    // XDG_SESSION_TYPE - tests/e2e asserts on this line.
    // Session (not QPA plugin - see platform/qt/SessionInfo.h): a forced
    // offscreen QPA must not make a Wayland box look like it has no Wayland.
    r.sessionType = sessionType();
    if (QGuiApplication::platformName() == QLatin1String("offscreen")
        && !r.sessionType.isEmpty()) {
        r.sessionType = QStringLiteral("%1 (qpa=offscreen)").arg(r.sessionType);
    }
    if (r.sessionType.isEmpty()) {
        r.sessionType = QGuiApplication::platformName();   // last resort
    }
    if (qpaWasForcedByUs()) {
        // Same wording as the KDE shell: "offscreen" alone reads as "no
        // session", when what is missing is our knowledge of it.
        r.sessionType = QStringLiteral("%1 (no display here)").arg(r.sessionType);
    }
    r.desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");

    fillCommonBackends(r, settings, QGuiApplication::clipboard());

    // gesture/notifier/tray: the gesture is probed for real (start/stop),
    // which is the only way --backend-info can tell "works" from "no ACL".
    Settings probeSettings;   // interval only; --backend-info must not need a config
    GestureSetup gesture = createGesture(probeSettings, r);
    if (gesture.chosen) {
        gesture.evdev->stop();
    }
    // The FDO service is what gnome-shell actually shows; no KF6, no
    // libnotify, one D-Bus call.
    r.notifier = FdoNotifier::isAvailable() ? QStringLiteral("fdo") : QString();
    // GNOME 50 + the appindicator extension gives an SNI watcher, and Qt's
    // QSystemTrayIcon is Qt's own generic SNI client there (D3). Without a
    // watcher the app still works - so report, do not fail.
    r.tray = QtTray::hostSupportsTray() ? trayDisplayName(QStringLiteral("qt"))
                                       : trayDisplayName(QStringLiteral("none"));
    return r;
}

int doNotifyTest()
{
    QTextStream out(stdout);
    FdoNotifier notifier;
    if (!FdoNotifier::isAvailable()) {
        out << "notification service: absent - " << notifier.errorText() << '\n';
        out << "       (gnome-shell owns org.freedesktop.Notifications; "
               "nothing is listening here)\n";
        return 1;
    }
    notifier.notify(QStringLiteral("Traduku"),
                    QStringLiteral("If you can read this, GNOME notifications "
                                   "work. (traduku --notify-test)"));
    // The call is fire-and-forget; wait (bounded) for the daemon's reply so
    // the exit code means something.
    QElapsedTimer waited;
    waited.start();
    while (waited.elapsed() < 3000 && notifier.lastId() == 0
           && notifier.errorText().isEmpty()) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    if (notifier.lastId() != 0) {
        out << "notification service: accepted (id " << notifier.lastId() << ")\n";
        return 0;
    }
    out << "notification service: rejected - "
        << (notifier.errorText().isEmpty() ? QStringLiteral("no reply within 3 s")
                                           : notifier.errorText())
        << '\n';
    return 1;
}

} // namespace

int main(int argc, char **argv)
{
    // Everything up to the tray is shared (app/ShellStartup.cpp): the QPA for
    // headless boxes, the app object, the parser, the settings file and the
    // console modes. This file keeps the wiring that is GNOME's own.
    ShellHooks hooks;
    hooks.shell = QStringLiteral("gnome");
    hooks.version = QStringLiteral(LT_VERSION);
    hooks.collectBackends = [](Settings *s) { return collectBackends(s); };
    hooks.notifyTest = [](QCoreApplication &) { return doNotifyTest(); };

    ShellStartup st = runShellStartup(hooks, argc, argv);
    if (st.exitCode >= 0) {
        return st.exitCode;
    }
    std::unique_ptr<QCoreApplication> app = std::move(st.app);
    std::unique_ptr<Settings> settingsHolder = std::move(st.settings);
    Settings &settings = *settingsHolder;
    QTextStream out(stdout), err(stderr);

    // ---- tray mode ------------------------------------------------------
    // One Traduku per session: a second launch wakes the running one instead
    // of starting a duplicate tray (ROADMAP.md §2).
    SingleInstance instance;
    // Declared before the controller is built? No: connected below, once the
    // controller exists. Kept next to instance.start() so the pair cannot be
    // separated by a future edit.
    if (!instance.start()) {
        // Not one sentence for every failure. "Already running" is true only
        // when the bus name is owned; a start that could not check (no session
        // bus - `env -i traduku`, ssh, a broken user session) used to print
        // exactly that and exit 0, sending the user to look for a copy that
        // was never there. The verdict names the reason and the status.
        const lt::SingleInstanceVerdict verdict = lt::singleInstanceVerdict(instance.errorText());
        out << verdict.message;
        out.flush();
        return verdict.exitCode;
    }

    // A tray app that silently never reacts to Ctrl+C+C is worse than a
    // refusal, so a working gesture backend is a hard requirement.
    BackendReport report;
    GestureSetup gesture = createGesture(settings, report);
    if (!gesture.chosen) {
        report.shell = QStringLiteral("gnome");
        err << "traduku: no gesture backend available - Ctrl+C+C would do "
               "nothing.\n";
        err << formatBackendInfo(report);
        return 5;
    }

    // The composition root is DE-agnostic: build the backends, hand them
    // over, run. No tray icon yet (Stage 5) - running tray-less is a
    // requirement, not a fallback: GNOME shows an SNI only with an
    // extension installed.
    FdoNotifier notifier;
    SoundPlayer sound(&settings);
    auto clipboard = createClipboard(sessionType(), {}, QGuiApplication::clipboard());
    TranslatorWindow window;
    ChunkedTranslator pipeline(&settings);
    AppController controller({&settings, clipboard.get(), &notifier, &sound,
                              &window, &pipeline});
    controller.setHotkey(gesture.chosen);
    // "Traduku is already running (asked it to surface its window)" is
    // printed above; this is the half that makes it true.
    QObject::connect(&instance, &SingleInstance::activateRequested, &controller,
                     &AppController::surfaceWindow);

    auto openSettings = [&settings]() {
        SettingsDialog dlg(&settings);
        dlg.exec();
    };
    QObject::connect(&controller, &AppController::settingsRequested, app.get(), openSettings);

    // ---- tray ------------------------------------------------------------
    // QSystemTrayIcon, which on Wayland is Qt's generic DBus SNI client
    // (measured on this desktop against our own SNI client, which lost). Its
    // menu reproduces what the KDE tray used to
    // offer - left click translates, right click is the menu - and the KDE
    // implementation is now deleted, so this is the only tray in the tree -
    // verified in a live Plasma session and in GNOME's appindicator host.
    // The id IS the file name, and it has to be the name the package uses
    // (/etc/xdg/autostart/traduku.desktop): XDG shadowing works by file name,
    // so an entry called dev.traduku.Traduku could never disable the packaged
    // one - "Launch on Login" then moved a file that was not the reason the
    // app started. dev.traduku.Traduku stays the D-Bus / single-instance name,
    // a different namespace that shadows nothing.
    XdgAutostart autostart(desktopBaseName(),
                           QCoreApplication::applicationFilePath());
    QtTray tray(&settings, &autostart);
    QObject::connect(&tray, &QtTray::translateRequested, &controller,
                     &AppController::translateNow);
    // The tray's language menu is a control over a setting the whole app
    // reads; the consequence of a pick lives in the controller, and a shell
    // that forgets this connect ships a menu row that leads nowhere (gate:
    // tests/cmake/test_tray_language_wiring.sh).
    QObject::connect(&tray, &QtTray::targetLanguagePicked, &controller,
                     &AppController::pickTargetLanguage);
    QObject::connect(&tray, &QtTray::settingsRequested, app.get(), openSettings);
    QObject::connect(&tray, &QtTray::quitRequested, app.get(), &QCoreApplication::quit);
    if (gesture.chosen) {
        tray.setToolTipSub(QStringLiteral("Press Ctrl+C twice to translate the clipboard"));
    }
    tray.setStatusLabel(QStringLiteral("Traduku %1 · tray qt")
                            .arg(QCoreApplication::applicationVersion()));
    tray.show();

    // ---- first run -----------------------------------------------------
    // A program whose only interface is a key gesture is invisible until
    // somebody presses it, and on GNOME there is usually no icon either (the
    // panel shows one only with the appindicator extension). The greeting is
    // the one moment that can be spent; what it may not do is ask about
    // autostart - this shell installs /etc/xdg/autostart/traduku.desktop in
    // the package, so the question has an answer the user cannot change.
    QTimer::singleShot(0, app.get(), [&]() {
        if (settings.firstRunDone()) {
            return;
        }
        settings.setFirstRunDone(true);
        settings.save();
        const FirstRunPlan plan = lt::planFirstRun(
            QStringLiteral("gnome"), tray.isAvailable(),
            !settings.apiUrl().trimmed().isEmpty());
        if (!plan.greet) {
            return;
        }
        QString body = QStringLiteral(
            "Press Ctrl+C twice quickly to translate the clipboard (a single "
            "copy is left alone).");
        if (plan.explainMissingIcon) {
            // "Where is the icon?" is the first question on a stock GNOME, and
            // the answer is an extension GNOME does not ship.
            body += QStringLiteral(
                "\n\nNo icon in the top bar? GNOME only shows one with the "
                "\u201cAppIndicator and KStatusNotifierItem Support\u201d "
                "extension (GNOME Extensions, or gnome-shell-extension-appindicator).");
        }
        if (plan.openSettings) {
            body += QStringLiteral(" Set your LLM endpoint in the window that "
                                  "just opened.");
        }
        notifier.notify(QStringLiteral("Traduku is installed"), body);
        if (plan.openSettings) {
            // Only with nothing to translate with: this app autostarts
            // unattended at login, and a modal at login is how people learn to
            // switch autostart off.
            SettingsDialog dlg(&settings);
            dlg.exec();
        }
    });

    // No tray icon yet (Stage 5), so stderr is the only way to answer the
    // one question that matters when "nothing happens": did the gesture fire
    // at all, and did the translation come back?
    QObject::connect(gesture.chosen, &IHotkeyBackend::activated, app.get(),
                     []() {
                         qInfo("traduku: gesture detected, translating the clipboard");
                     });
    QObject::connect(&pipeline, &ChunkedTranslator::startedDocument, app.get(),
                     [&tray](const QString &source, const QString &target) {
                         qInfo("traduku: translating %d chars -> %s",
                               source.size(), qUtf8Printable(target));
                         tray.setBusy(true);
                     });
    QObject::connect(&pipeline, &ChunkedTranslator::allDone, app.get(),
                     [&tray]() {
                         qInfo("traduku: translation ready");
                         tray.setBusy(false);
                     });
    QObject::connect(&pipeline, &ChunkedTranslator::failed, app.get(),
                     [&tray](const QString &reason) {
                         qInfo("traduku: translation failed: %s", qUtf8Printable(reason));
                         tray.setBusy(false);
                     });

    // No tray icon yet (Stage 5), so the window needs a way out.
    auto *quit = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Q")), &window);
    QObject::connect(quit, &QShortcut::activated, app.get(), []() { qApp->quit(); });

    // See kde/main.cpp: one sentence saying startup finished, waited for by
    // the harness instead of a sleep. tray=no is the honest GNOME default
    // (no appindicator extension), and it is printed as a fact rather than
    // omitted, so "no tray" stays distinguishable from "hung before the tray".
    lt::ReadyInfo ready;
    ready.shell = QStringLiteral("gnome");
    ready.session = sessionType();
    ready.clipboard = clipboard->backendName();
    ready.hotkey = gesture.chosen ? gesture.chosen->backendName() : QString();
    ready.trayAvailable = tray.isAvailable();
    lt::logReady(ready);

    out << QStringLiteral("Traduku is running (GNOME, %1 session): press "
                          "Ctrl+C twice to translate. Ctrl+Q quits.\n")
               .arg(sessionType());
    if (!tray.isAvailable()) {
        // Not an error: a GNOME without an SNI extension has no tray, and the
        // app is fully usable without one (gesture, window, notifications).
        out << QStringLiteral("traduku: no tray host on this session - running "
                              "tray-less. Install the AppIndicator/KStatusNotifierItem "
                              "shell extension for a panel icon.\n");
    }
    out.flush();          // a SIGINT kill would otherwise eat the banner
    return app->exec();
}
