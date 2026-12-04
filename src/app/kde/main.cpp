// traduku: KDE Plasma shell around the platform-agnostic core.
//
// Composition only: settings, backends (clipboard/hotkey/notifier/sounds/
// autostart), the AppController and the tray. No business logic here.

#include "app/AppController.h"
#include "app/AppFlavour.h"
#include "app/BackendInfo.h"
#include "app/SelfTest.h"
#include "app/ShellStartup.h"
#include "app/TrayChoice.h"
#include "app/cli.h"
#include "app/cli.h"
#include "core/settings.h"
#include "core/shortcutmonitor.h"
#include "core/soundplayer.h"
#include "core/chunkedtranslator.h"
#include "platform/kde/KdeGlobalShortcut.h"
#include "platform/kde/KdeNotifier.h"
#include "platform/qt/QtTray.h"
#include "platform/qt/SessionInfo.h"
#include "platform/qt/XdgAutostart.h"
#include "platform/wl/ClipboardFactory.h"
#include "ui/SettingsDialog.h"
#include "ui/TranslatorWindow.h"

#include <KDBusService>

#include <QDBusConnection>

#include <QApplication>
#include <QFile>
#include <QFileSystemWatcher>
#include <QMessageBox>
#include <QTextStream>
#include <QTimer>
#include <memory>

// X11 headers clash with Qt's (Status/None/True/False): include LAST.
#ifdef LT_HAVE_X11
#include "platform/x11/X11HotkeyBackend.h"
#endif

using namespace lt;

namespace {

/// The tray the shell shows is configuration, not code (ROADMAP.md §2).
/// LT_TRAY=none / TRADUKU_TRAY=none gets a tray that is not there (kiosk and
/// --translate-only deployments). Returning an object instead of nullptr keeps
/// every `connect(tray, ...)` below unconditional, so nobody has to remember
/// which of them needs a null check.
class HiddenTray : public ITray
{
public:
    using ITray::ITray;
    QMenu *menu() const override { return nullptr; }
    void setBusy(bool) override {}
    void setToolTipSub(const QString &) override {}
    void show() override {}
    void setStatusLabel(const QString &) override {}
    bool isAvailable() const override { return false; }
    QString backendName() const override { return QStringLiteral("none"); }
};

/// One tray for both shells. KdeTray (KStatusNotifierItem) was removed once
/// the Qt tray matched it entry for entry in a live Plasma session; KF6's item
/// additionally segfaulted when destroyed with a live session bus, which is
/// exactly what `Quit` did in the released 0.2 build.
ITray *createTray(const QString &kind, Settings *settings, IAutostart *autostart)
{
    if (kind == QLatin1String("none")) {
        return new HiddenTray;
    }
    return new QtTray(settings, autostart);
}

/// What `traduku --backend-info` says on Plasma.
///
/// The KDE shell used not to have this option at all: the shared parser in
/// app/cli.cpp got it in Stage 1 and this main() kept its own QCommandLineParser
/// from before that, so `--backend-info` answered "Unknown option" on the
/// desktop the program is oldest on. The e2e install test is what caught it -
/// it asks both shells the same question and the KDE one could not answer.
BackendReport collectBackends(Settings *settings)
{
    BackendReport r;
    r.shell = QStringLiteral("kde");
    // Session type, not the QPA plugin name: a forced offscreen platform must
    // not make a Wayland box look like it has no Wayland (tests/e2e asserts).
    r.sessionType = sessionType();
    if (r.sessionType.isEmpty()) {
        r.sessionType = QGuiApplication::platformName();
    }
    if (qpaWasForcedByUs()) {
        // We handed this process a QPA because the environment had none. Plain
        // "offscreen" reads as "you have no session"; what is actually missing
        // is our knowledge of it - ssh inherits no XDG_SESSION_TYPE.
        r.sessionType = QStringLiteral("%1 (no display here)").arg(r.sessionType);
    }
    r.desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP");

    fillCommonBackends(r, settings, QGuiApplication::clipboard());

#ifdef LT_HAVE_X11
    // Conditions, not a probe: starting the X listener would spawn a child
    // process just to answer a question. But the *decision* is the app's own
    // (probeMode), not a paraphrase of it: this branch used to print
    // "x11/xrecord (helper: ...)" whenever DISPLAY was set and the helper
    // existed, which on a native X11 Plasma described RECORD while the app ran
    // the XI2 worker - and the XI2 worker was itself the thing that did not
    // work there, so the report hid the failure twice over.
    if (qEnvironmentVariableIsEmpty("DISPLAY")) {
        r.hotkeyAttempts.append({QStringLiteral("x11"),
                                 QStringLiteral("skipped: no DISPLAY")});
    } else {
        const auto mode = X11HotkeyBackend::probeMode();
        const QString name = X11HotkeyBackend::modeName(mode);
        const QString helper = X11HotkeyBackend::helperPath();
        if (mode == X11HotkeyBackend::Mode::Disabled) {
            r.hotkeyAttempts.append({name,
                                     QStringLiteral("unavailable: no X server "
                                                    "reachable from this session")});
        } else if (mode == X11HotkeyBackend::Mode::Record && helper.isEmpty()) {
            r.hotkeyAttempts.append({name,
                                     QStringLiteral("unavailable: traduku-record-keys "
                                                    "is not installed next to the app "
                                                    "(traduku-gnome does not ship it)")});
        } else {
            r.hotkeyAttempts.append({name, QStringLiteral("chosen")});
            r.hotkeyChosen = name;
            if (mode == X11HotkeyBackend::Mode::Record) {
                r.hotkeyChosen += QStringLiteral(" (helper: %1)").arg(helper);
                r.gestureSource = QStringLiteral("X RECORD on %1")
                                      .arg(qEnvironmentVariable("DISPLAY"));
            } else {
                r.gestureSource = QStringLiteral("XI2 raw on %1 (slave devices)")
                                      .arg(qEnvironmentVariable("DISPLAY"));
            }
        }
    }
#endif
    if (r.hotkeyChosen.isEmpty()) {
        const bool bus = QDBusConnection::sessionBus().isConnected();
        r.hotkeyAttempts.append({QStringLiteral("kglobalaccel"),
                                 bus ? QStringLiteral("chosen")
                                     : QStringLiteral("unavailable: no session bus")});
        if (bus) {
            r.hotkeyChosen = QStringLiteral("kglobalaccel");
            r.gestureSource = QStringLiteral("Plasma global shortcut (%1)")
                                  .arg(settings ? settings->globalShortcut()
                                                : QStringLiteral("unset"));
        }
    }

    r.notifier = QDBusConnection::sessionBus().isConnected()
                     ? QStringLiteral("knotification") : QString();
    r.tray = QtTray::hostSupportsTray() ? trayDisplayName(QStringLiteral("qt"))
                                        : QStringLiteral("none (no tray host)");
    return r;
}

} // namespace

int main(int argc, char **argv)
{
    // Everything up to the tray is shared (app/ShellStartup.cpp); the KDE
    // widget rule (a QApplication for every mode) is a hook, not a fork.
    ShellHooks hooks;
    hooks.shell = QStringLiteral("kde");
    hooks.version = QStringLiteral(LT_VERSION);
    hooks.widgetsAlways = true;
    hooks.collectBackends = [](Settings *s) { return collectBackends(s); };
    // Plasma has its own notification server; the KF6 path is exercised by
    // the tray and the controller, so this shell reports rather than tests.
    hooks.notifyTest = [](QCoreApplication &) {
        QTextStream(stdout) << QStringLiteral("notify: knotify (KDE notifications)\n");
        return 0;
    };

    ShellStartup st = runShellStartup(hooks, argc, argv);
    if (st.exitCode >= 0) {
        return st.exitCode;
    }
    std::unique_ptr<QCoreApplication> app = std::move(st.app);
    std::unique_ptr<Settings> settingsHolder = std::move(st.settings);
    Settings &settings = *settingsHolder;

    // ---- tray mode: single instance --------------------------------------
    // Requires a session bus (standard on KDE/GNOME; the KF6 service exits a
    // second copy automatically).
    KDBusService service(KDBusService::Unique);

    XdgAutostart autostart(desktopBaseName(),
                           QCoreApplication::applicationFilePath());
    KdeNotifier notifier;
    SoundPlayer sound(&settings);
    auto clipboard = createClipboard(QGuiApplication::platformName(), {},
                                     QApplication::clipboard());
    TranslatorWindow window;
    ChunkedTranslator pipeline(&settings);
    AppController controller({&settings, clipboard.get(), &notifier, &sound,
                              &window, &pipeline});
    // Deliberately never deleted: it is a process-lifetime object, and the
    // KDE app used to crash on exit because the tray sat on the stack here and
    // its destruction ran while the session bus was still alive
    // (tests/unit/tst_trayparity.cpp pins the rule that killed it: a menu item
    // must never tear the application down by itself).
    const TrayChoice trayChoice = resolveTrayKind(
        QLatin1String(LT_TRAY_DEFAULT), qEnvironmentVariable("TRADUKU_TRAY"));
    if (!trayChoice.warning.isEmpty()) {
        qWarning("traduku: %s", qUtf8Printable(trayChoice.warning));
    }
    qInfo("traduku: tray: %s [%s]",
          qUtf8Printable(trayDisplayName(trayChoice.kind)),
          qUtf8Printable(trayChoice.source));
    ITray *tray = createTray(trayChoice.kind, &settings, &autostart);
    // Say which build and which tray this is, in the panel itself: during the
    // Stage 6b comparison a Start-Menu relaunch quietly restarted the
    // *installed* binary and nothing on screen could tell them apart.
    tray->setStatusLabel(QStringLiteral("Traduku %1 · tray %2 [%3]")
                             .arg(QCoreApplication::applicationVersion(),
                                  trayChoice.kind, trayChoice.source));
    tray->show();

    // Hotkeys: passive X11/XWayland monitor first (needs no permission,
    // grabs nothing); Plasma global shortcut as fallback.
    std::unique_ptr<IHotkeyBackend> hotkey;
#ifdef LT_HAVE_X11
    auto x11 = std::make_unique<X11HotkeyBackend>();
    x11->setIntervalMs(qint64(settings.pressInterval() * 1000.0));
    if (x11->start()) {
        hotkey = std::move(x11);
    }
#endif
    ShortcutMonitor *monitor = nullptr;
    if (!hotkey) {
        auto *shortcut = new KdeGlobalShortcut(app.get());
        monitor = new ShortcutMonitor(shortcut, &settings, app.get());
        monitor->start();
        tray->setToolTipSub(QStringLiteral("Global shortcut: %1 (press twice)")
                               .arg(settings.globalShortcut()));
    }

    controller.setHotkey(monitor ? static_cast<IHotkeyBackend *>(monitor)
                                 : hotkey.get());
    // KF6's KDBusService::Unique exits the second copy for us and emits
    // Activate in the first. Without this connection an icon click is a no-op
    // indistinguishable from a dead app - the GNOME shell has the same pair
    // (SingleInstance::activateRequested), and the message both shells print
    // promises exactly this.
    // activateRequested, not Activate: KF6 made Activate private and this is
    // the public spelling (extra QVariantMap argument is dropped - Qt lets a
    // slot take fewer arguments than the signal carries).
    QObject::connect(&service, &KDBusService::activateRequested, &controller,
                     &AppController::surfaceWindow);
    QObject::connect(tray, &ITray::translateRequested,
                     &controller, &AppController::translateNow);
    // The tray's language menu is a control over a setting the whole app
    // reads; the consequence of a pick lives in the controller, and a shell
    // that forgets this connect ships a menu row that leads nowhere (gate:
    // tests/cmake/test_tray_language_wiring.sh).
    QObject::connect(tray, &ITray::targetLanguagePicked,
                     &controller, &AppController::pickTargetLanguage);
    QObject::connect(tray, &ITray::quitRequested, app.get(),
                     [&]() { app->quit(); });   // trays only ask, the shell leaves
    QObject::connect(&controller, &AppController::settingsRequested, app.get(),
                     [&]() {
                         SettingsDialog dlg(&settings);
                         dlg.exec();
                     });
    QObject::connect(tray, &ITray::settingsRequested, app.get(), [&]() {
        SettingsDialog dlg(&settings);
        dlg.exec();
    });

    // Follow live settings changes made by the dialog, the tray menu, or
    // an external editor of config.ini (KConfigWatcher equivalent).
    QObject::connect(&settings, &Settings::changed, app.get(), [&]() {
#ifdef LT_HAVE_X11
        if (auto *x = dynamic_cast<X11HotkeyBackend *>(hotkey.get())) {
            x->setIntervalMs(qint64(settings.pressInterval() * 1000.0));
        }
#endif
    });
    QFileSystemWatcher configWatcher;
    if (QFile::exists(settings.filePath())) {
        configWatcher.addPath(settings.filePath());
    }
    QObject::connect(&configWatcher, &QFileSystemWatcher::fileChanged, app.get(),
                     [&](const QString &) {
                         settings.reload();
                         if (!QFile::exists(settings.filePath())) {
                             configWatcher.addPath(settings.filePath());
                         }
                     });

    // First run (fresh install / first launch): greet, ask about
    // autostart, open settings - a new user must not need a terminal.
    QTimer::singleShot(0, app.get(), [&]() {
        if (settings.firstRunDone()) {
            return;
        }
        settings.setFirstRunDone(true);
        settings.save();
        // The decision is shared with the GNOME shell (app/AppFlavour.cpp) and
        // differs on purpose: Plasma has no packaged autostart entry, so this
        // dialog is the only thing that can ask - and the only thing allowed to
        // write one.
        const FirstRunPlan plan = lt::planFirstRun(
            QStringLiteral("kde"), true, !settings.apiUrl().trimmed().isEmpty());
        notifier.notify(QStringLiteral("Traduku is installed"),
                        QStringLiteral("Press Ctrl+C twice quickly to "
                                       "translate the clipboard (a single "
                                       "copy is left alone). Configure your "
                                       "LLM endpoint in the settings dialog."));
        if (!plan.askAboutAutostart) {
            // Not this shell's question to ask (see AppFlavour.h): the entry is
            // installed by the package, and asking about something the user
            // cannot change is how a welcome dialog becomes a lie.
            if (plan.openSettings) {
                SettingsDialog dlg(&settings);
                dlg.exec();
            }
            return;
        }
        const auto answer = QMessageBox::question(
            &window, QStringLiteral("Welcome to Traduku"),
            QStringLiteral("Copy text anywhere, press Ctrl+C twice - the "
                           "translation window opens.\n\n"
                           "Start Traduku automatically at login?"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
        if (answer == QMessageBox::Yes && !autostart.isEnabled()) {
            autostart.setEnabled(true);
        }
        SettingsDialog dlg(&settings);
        dlg.exec();
    });

    // The "I am up" sentence. The E2E harness waits for this instead of
    // sleeping (tests/e2e/grid.py wait_journal): 4 s per test of blind waiting
    // became an event, and a startup that hangs now fails naming the backend
    // it never got, rather than with an empty screenshot 4 s later.
    lt::ReadyInfo ready;
    ready.shell = QStringLiteral("kde");
    ready.session = sessionType();
    ready.clipboard = clipboard->backendName();
    ready.hotkey = hotkey ? hotkey->backendName() : QString();
    ready.trayAvailable = tray->isAvailable();
    lt::logReady(ready);

    return app->exec();
}
