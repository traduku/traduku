/*
 * This file is part of Traduku.
 * Copyright (C) 2026 Traduku contributors
 * Licensed under the GNU General Public License v3.0
 */

#pragma once

#include <QString>
#include <memory>

class QClipboard;

namespace lt {

class IAutostart;
class IClipboard;
class Settings;
class SoundPlayer;

/*!
 * The two backends whose *identity* differs per OS, and nothing else.
 *
 * Everything else the shell assembles (the tray, the window, the notifier's
 * interface, the engine) is the same object on every platform; clipboard and
 * autostart are the two where the platform is not an implementation detail
 * but the thing itself - one reads a compositor's selection, the other a
 * registry value. They are chosen here, in exactly one file per OS, so
 * `--translate`, `--backend-info` and `--selftest` stay one code path on
 * every desktop. The rule that made this file necessary is the same one that
 * made app/cli.cpp necessary: a rule kept twice eventually disagrees with
 * itself, and the user is the one who finds out.
 */
std::unique_ptr<IClipboard> createDefaultClipboard(QClipboard *qtClipboard);
std::unique_ptr<IAutostart> createDefaultAutostart(const QString &exePath);

struct BackendReport;

/// The clipboard rows of `--backend-info`: the reader this OS picks, its own
/// complaint, and the answer to a forced TRADUKU_CLIPBOARD when the reader has
/// nothing to complain about. One function per OS because the knob this OS can
/// honour is not the knob the other one can.
void fillClipboardReport(BackendReport &r, QClipboard *qtClipboard);

/// The cue player of this platform, already wired with the right file names,
/// the right players and - the part that is easy to get wrong - the advice a
/// user of this OS can actually act on.
SoundPlayer *createDefaultSoundPlayer(Settings *settings, QObject *parent = nullptr);

/// One row of `traduku --selftest`, asked of this platform.
///
/// The rows are per-OS because a check that tests something the product does
/// not do here is worse than a missing check: it is green, and it teaches the
/// reader that green means nothing. The Windows clipboard probe cannot be
/// "wl-paste is on PATH", because on Windows the answer would be yes-or-no
/// about a tool the app never calls.
struct SelfTestRow
{
    QString what;   ///< printed after PASS/FAIL, so it has to name the thing
    bool ok = false;
    /// A row that does not apply here, with the reason. Skipped is not
    /// silently deleted, and it is not green either (ROADMAP.md §4.5b).
    QString skipReason;
};

SelfTestRow probePlatformClipboard();
SelfTestRow probePlatformAutostart(const QString &exePath);

/// Can a window be opened here at all?
///
/// This is the question that decides whether the tray app starts or refuses, so
/// it has to be asked of the OS that owns the answer. It used to be asked of
/// `AppFlavour::qtCanPickAPlatform()`, which reads DISPLAY and WAYLAND_DISPLAY:
/// on Windows those are never set, so the answer was "no display" on every
/// Windows desktop in existence, the GUI mode printed its advice and exited 2 -
/// and a double-click has no terminal to read the advice in, so the whole
/// program looked like an icon that did nothing. The Unix half of the answer is
/// still those variables, because there they really are the fact; the Windows
/// half is the window station and the desktop object, which the platform layer
/// already measures for --backend-info.
bool platformHasInteractiveDesktop();

} // namespace lt
