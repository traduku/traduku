"""E2E-9: Stage 6 - a GNOME user alone with the package.

Everything here is about the situation where nobody opens a terminal and
nobody reads the source: the package is installed, the session is a stock
GNOME, and the app has to say for itself that it exists, keep the promise
that it comes back at login, and be honest about the cues it cannot play.

Each test names the machine fact it was written against, because every one
of them was measured on ubuntu-gnome first and each contradicted an
assumption:

  * no icon in the panel (GNOME shows an SNI only with the appindicator
    extension), so a first-run greeting is the only thing that can teach the
    gesture;
  * only pw-play is installed (no paplay, no aplay), so "is there sound?"
    cannot be answered by guessing a player name;
  * the package installs /etc/xdg/autostart/traduku.desktop, so a menu tick
    that only looks at ~/.config/autostart is wrong twice over: it reads
    "off" while the app autostarts, and un-ticking removed a file that was
    not the reason it started.
"""
import json
import time

import pytest

_NOTIFY_WATCH = (
    "cat > /tmp/notify-watch.sh <<'SH'\n"
    "#!/bin/sh\n"
    "timeout 40 dbus-monitor --session "
    '"type=\'method_call\',interface=org.freedesktop.Notifications" '
    "> /tmp/notify.log 2>&1\n"
    "SH\n"
    "chmod +x /tmp/notify-watch.sh; rm -f /tmp/notify.log; "
)

USER_AUTOSTART = "/home/vm/.config/autostart/traduku.desktop"
PACKAGED_AUTOSTART = "/etc/xdg/autostart/traduku.desktop"


def _gnome_only(vm):
    if not vm.vm.endswith("-gnome"):
        pytest.skip("GNOME-specific: Plasma has no packaged autostart entry and "
                    "its own tray/first-run path (test_02 covers it)")


def _reset_autostart(vm):
    """Back to the packaged state: no user file, so the entry the package
    installs is the one in effect again."""
    vm.run(f"rm -f {USER_AUTOSTART}")


# ---------------------------------------------------------------------------
def test_first_run_tells_the_user_what_to_press(session):
    """The gesture is the whole interface, and nothing in the package says so.

    Observed on ubuntu-gnome: a fresh install autostarts, shows no icon
    (appindicator missing), and the user - who has no reason to believe the
    app is even running - never learns that Ctrl+C twice is the interface.
    The greeting is the only moment available, so its text is the product.
    """
    vm = session
    _gnome_only(vm)
    vm.run("pkill -x traduku; rm -f ~/.config/traduku/config.ini; true")

    # org.freedesktop.Notifications is a method call on gnome-shell's service,
    # so the only witness is the bus itself. Written as a script: an inline
    # `dbus-monitor ... &` over ssh holds the connection open until the
    # harness timeout, which is not the failure being looked for. The timeout
    # bounds the watcher so a red run cannot leak a monitor into the guest.
    vm.ses(_NOTIFY_WATCH + "setsid nohup /tmp/notify-watch.sh >/dev/null 2>&1 </dev/null & true")
    # The watcher has to be on the bus BEFORE the app starts, or the Notify
    # being looked for is sent into an unmonitored session and this reads an
    # empty file. Waiting for the process replaces `sleep 1`. (Its own stdout
    # stays redirected: dbus-monitor noise is not the evidence, /tmp/notify.log
    # is, and an unredirected watcher would hold the ssh channel open.)
    rc, _ = vm.wait_until("pgrep -f notify-watch.sh >/dev/null 2>&1 || pgrep -f dbus-monitor >/dev/null 2>&1", timeout=10, tick=0.2)
    assert rc == 0, "the dbus watcher never came up; the Notify would go unobserved"

    # An endpoint is configured, so the greeting must arrive without a modal
    # settings window: this app is autostarted unattended at login, and the
    # surest way to teach someone to switch autostart off is a dialog at login.
    vm.run("mkdir -p ~/.config/traduku; printf '%s\\n' '[General]' "
           "'ApiUrl=http://127.0.0.1:9/null' 'Model=m' 'SourceLang=auto' "
           "'TargetLang=ru' 'FirstRunDone=false' > ~/.config/traduku/config.ini")
    vm.ses("(setsid traduku > /tmp/first-run.out 2>&1 &) ; true")
    # ready, not six seconds: the greeting is sent before the app says it
    # is up, so this line means the Notify has already been on the bus.
    rc, _ = vm.wait_file("/tmp/first-run.out", "traduku: ready", timeout=20, tick=0.2)
    assert rc == 0, ("traduku never finished starting; first-run.out says:\n"
                    + vm.ses("cat /tmp/first-run.out")[1])

    rc, log = vm.ses("cat /tmp/notify.log")
    rc2, out = vm.ses("cat /tmp/first-run.out")
    try:
        vm.run("pkill -x traduku; true")
    except Exception:
        pass
    assert "org.freedesktop.Notifications" in log and "Notify" in log, (
        "no notification was sent on the first run; the bus log was:\n"
        f"{log}\nstdout was:\n{out}")
    lowered = log.lower()
    assert "ctrl+c" in lowered or "ctrl c" in lowered, (
        "the first-run notification never names the gesture - a greeting that "
        f"does not say what to press teaches nothing:\n{log}")
    # ... and it must not ask the question the package already answered.
    assert "start at login" not in lowered and "automatically at login" not in lowered, (
        "the GNOME first run asks about autostart, which the package installs "
        f"(packaging/gnome/traduku.desktop): {log}")


def test_first_run_does_not_grab_the_desktop_when_it_is_configured(session):
    """No modal at login. Measured by asking the XWayland server for toplevels.

    With an endpoint configured there is nothing to fill in, so the first run
    must notify and stay out of the way. The shell starts from gdm's autologin
    with nobody watching the screen, and a modal nobody asked for would sit
    there forever; the old KDE shell opened the settings dialog unconditionally
    and died with the first-run dialog it belonged to.
    """
    vm = session
    _gnome_only(vm)
    # Kill, then WAIT for the field to be empty. `pkill` reports whether it
    # signalled something, not whether the process is gone, and this test starts
    # its own instance and reads its own stdout. With a live instance still
    # holding the D-Bus name the new process printed "Traduku is already
    # running" and the test waited 20 s for a ready line that could never come
    # (measured on debian-gnome, where the session also autostarts the packaged
    # entry, so an instance can appear between the kill and the launch).
    vm.run("pkill -x traduku; true")
    rc, who = vm.wait_no_instance(timeout=10)
    assert rc == 0 and not who, (
        "an instance the test did not start is still running, so the first-run "
        f"path cannot be observed from its stdout: {who}")
    vm.run("mkdir -p ~/.config/traduku; printf '%s\\n' '[General]' "
           "'ApiUrl=http://127.0.0.1:9/null' 'Model=m' 'SourceLang=auto' "
           "'TargetLang=ru' 'FirstRunDone=false' > ~/.config/traduku/config.ini")
    vm.ses("(setsid traduku > /tmp/first-run2.out 2>&1 &) ; true")
    # ready, not six seconds: the greeting is sent before the app says it
    # is up, so this line means the Notify has already been on the bus.
    rc, _ = vm.wait_file("/tmp/first-run2.out", "traduku: ready", timeout=20, tick=0.2)
    assert rc == 0, ("traduku never finished starting; first-run2.out says:\n"
                    + vm.ses("cat /tmp/first-run2.out")[1])
    # The settings dialog is a QWidget window; on this session XWayland lists
    # it (xdotool saw the translation window in test_06).
    rc, out = vm.ses("DISPLAY=:0 XAUTHORITY=$(ls -1 /run/user/1000/.mutter-Xwaylandauth.* "
                     "2>/dev/null | head -1) xdotool search --name . getwindowname %a "
                     "2>/dev/null | tr '\\n' '|'")
    try:
        vm.run("pkill -x traduku; true")
    except Exception:
        pass
    names = out.lower()
    assert "settings" not in names or "traduku" not in names, (
        "a settings dialog opened unattended at login on a configured install: "
        f"windows were {out!r}")


# ---------------------------------------------------------------------------
def test_autostart_command_overrides_the_packaged_entry(session):
    """`--autostart=off` must stop the next login, not just tidy ~/.config.

    The tray menu is the other way in, and on this desktop the menu lives in a
    panel icon that needs a shell extension to be visible - so the command has
    to be able to finish the job by itself. Red check (measured while writing
    this): with the old implementation `off` deleted the user file, the status
    line still said the app would start, and the next login started it again.
    """
    vm = session
    _gnome_only(vm)
    rc, owner = vm.run(f"test -f {PACKAGED_AUTOSTART} && echo packaged")
    assert "packaged" in owner, f"no {PACKAGED_AUTOSTART} to override"

    _reset_autostart(vm)
    rc, out = vm.ses("traduku --autostart=status 2>&1; echo rc=$?")
    assert "rc=0" in out, f"--autostart=status failed: {out}"
    assert "autostart:" in out, f"no status line: {out}"
    assert "package" in out.lower(), (
        f"status does not say the entry comes from the package: {out}")

    rc, out = vm.ses(f"traduku --autostart=off 2>&1; echo rc=$?; "
                     f"cat {USER_AUTOSTART} 2>&1")
    assert "rc=0" in out, f"--autostart=off failed: {out}"
    assert "Hidden=true" in out, (
        "disabling left no shadowing entry, so the next login starts the app "
        f"anyway ({USER_AUTOSTART} was):\n{out}")

    rc, out = vm.ses("traduku --autostart=status 2>&1")
    assert "off" in out.lower(), f"still claims to start after off: {out}"

    rc, out = vm.ses("traduku --autostart=on 2>&1; traduku --autostart=status 2>&1")
    assert "enabled" in out.lower(), f"re-enabling did not take: {out}"

    # ... and it must answer with no session at all: the person who cannot
    # see the icon is often the person connected over ssh.
    rc, out = vm.run("env -u DISPLAY -u WAYLAND_DISPLAY -u QT_QPA_PLATFORM "
                     "traduku --autostart=status 2>&1; echo rc=$?")
    assert "rc=0" in out and "autostart:" in out, (
        f"--autostart=status needs a display, which is the one thing the user "
        f"without a panel icon may not have: {out}")

    # A typo is an error, not a tray that never exits.
    rc, out = vm.ses("traduku --autostart=yes-please 2>&1; echo rc=$?")
    assert "rc=0" not in out and "status" in out.lower(), (
        f"--autostart=yes-please was not refused as a command: {out}")
    _reset_autostart(vm)


# ---------------------------------------------------------------------------
def test_backend_info_reports_the_sound_path(session):
    """"It is silent" must be distinguishable from "it is off" and "no theme".

    ubuntu-gnome has PipeWire and exactly one player: pw-play (measured:
    paplay and aplay are not installed). So the report has to name the player
    it found here rather than the one the developer's machine happens to have.

    It also has to name every cue the profile can play. The Windows hand walk of
    2026-11-09 found the report naming one file for a three-cue profile, which
    cannot answer "which cue is the silent one" - the one
    question a user with no sound asks. So: `audio: <profile>: <player>` plus
    one `audio <event>: <file>` per cue, and every file named must be readable
    on this machine.
    """
    vm = session
    rc, out = vm.ses("traduku --backend-info 2>&1; echo rc=$?")
    assert "rc=0" in out, f"--backend-info failed: {out}"
    line = [l for l in out.splitlines() if l.startswith("audio:")]
    assert line, f"no audio: line, so a silent app cannot be diagnosed:\n{out}"
    value = line[0].split(":", 1)[1].strip()

    if value.startswith("off"):
        return                      # the user switched it off; nothing to check
    if "not found" in value or "none of" in value or "not installed" in value:
        # A refusal is allowed, but only a true one.
        rc, chk = vm.ses("for p in paplay pw-play aplay; do command -v $p; done")
        assert not chk.strip(), (
            f"the report says nothing can play sound, but these are installed: "
            f"{chk}\nreport: {value}")
        return

    # "<profile>: <player>" - the last field is the program this app would run.
    player = value.split(":")[-1].strip()
    rc, found = vm.ses(f"command -v {player}")
    assert found.strip(), f"the report names a player that is not installed: {value}"

    cues = [l for l in out.splitlines() if l.startswith("audio ")]
    assert len(cues) == 3, (
        f"the sound profile has three cues; the report named {len(cues)}: {cues}")
    for cue in cues:
        path = cue.split(":", 1)[1].strip()
        if "not found" in path or "none of" in path:
            continue                # the advice for that cue, checked above
        rc, ok = vm.ses(f"test -r {path} && echo readable")
        assert "readable" in ok, f"the report names a sound file that is not there: {cue}"


def test_backend_info_reports_autostart(session):
    """The first question after a reboot is "did it come back?", and only a
    file on that machine answers it."""
    vm = session
    rc, out = vm.ses("traduku --backend-info 2>&1")
    line = [l for l in out.splitlines() if l.startswith("autostart:")]
    assert line, f"no autostart line:\n{out}"


# ---------------------------------------------------------------------------
def test_the_window_still_fits_the_screen_at_200_percent(session):
    """200% scaling is the default on a HiDPI laptop, not a setting to dig for.

    The window asked for 980x560 logical pixels unconditionally. At scale 2
    that is 1960x1120 device pixels: on this 1280x800 display the bottom of
    the window - the buttons - is off the panel, and a Wayland client cannot
    drag it back. Measured through the QMP screendump rather than the X
    screen, because the number that matters is the scanout, not what
    Xwayland tells a client.
    """
    import re
    import time

    vm = session
    sw, sh = vm.screen_size()
    assert sw >= 800, f"the display is {sw}x{sh}, too small to conclude anything"

    vm.run("pkill -x traduku; true")
    vm.start_app(extra_env=["QT_SCALE_FACTOR=2"])   # returns at "traduku: ready"
    cur = vm.cursor()
    # Second launch asks the running instance to surface its window - the
    # same path a user reaches by clicking the (here: missing) icon twice.
    vm.ses("timeout 15 traduku >/dev/null 2>&1; true")
    # Wait for the window to be ON SCREEN, by either witness. The log line is
    # the app's own words; the mapped window in the X tree is the compositor's.
    # Waiting for the log line alone was red on debian-gnome for a reason that
    # has nothing to do with fitting: this image also runs the packaged
    # /etc/xdg/autostart entry, so an instance can already have a mapped window,
    # and surfacing an already-visible window does not run Qt's showEvent a
    # second time - nothing new is logged while the window sits on the panel at
    # exactly the size this test cares about. A witness that can go silent while
    # the thing under test is satisfied is the wrong witness.
    rc, _ = vm.wait_until(
        f"journalctl --user --no-pager --after-cursor='{cur}' 2>/dev/null"
        " | grep -qi 'window shown'"
        """ || xwininfo -root -tree 2>/dev/null | grep -q '("traduku" "traduku")'""",
        timeout=15, tick=0.3)
    _, line = vm.journal_after(cur, grep="window shown")
    _, tree = vm.ses("xwininfo -root -tree 2>/dev/null"
                     """ | grep -a '("traduku" "traduku")' | head -2""")
    try:
        vm.run("pkill -x traduku; true")
    except Exception:
        pass
    m = re.search(r'window shown "[^"]*" (\d+)x(\d+) \((\d+)x(\d+) px\)', line)
    if m:
        lw, lh, dw, dh = (int(g) for g in m.groups())
        assert (lw, lh) != (980, 560), (
            "the window kept its hard-coded 980x560 at 200% - fitToScreen was "
            "not consulted on show")
    else:
        assert rc == 0, (
            "neither the app's 'window shown' line nor a mapped traduku window "
            f"appeared after surfacing at 200%:\n{line}\n{tree}")
        t = re.search(r'\("traduku" "traduku"\)\s+(\d+)x(\d+)', tree)
        assert t, f"no mapped traduku window in the X tree:\n{tree}"
        # The X server measures the client window in device pixels on this
        # session (measured: 588x336 logical at scale 2 maps as 1176x672), so
        # the logical pair is the device pair over the scale we asked for.
        dw, dh = int(t.group(1)), int(t.group(2))
        lw, lh = dw // 2, dh // 2
        assert (dw, dh) != (980, 560), (
            "the window kept its hard-coded 980x560 at 200% - fitToScreen was "
            "not consulted on show")
    assert dw <= sw and dh <= sh, (
        f"window is {dw}x{dh} device px ({lw}x{lh} logical at scale 2) on a "
        f"{sw}x{sh} screen: the bottom of it is unreachable, and the user "
        "cannot move a Wayland window back onto the panel")


def test_the_launcher_entry_and_the_window_are_the_same_app(session):
    """GNOME pairs a window with its launcher by WM_CLASS/StartupWMClass.

    Measured on this guest: Qt gives WM_CLASS = "traduku", "traduku", and the
    shipped .desktop named no class at all, so the dash showed the launcher
    icon and a second nameless icon for the same app - the first complaint a
    GNOME user files, and one no unit test can see. The assertion compares
    the two files the compositor compares: what the window says and what the
    .desktop claims.
    """
    import time

    vm = session
    vm.run("pkill -x traduku; true")
    # xcb gives an X11 window with a readable WM_CLASS; under pure Wayland
    # there is no such property to read, and the app_id path is covered by
    # QGuiApplication::setDesktopFileName (see tests/unit/tst_cli.cpp).
    vm.start_app(extra_env=["QT_QPA_PLATFORM=xcb"])   # waits for "traduku: ready"
    # A second copy asks the running one to surface its window.
    cur = vm.cursor()
    vm.ses("timeout 15 traduku >/dev/null 2>&1; true")
    # The window must be mapped before xprop can read its class; the show is
    # what the app logs, so that is what is waited for (sleep 3 used to hope).
    rc, _ = vm.wait_journal(cur, "window shown", timeout=20, unit="traduku-e2e.service")
    assert rc == 0, "the second launch never surfaced a window to inspect"
    # Selected by pid, not by title: gnome-shell wraps every XWayland window
    # in a mutter frame that carries the same title, and the frame's WM_CLASS
    # is "mutter-x11-frames" - matching on the title would have measured the
    # compositor's decoration and called it the app. Every traduku pid is
    # asked, because the autostart instance and the one this test started can
    # coexist, and picking head -1 once selected the windowless one.
    rc, out = vm.ses(
        "for p in $(pgrep -x traduku); do xdotool search --pid $p 2>/dev/null; done "
        "| while read id; do xprop -id $id WM_CLASS 2>/dev/null; done | head -1")
    try:
        vm.run("pkill -x traduku; true")
    except Exception:
        pass
    classes = [l.split("=", 1)[1].strip().strip('"').split('"')[0]
               for l in out.splitlines() if "WM_CLASS" in l]
    classes = [c for c in classes if c]
    assert classes, (
        "no Traduku toplevel with a WM_CLASS under XWayland; xprop said:\n" + out)
    wm_class = classes[0]

    rc, desktop = vm.run("cat /usr/share/applications/traduku.desktop")
    assert rc == 0, f"no launcher entry installed: {desktop}"
    claimed = [l.split("=", 1)[1].strip() for l in desktop.splitlines()
               if l.strip().startswith("StartupWMClass")]
    assert claimed, (
        f"{wm_class} is the window's class and the launcher names none: the "
        "dash shows two icons for one app")
    assert wm_class in claimed, (
        f"window says WM_CLASS={wm_class}, launcher claims {claimed[0]}")


def test_a_russian_session_defaults_to_russian(env):
    """A user who never opens the settings dialog still gets their own language.

    The default target language is the only place the session locale is read
    (Settings falls back to QLocale::system()), and a UTF-8 locale is not the
    interesting one: C.utf8 is what every earlier test ran under, so this is
    the first time the value is anything but the built-in "en". The mock
    echoes the language it was asked for, which is the app's answer rather
    than the harness's.

    ru_RU.UTF-8 is generated here because the image ships C, C.utf8 and
    en_US.utf8 only; locale-gen is idempotent, so this costs nothing after
    the first run.
    """
    import json
    import time

    vm = env
    # Two separate sudo calls on purpose: vm.sudo prefixes the string with
    # `echo vm | sudo -S`, so an `a || b` one-liner would run only `a` as root
    # and swallow b's failure behind a redirect.
    #
    # The recipe is distro-specific and both are measured, not guessed: the
    # Ubuntu guest takes `locale-gen <name>`, the Arch guest has no such
    # argument form - it reads /etc/locale.gen, where the line ships commented
    # out (measured: three commented ru_RU lines, locale-gen after uncommenting
    # one printed "ru_RU.UTF-8... done").
    rc, have = vm.run("locale -a | grep -ci '^ru_RU.utf8$'")
    if have.strip() == "0":
        if "ubuntu" in vm.vm or "debian" in vm.vm:
            vm.sudo("apt-get install -y locales")
            vm.sudo("locale-gen ru_RU.UTF-8")
            # Debian generates only what /etc/locale.gen lists, and on trixie
            # the argument form above is a no-op for a locale the file has
            # commented out (measured on debian-kde: locales installed fine,
            # locale-gen printed nothing, `locale -a` still had no ru_RU). So do
            # what the file asks; run by hand this produced ru_RU.utf8. The
            # regex tolerates "# name" (Debian) and "#name" (Arch).
            if vm.run("locale -a | grep -ci '^ru_RU.utf8$'")[1].strip() == "0":
                vm.sudo(r"sed -i -E 's/^#[[:space:]]*(ru_RU\.UTF-8[[:space:]]+UTF-8)/\1/'"
                        " /etc/locale.gen")
                vm.sudo("locale-gen")
        else:
            vm.sudo(r"sed -i -E 's/^#[[:space:]]*(ru_RU\.UTF-8[[:space:]]+UTF-8)/\1/'"
                    " /etc/locale.gen")
            vm.sudo("locale-gen")
        rc, have = vm.run("locale -a | grep -ci '^ru_RU.utf8$'")
    assert have.strip() != "0", (
        f"could not generate ru_RU.UTF-8 on {vm.vm}: neither the distro's "
        "locale-gen argument form nor /etc/locale.gen produced it - the test "
        "fails rather than skipping, because a skipped locale test is how "
        "'works for English users only' ships")

    def ask(locale):
        cfg = f"/tmp/config-{locale}.ini"
        vm.run(f"rm -f {cfg}; mkdir -p ~/.config/traduku; "
               f"printf '%s\\n' '[General]' 'ApiUrl=http://127.0.0.1:8931/v1' "
               f"'Model=mock' > {cfg}")
        return vm.ses(f"env LC_ALL={locale} TRADUKU_CONFIG={cfg} "
                      f"traduku --translate --text {json.dumps('hello world', ensure_ascii=False)} "
                      f"2>&1; echo rc=$?")

    rc, ru = ask("ru_RU.UTF-8")
    assert "rc=0" in ru, f"translation under the Russian locale failed:\n{ru}"
    assert "Russian" in ru, (
        "a Russian session did not ask for Russian; the mock was told:\n" + ru)
    rc, en = ask("C.utf8")
    assert "English" in en, (
        "the control: under C.utf8 the same build must ask for English - if it "
        f"also says Russian, the language is hard-coded and the comparison "
        f"above proved nothing:\n{en}")


def test_non_latin_text_survives_the_whole_path(env):
    """Cyrillic in, Cyrillic out: clipboard -> window -> back to clipboard.

    A locale is not the risk here (the guest runs C.utf8 and the app speaks
    UTF-8 end to end); the risk is a single QString::toLocal8Bit or a
    latin1()-typed byte array on the way, which turns Привет into ??????? and
    only ever shows up on a real desktop with a real IME.
    """
    vm = env
    text = "Привет, мир — перевод 42"
    vm.clipset(text)
    # ensure_ascii=False is the point: json.dumps' default escapes the word to
    # \uXXXX, and the test then measures whether the shell passes backslashes
    # through - not whether the app survives Cyrillic. (It cost a detour
    # chasing a "double escaping bug" that was this line.)
    rc, out = vm.ses(f"traduku --translate --text {json.dumps(text, ensure_ascii=False)} "
                     f"2>&1; echo rc=$?")
    assert "rc=0" in out, f"one-shot translation of non-latin text failed:\n{out}"
    assert "Привет" in out, (
        f"the non-latin text did not survive the request path:\n{out}")

@pytest.mark.heavy
def test_a_relogin_starts_it_again(session):
    """Logout, login, no reboot: the app has to come back on its own.

    "Did it come back?" is the first question after an install, and the
    unified package answers it with one file - traduku installs
    /etc/xdg/autostart/traduku.desktop on GNOME and Plasma alike; the tray
    menu's "Launch on Login" writes the user-shadowing
    ~/.config/autostart/traduku.desktop. Both are exercised here,
    because both are a promise the package makes.

    The session is torn down by restarting the display manager. `loginctl
    terminate-user vm` was tried first and is not equivalent on this image: it
    leaves the user manager with no session at all (measured - no
    gnome-session-binary, no autostart apps, the display sits at a dead
    session), which measures the image's autologin rather than our entry.
    """
    import time

    from conftest import capture_sessionenv

    vm = session
    dm = "gdm" if vm.vm.endswith("-gnome") else "sddm"
    rc, active = vm.sudo(f"systemctl is-active {dm}")
    if "active" not in active:
        pytest.skip(f"no {dm} on {vm.vm}; the session is started another way there")

    # The state the desktop itself would put the app in at login.
    vm.run("rm -f ~/.config/autostart/traduku.desktop")   # the package decides
    rc, packaged = vm.run(f"test -f {PACKAGED_AUTOSTART} && echo packaged")
    assert "packaged" in packaged, f"nothing installs {PACKAGED_AUTOSTART}"

    # What "the old session is gone" means per desktop: KDE's workspace
    # target, GNOME's graphical session. `is-active` prints "inactive" for a
    # unit that never was active too, so the drain tolerates that case.
    # Probe follows the real session: debian-kde is native X11 (kwin_x11 /
    # plasma-workspace-x11.target); kwin_wayland burned 25 s x2 and skipped.
    if vm.vm.endswith("-gnome"):
        probe = "gnome-shell"
        quiescent = "graphical-session.target"
    else:
        session_type = vm.session_type()
        assert session_type in ("x11", "wayland"), (
            f"{vm.vm}: no probe mapping for session type {session_type!r} - "
            "a silently-skipping relogin is exactly the disease")
        probe = "kwin_x11" if session_type == "x11" else "kwin_wayland"
        quiescent = ("plasma-workspace-x11.target" if session_type == "x11"
                     else "plasma-workspace-wayland.target")

    def session_up():
        rc, out = vm.run(f"pgrep -cx {probe} 2>/dev/null || echo 0")
        try:
            return int(out.strip().splitlines()[-1]) > 0
        except ValueError:
            return False

    def count_app():
        # A live process, not a pgrep hit: an unreaped traduku keeps the name,
        # is counted by pgrep and has started nothing. "Did it come back after
        # login?" is exactly the question a corpse could answer yes to.
        return 0 if vm.app_alive()[0] != 0 else 1

    def cycle_dm():
        """stop -> drain -> start: this test's logout/login, with the old
        session's teardown waited for instead of raced (comment below)."""
        vm.sudo(f"systemctl stop {dm}")
        # One guest-side call, the tick inside the bounded loop - the suite's
        # wait shape. A drain that times out still gets a start: whether a
        # session comes back is the attempt loop's question, not this call's.
        vm.ses("end=$((SECONDS + 30)); "
               "while [ $SECONDS -lt $end ]; do "
               f"n=$(pgrep -x {probe} 2>/dev/null | wc -l); "
               f"st=$(systemctl --user is-active {quiescent} 2>/dev/null); "
               '[ "$n" = 0 ] && [ "$st" != active ] && { echo DRAINED; exit 0; }; '
               "sleep 0.5; done; echo DRAIN_TIMEOUT")
        vm.sudo(f"systemctl start {dm}")

    vm.run("pkill -x traduku; true")
    # Two attempts, and the distinction is the point. Measured on arch-kde:
    # `systemctl restart sddm` kills the running session abruptly, the user
    # manager queues 'stop' jobs for the session units (plasma-kwin_wayland
    # & co), and the autologin's immediate startplasma transaction is then
    # rejected - the journal says the start "is destructive" because
    # "plasma-kwin_wayland.service has 'stop' job queued, but 'start' is
    # included in transaction". sddm-helper exits 4, sddm loops
    # Removing/Adding display for ~60 s until the user manager settles, and a
    # second restart 25 s later succeeds only because the teardown is done by
    # then. So the dm is cycled stop -> drain -> start: the same logout/login
    # promise, sequenced so no start transaction ever meets a queued stop job.
    # Whether the image's display manager hands back a session is the image's
    # business; whether the app runs once a session exists is ours - so a
    # missing session is retried and then skipped, and only a session without
    # the app is a failure.
    back = 0
    for attempt in (1, 2):
        cycle_dm()
        # 25 s, not 90: when the display manager does bring a session back it
        # does it in seconds (measured - kwin_wayland exists well inside 10 s of
        # the display manager starting). A session that has not appeared
        # by then is not appearing at all, and the second attempt is the one
        # this image sometimes needs. Sitting on the first attempt for a minute
        # and a half was what made this test the slowest in the suite; the
        # number that was actually waited for was never 90.
        deadline = time.time() + 25
        while time.time() < deadline and not session_up():
            time.sleep(0.5)
        if not session_up():
            continue
        deadline = time.time() + 60
        while time.time() < deadline:
            back = count_app()
            if back:
                break
            time.sleep(0.5)
        if back:
            break
    # The display manager restart also drops the harness' view of the session,
    # so put it back before anything else reads it.
    try:
        capture_sessionenv(vm)
    except Exception as exc:                       # noqa: BLE001 - reported below
        pytest.skip(f"session did not come back to a usable state: {exc}")
    if not session_up():
        pytest.skip(f"{dm} gave no session on {vm.vm} after two restarts; the "
                    "image's autologin is what would be under test, not our entry")

    rc, who = vm.run("pgrep -af '^/usr/bin/traduku$' ; pgrep -x traduku | head -1")
    assert back, (
        f"traduku did not come back after a {dm} restart on {vm.vm}. "
        "On GNOME that means the packaged "
        f"{PACKAGED_AUTOSTART} is not honoured by the session; on Plasma the "
        "entry the first-run dialog wrote is. Either way the user's next login "
        f"is a silent one. pgrep: {who}")
    rc, out = vm.run("pgrep -a traduku | head -2")
    assert "/usr/bin/traduku" in out, (
        f"something named traduku came back but not the installed binary: {out}")
