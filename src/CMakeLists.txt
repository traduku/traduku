# src layout - see PLAN.md
add_subdirectory(core)
add_subdirectory(interfaces)
add_subdirectory(ui)
add_subdirectory(app)
add_subdirectory(platform/qt)

# The layers below observe a *session*, and a session is an OS concept:
# wl-clipboard talks to a compositor, evdev to /dev/input, FDO notifications to
# a session bus, X11 to an X server. None of those exist on Windows, and
# asking for them there is not "a disabled feature", it is a different machine
# (ROADMAP.md §7.1). The Windows equivalents live in platform/win.
if(NOT WIN32)
    add_subdirectory(platform/wl)
    add_subdirectory(platform/fdo)
    add_subdirectory(platform/evdev)
endif()
# Built on every platform, deliberately: the Windows classes are decision +
# mechanism, and the decision half compiles (and is tested) without the OS.
# Excluding the directory on Linux would mean the Windows rules are only ever
# executed on Windows, which is one machine and no CI.
add_subdirectory(platform/win)

# ---- which shell builds the `traduku` executable (ROADMAP.md §2) ---
# Linux has one shell (app/gnome is its historical name): it runs on GNOME and
# on Plasma over Qt + D-Bus + exec, with no KF6 anywhere. The KDE shell, the
# KF6 probe and LT_SHELL were deleted in Tier 3 of REFACTOR_PLAN.md.
if(LT_BUILD_X11)
    pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11 xtst xi)
    add_subdirectory(platform/x11)
endif()

if(WIN32)
    add_subdirectory(app/windows)
else()
    add_subdirectory(app/gnome)
endif()
