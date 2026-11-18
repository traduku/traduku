/*
 * This file is part of Traduku.
 * Copyright (C) 2026 Traduku contributors
 * Licensed under the GNU General Public License v3.0
 */

#include "WinAutostart.h"

#include "WinRegistryStore.h"

#include <QDir>
#include <QStringList>

namespace lt {

namespace {

const char *const kUserRun =
    "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const char *const kMachineRun =
    "HKEY_LOCAL_MACHINE\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";

/// The Run value as the registry stores it: quoted, because the Run parser
/// splits on spaces and "C:\Program Files\Traduku\traduku.exe" without quotes
/// asks it to run a program called "C:\Program" with an argument nobody asked
/// for. Silent, and the app simply never appears at login.
QString quote(const QString &command)
{
    return QLatin1Char('"') + command + QLatin1Char('"');
}

} // namespace

RunKey autostartRunKey(const QString &valueName)
{
    return RunKey{QString::fromLatin1(kUserRun), valueName};
}

RunKey machineRunKey(const QString &valueName)
{
    return RunKey{QString::fromLatin1(kMachineRun), valueName};
}

RunKey selfTestRunKey(const QString &valueName, const QString &sandboxId)
{
    // Deliberately not under CurrentVersion: a selftest key must be
    // unambiguously ours, greppable, and impossible to confuse with the entry
    // that decides whether the user's app starts tomorrow morning.
    return RunKey{QStringLiteral("HKEY_CURRENT_USER\\Software\\Traduku\\SelfTest\\%1\\Run")
                      .arg(sandboxId),
                  valueName};
}

WinAutostart::WinAutostart(const QString &exePath, const RunKey &userKey,
                           const QList<RunKey> &machineKeys,
                           RunKeyStoreFactory factory)
    : m_exePath(exePath)
    , m_userKey(userKey)
    , m_machineKeys(machineKeys)
    , m_factory(factory ? std::move(factory) : defaultRunKeyStoreFactory())
{
}

QString WinAutostart::expectedCommand() const
{
    return quote(QDir::toNativeSeparators(m_exePath));
}

bool WinAutostart::entryPresent(const RunKey &key) const
{
    std::unique_ptr<IRunKeyStore> store = m_factory(key, true);
    return store && store->contains(key.valueName);
}

QString WinAutostart::entryValue(const RunKey &key) const
{
    std::unique_ptr<IRunKeyStore> store = m_factory(key, true);
    return store ? store->value(key.valueName) : QString();
}

bool WinAutostart::isEnabled() const
{
    // "Does this app come back at login" - the only question the menu tick and
    // --backend-info are allowed to answer. A machine-wide entry makes it true
    // whatever the user's own value says, and reporting "off" about an app that
    // starts anyway is the bug the XDG twin was written for.
    if (entryPresent(m_userKey)) {
        return true;
    }
    for (const RunKey &mk : m_machineKeys) {
        if (entryPresent(mk)) {
            return true;
        }
    }
    return false;
}

bool WinAutostart::setEnabled(bool on)
{
    m_error.clear();
    std::unique_ptr<IRunKeyStore> store = m_factory(m_userKey, false);
    if (!store) {
        m_error = QStringLiteral("there is no registry to write on this platform"
                                 " - autostart cannot be turned %1")
                      .arg(on ? QStringLiteral("on") : QStringLiteral("off"));
        return false;
    }
    // The switch owns the value under the product's name, whoever wrote it -
    // an older install, a copy of the app in another folder, a program that
    // registered itself under our name. Windows reads this value for this
    // product, so an "off" that leaves a foreign string in place is a switch
    // that does not switch, and an "on" that stops at one is a switch that
    // cannot start the app it ships in.
    if (on) {
        store->setValue(m_userKey.valueName, expectedCommand());
    } else {
        store->remove(m_userKey.valueName);
    }
    // The store knows whether the hive let it through. Reporting success on a
    // refused write is how "I enabled autostart in the menu" becomes an
    // argument with a user's own login.
    if (!store->errorText().isEmpty()) {
        m_error = store->errorText();
        return false;
    }
    return true;
}

QString WinAutostart::backendName() const
{
    return QStringLiteral("registry (%1)").arg(m_userKey.keyPath);
}

QString WinAutostart::diagnostic() const
{
    // Every entry that starts the app, named with the value it holds: printed
    // by --backend-info and by --autostart=status, where "who made it start" is
    // the question.
    QStringList parts;
    if (entryPresent(m_userKey)) {
        parts << QStringLiteral("on (%1=%2)")
                     .arg(m_userKey.keyPath, entryValue(m_userKey));
    }
    for (const RunKey &mk : m_machineKeys) {
        if (entryPresent(mk)) {
            // Reported, never written: the write side of this class is HKCU
            // only, so an entry here is the reason the app still comes back
            // after a successful off-switch.
            parts << QStringLiteral("on - machine-wide entry in %1=%2, which "
                                    "Traduku does not write and the off-switch "
                                    "cannot remove")
                         .arg(mk.keyPath, entryValue(mk));
        }
    }
    if (!parts.isEmpty()) {
        return parts.join(QStringLiteral("; "));
    }
    return QStringLiteral("off (no %1 value under %2)")
        .arg(m_userKey.valueName, m_userKey.keyPath);
}

} // namespace lt
