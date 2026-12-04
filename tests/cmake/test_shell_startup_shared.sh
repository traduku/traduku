#!/usr/bin/env bash
# Gate: the shell startup sequence and the common --backend-info rows live in
# one place, and no shell re-implements them beside it.
#
# Why a gate and not a test. The prologue (QPA for a headless box, the app
# object, the parser, the settings file, the CLI modes) and the clipboard /
# reasoning / audio / autostart rows were written three times, in
# src/app/{gnome,kde,windows}/main.cpp. Measured before the merge: 105 identical
# lines between two of those files. The compiler checks no shell against
# another, so every one of them could quietly drop a rule - and this project
# paid for exactly that: KDE had no headless branch (traduku --backend-info
# aborted where GNOME answered), one shell printed one sound cue and stayed
# quiet about the other two, the report said "wl-clipboard" after the user set
# TRADUKU_TRAY/CLIPBOARD=x11. The KDE shell has since been deleted (Tier 3) -
# the gate keeps the rule that paid for it from returning.
#
# What is asked:
#   1. the startup runs through lt::runShellStartup(), and the shell does not
#      call prepareCliEnvironment()/parseCommandLine() itself;
#   2. the prologue takes argc by reference - QApplication stores a reference to
#      it, and QCoreApplication::arguments() is built lazily from argc+argv, so
#      a copy that dies with the frame crashes the first lazy reader (measured:
#      the KDE shell's second copy, inside KDBusService);
#   3. collectBackends() fills the common rows through fillCommonBackends(), and
#      does not re-derive audio, reasoning, clipboard hint or autostart beside
#      it.
# What is NOT asked: the wiring after the prologue (gesture, notifier, tray,
# first run). That is where the shells genuinely differ, and it is tested by
# tst_appcontroller, tst_wingui and the e2e grid.
set -u
cd "${1:-.}" || exit 2

status=0
for main in src/app/windows/main.cpp src/app/gnome/main.cpp; do
    [ -f "$main" ] || { echo "missing shell: $main"; status=1; continue; }

    # 1. the shared prologue
    if grep -q "runShellStartup" "$main"; then
        echo "ok    $main uses the shared startup"
    else
        echo "FAIL  $main does not call lt::runShellStartup(): the startup"
        echo "      sequence is being written a second time."
        status=1
    fi
    for call in "prepareCliEnvironment(" "parseCommandLine(" "cliHelpText(" \
                "runOneShotMode(" "runSelfTest(" "runAutostartCommand("; do
        if grep -q "$call" "$main"; then
            echo "FAIL  $main calls $call directly: that belongs to the shared"
            echo "      prologue (src/app/ShellStartup.cpp)."
            status=1
        fi
    done

    # 2. the shared prologue's argc lifetime
    if grep -q "int &argc" src/app/ShellStartup.h src/app/ShellStartup.cpp; then
        echo "ok    the shared startup takes argc by reference"
    else
        echo "FAIL  runShellStartup takes argc by value: QApplication keeps a"
        echo "      reference to it and QCoreApplication::arguments() is built"
        echo "      lazily, so the copy dies with the frame (the KDE shell's"
        echo "      second copy segfaulted in KDBusService for exactly this)."
        status=1
    fi

    # 3. the shared backend rows
    if grep -q "fillCommonBackends" "$main"; then
        echo "ok    $main fills the common backend rows"
    else
        echo "FAIL  $main does not call fillCommonBackends(): the --backend-info"
        echo "      rows are being written a second time."
        status=1
    fi
    for field in "r.audio = " "r.audioCues = " "r.reasoning = " \
                 "r.clipboardHint = " "r.autostart = "; do
        if grep -q "$field" "$main"; then
            echo "FAIL  $main assigns $field in its own collectBackends(): one"
            echo "      shell printing a row the others dropped is the bug this"
            echo "      gate exists for (the audio cue line shipped it)."
            status=1
        fi
    done
done
exit $status
