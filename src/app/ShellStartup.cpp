/*
 * This file is part of Traduku.
 * Copyright (C) 2026 Traduku contributors
 * Licensed under the GNU General Public License v3.0
 */

// The startup sequence shared by all three shells. Every line here came from
// gnome/main.cpp, kde/main.cpp or windows/main.cpp; the shells keep only the
// wiring that differs. See ShellStartup.h for why one copy.

#include "ShellStartup.h"

#include "app/AppFlavour.h"
#include "app/SelfTest.h"
#include "app/cli.h"
#include "core/settings.h"

#include <QApplication>
#include <QGuiApplication>
#include <QTextStream>

namespace lt {

ShellStartup runShellStartup(const ShellHooks &hooks, int &argc, char **argv)
{
    ShellStartup st;

    QStringList argvList;
    argvList.reserve(argc);
    for (int i = 0; i < argc; ++i) {
        argvList << QString::fromLocal8Bit(argv[i]);
    }

    const auto canPick = hooks.canPickPlatform ? hooks.canPickPlatform
                                              : qtCanPickAPlatform;
    // Before the app object exists: on a headless box the platform plugin
    // cannot be created at all and Qt aborts, so a console mode has to be given
    // offscreen first. This rule written per shell is what left KDE aborting on
    // --backend-info while GNOME answered it.
    prepareCliEnvironment(argvList, canPick());

    if (hooks.beforeApp) {
        if (const int rc = hooks.beforeApp(); rc != 0) {
            st.exitCode = rc;
            return st;
        }
    }

    // A mode that draws, on a machine with nothing to draw on, says so in a
    // sentence instead of taking a Qt fatal and a core dump (measured over ssh:
    // `traduku --selftest` gave "Aborted (core dumped)", rc 134).
    if (const QString noDisplay = displayAdviceForMissingDisplay(
            argvList, canPick(), hooks.onWindows);
        !noDisplay.isEmpty()) {
        if (hooks.displayRefusal) {
            hooks.displayRefusal(noDisplay);
        } else {
            qWarning().noquote() << noDisplay;
        }
        st.exitCode = 2;
        return st;
    }

    // Widgets need QApplication, and one cannot be created after a
    // QGuiApplication, so the choice is made from argv before the first app
    // object exists (AppFlavour.h).
    const bool widgets = hooks.widgetsAlways || needsWidgets(argvList);
    st.app.reset(widgets
                     ? static_cast<QCoreApplication *>(new QApplication(argc, argv))
                     : static_cast<QCoreApplication *>(new QGuiApplication(argc, argv)));
    if (auto *widgetApp = qobject_cast<QApplication *>(st.app.get())) {
        widgetApp->setQuitOnLastWindowClosed(false);   // tray-only app
    }
    configureApplication(*st.app, hooks.shell, hooks.version);

    // One parser for every shell (app/cli.cpp). It used to live in this file
    // and be copied; the copy is what let `--version` print no version and
    // `--backend-info` be unknown on KDE while GNOME answered it.
    st.cli = parseCommandLine(*st.app, argvList, hooks.shell);
    QTextStream out(stdout), err(stderr);

    if (st.cli.wantsHelp) {
        out << cliHelpText(*st.app, hooks.shell) << '\n';
        st.exitCode = 0;
        return st;
    }
    if (st.cli.wantsVersion) {
        out << QStringLiteral("traduku %1 (%2 shell)\n")
                   .arg(QCoreApplication::applicationVersion(),
                        prettyShellName(hooks.shell));
        st.exitCode = 0;
        return st;
    }
    if (st.cli.exitCode != 0) {
        for (const QString &e : st.cli.errors) {
            err << "traduku: " << e << '\n';
        }
        err << "try --help\n";
        st.exitCode = st.cli.exitCode;
        return st;
    }

    // Settings("") would happily create a file named "", so the default
    // path ($TRADUKU_CONFIG, then XDG) has to come from the other ctor.
    st.settings.reset(st.cli.configPath.isEmpty()
                          ? new Settings
                          : new Settings(st.cli.configPath));

    switch (st.cli.mode) {
    case CliOptions::Mode::BackendInfo:
        out << formatBackendInfo(hooks.collectBackends(st.settings.get()));
        st.exitCode = 0;
        break;
    case CliOptions::Mode::SelfTest:
        st.exitCode = runSelfTest(out, st.cli.live, st.cli.configPath) == 0 ? 0 : 1;
        break;
    case CliOptions::Mode::Translate:
        // The shared one-shot path (app/cli.cpp): clipboard by session, the
        // missing-tool hint instead of "clipboard is empty", streaming stdout,
        // 0/1. Writing it per shell is what made the shells disagree about an
        // empty clipboard.
        st.exitCode = runOneShotMode(*st.app, *st.settings, st.cli);
        break;
    case CliOptions::Mode::NotifyTest:
        st.exitCode = hooks.notifyTest(*st.app);
        break;
    case CliOptions::Mode::Autostart:
        st.exitCode = runAutostartCommand(st.cli.autostartValue);
        break;
    case CliOptions::Mode::Tray:
        break;
    }
    return st;
}

} // namespace lt
