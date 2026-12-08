"""E2E-10: the translation window raises itself above a foreign window (issue #6).

The promise: after Ctrl+C+C the window is readable *over* what the user was
working in. The witness is KWin's own stacking list (Grid.kwin_windows):
windowList() is bottom-first (measured on arch-kde: a window raised by
showForeground() sits after the xterm it covers) and each entry carries
KWin's keepAbove flag - the compositor's answer to Qt::WindowStaysOnTopHint.

What each desktop can prove here:
* X11 Plasma (debian-kde): the hint is real - Qt publishes _NET_WM_STATE_ABOVE
  and KWin answers keepAbove=true. This is where abv=true is asserted, and
  the only KWin witness that separates the #6 binary from the old one.
* Wayland Plasma (arch-kde): Qt cannot express keep-above for a native
  client - the hint is dropped, keepAbove stays false (measured) - so only
  the stacking position is asserted, and it has no teeth on KWin: the
  raise() in showForeground() wins it with and without the hint.
* GNOME/Wayland: no client may enumerate the stack and gnome-shell has no
  scripting API - the same limit test_06 documents - so the test skips.

Red-check A (verified on arch-kde): the pre-#6 installed binary -> FAIL on
the keepAbove assert (on debian-kde, where the assert lives, it is red for
the same missing flag).
Red-check B: the gesture's journal assert fails with no fresh "translating"
line (same witness as test_06's red-check A).
"""
import time

import pytest

SEED = "raise probe 4242"


@pytest.mark.gesture
def test_window_raises_above_foreign_window(env):
    vm = env
    if not vm.has_kwin():
        pytest.skip("no stacking API without KWin (see docstring)")
    ok, why = vm.focus_fresh_term()
    assert ok, f"a foreign window must sit in front to be raised over: {why}"

    cur = vm.cursor()
    vm.clipset(SEED)
    vm.double_ctrl_c()
    rc, _ = vm.wait_journal(cur, "translating", timeout=20, tick=0.2)
    assert rc == 0, "gesture produced no fresh 'translating' journal line"

    # The window maps async to the gesture; poll the stacking list.
    time.sleep(1.5)
    wl = ""
    for _ in range(15):
        wl = vm.kwin_windows()
        if "[Traduku " in wl:
            break
        time.sleep(0.3)
    assert "[Traduku " in wl, f"no Traduku window in the stacking list:\n{wl}"

    traduku = wl[wl.index("[Traduku "):]
    entry = traduku[:traduku.index("]")]
    if vm.session_type() == "x11":
        assert "abv=true" in entry, (
            f"KWin did not accept the keep-above hint for the translation window:\n{entry}")
    assert "min=false" in entry, f"the raised window is minimized:\n{entry}"
    i_trad = wl.index("[Traduku ")
    i_term = wl.find("[traduku-e2e-focus ")
    assert i_term >= 0, f"the foreign window is not in the stacking list:\n{wl}"
    assert i_trad > i_term, (
        f"the translation window sits below the foreign window:\n{wl}")
