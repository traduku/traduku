/*
 * This file is part of Traduku.
 * Copyright (C) 2026 Traduku contributors
 * Licensed under the GNU General Public License v3.0
 */

#pragma once

#include "app/BackendInfo.h"
#include "app/cli.h"

#include <functional>
#include <memory>

class QCoreApplication;

namespace lt {

class Settings;

/*
 * Everything a shell does before it owns a tray: the argv list, the headless
 * QPA, the console, the plugin probe, the app object, the parser, the settings
 * file and the CLI modes. It lived three times (gnome, kde, windows); the
 * measured overlap was 105 identical lines between two of them, and the bug
 * history is in AppFlavour.h - a rule kept per shell is a rule that eventually
 * exists in only one of them.
 *
 * What stays in each main() is the part that genuinely differs: which gesture
 * backend, notifier and tray this shell wires, and in which order.
 */
struct ShellHooks
{
    QString shell;                    ///< "gnome" | "kde" | "windows"
    QString version;                  ///< the shell target's LT_VERSION
    bool onWindows = false;           ///< which OS's missing variables to name
    bool widgetsAlways = false;       ///< KDE: a QApplication for every mode
    /// Can Qt pick a platform integration here? Defaults to
    /// qtCanPickAPlatform(); Windows answers with the window station.
    std::function<bool()> canPickPlatform;
    /// Windows: attach to the parent console, install the stderr message
    /// handler, refuse an absent QPA plugin. Return non-zero to end the run.
    std::function<int()> beforeApp;
    /// A GUI mode with nothing to draw on is refused. Default: one line on
    /// stderr. A double-clicked process has no stderr to read, so Windows
    /// puts the same sentence on the screen.
    std::function<void(const QString &advice)> displayRefusal;
    std::function<BackendReport(Settings *)> collectBackends;
    std::function<int(QCoreApplication &)> notifyTest;
};

struct ShellStartup
{
    std::unique_ptr<QCoreApplication> app;
    std::unique_ptr<Settings> settings;
    CliOptions cli;
    /// >= 0: the invocation is over (help, version, a console mode, a
    /// refusal) and the shell returns this. -1: continue into tray mode.
    int exitCode = -1;
};

/// argc is taken by reference and handed to QApplication, which keeps a
/// reference to it: QCoreApplication::arguments() is built lazily from argc+argv,
/// so a by-value copy dies with this frame and the first lazy read segfaults.
/// Measured: the KDE shell's second copy crashed in KDBusService -> arguments().
ShellStartup runShellStartup(const ShellHooks &hooks, int &argc, char **argv);

} // namespace lt
