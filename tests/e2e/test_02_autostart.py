"""E2E-2: autostart installation — the package ships it.

A program whose only interface is a key gesture is dead code until it runs,
so "it comes back at login" is a product promise, not a nicety. The unified
Linux shell earns it the packaged way on every desktop (Tier 3: there is one
package): traduku installs /etc/xdg/autostart/traduku.desktop, the entry is
visible/editable in the desktop's own Startup Applications UI, and the user's
~/.config/autostart shadows it. The old Plasma flow — a first-run dialog that
asks Yes/No and writes ~/.config/autostart — died with the KDE shell: asking
about an entry the package already installed is a question with an answer the
user cannot change (AppFlavour.h).

Test: the file is in the package, its Exec points at the binary, nothing
hides it, and it carries no KDE-only keys (the whole reason
packaging/gnome/traduku.desktop exists).
Red check: `dpkg -P traduku` (or pacman -Rns) makes it vanish.
"""
import pytest

PACKAGED_AUTOSTART = "/etc/xdg/autostart/traduku.desktop"
USER_AUTOSTART = "/home/vm/.config/autostart/traduku.desktop"


def _owner(vm, path):
    """Which installed package owns `path` — 'the package ships it' has to be
    the package manager's answer, not the file's existence."""
    if "arch" in vm.vm:
        rc, out = vm.run(f"pacman -Qo {path} 2>&1")
    else:
        rc, out = vm.run(f"dpkg -S {path} 2>&1")
    return rc, out


def test_packaged_autostart_entry_ships_with_the_package(session):
    """The shell's autostart: installed by the package, not by a dialog."""
    vm = session

    rc, content = vm.run(f"cat {PACKAGED_AUTOSTART}")
    assert rc == 0, (f"no {PACKAGED_AUTOSTART}: a fresh install does nothing "
                     "until someone starts the app by hand - the silence this "
                     "project refuses (ROADMAP.md §1)")
    rc, owner = _owner(vm, PACKAGED_AUTOSTART)
    assert rc == 0 and "traduku" in owner, f"not owned by the package: {owner}"
    execs = [l.strip() for l in content.splitlines() if l.startswith("Exec=")]
    assert execs and any(l.split("=", 1)[1].strip().endswith("traduku") for l in execs), \
        f"no Exec pointing at the binary: {content}"
    assert "Hidden=true" not in content, f"the entry is Hidden, the session will skip it: {content}"
    assert "X-KDE" not in content, ("the autostart entry carries KDE-only keys - "
                                f"packaging/gnome/traduku.desktop must not: {content}")
    assert "Type=Application" in content and "Name=Traduku" in content, f"not a session entry: {content}"


def test_first_run_does_not_write_an_autostart_entry(session):
    """No dialog asks, so no Enter may be needed: the first launch is greet +
    nothing written into ~/.config/autostart (the packaged entry is the
    answer; a second file shadowing it is the double-start the tray menu,
    not a modal, exists to manage)."""
    vm = session
    vm.ses("pkill -x traduku; true")
    vm.run(f"rm -f {USER_AUTOSTART} ~/.config/traduku/config.ini")

    cur = vm.cursor()
    vm.ses("setsid nohup traduku >/tmp/traduku.log 2>&1 &")
    # The app's own startup line, from the journal or its own log (both
    # witnesses exist because the two session types deliver qInfo() to
    # different places; see Grid.wait_ready).
    rc, _ = vm.wait_ready(cur, path="/tmp/traduku.log", timeout=25)
    assert rc == 0, ("app never said it was up, in the journal or in its own log. "
                     "journal said:\n" + vm.ses(
                         "journalctl --user --no-pager --after-cursor='%s' | tail -15" % cur)[1]
                     + "\n/tmp/traduku.log said:\n"
                     + vm.run("head -20 /tmp/traduku.log")[1])
    vm.keyseq("esc")            # close the settings dialog if it opened
    vm.run("sleep 2")           # the greeting is a notification, not a modal
    rc, _ = vm.run(f"test -f {USER_AUTOSTART} && echo written")
    assert rc != 0, f"first run wrote {USER_AUTOSTART} - the package already ships it"
    vm.ses("pkill -x traduku; true")
