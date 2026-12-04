cmake_minimum_required(VERSION 3.21)

project(traduku VERSION 0.4.0 DESCRIPTION
    "Clipboard translator powered by any OpenAI-compatible LLM (streaming)"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(QT_MIN_VERSION "6.4.0")
# Multimedia is asked for on Windows only, and only because something there
# actually links it: the Windows sound backend plays the system .wav files
# through QMediaPlayer (WMF). Nothing else in the tree touches Qt Multimedia -
# the freedesktop path detached-launches pw-play/paplay/aplay - so requiring
# it everywhere made every Linux package carry a dependency no code used.
set(LT_QT_COMPONENTS Core Gui Widgets Network Test Core5Compat DBus)
if(WIN32)
    list(APPEND LT_QT_COMPONENTS Multimedia)
endif()
find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS ${LT_QT_COMPONENTS})

# pkg-config exists to answer the X11 question. Asking it unconditionally made
# the first Windows configure die in FindPkgConfig before CMake had said a
# word about the port - the worst kind of first error: it names a tool, not a
# decision. X11 is off on Windows, so the dependency is now taken where it is
# needed (ROADMAP.md §7 W0).
if(NOT WIN32)
    find_package(PkgConfig REQUIRED)
endif()
include(CTest)
include(GNUInstallDirs)

# Declared before any add_subdirectory so tests see the switches.
# The defaults are per-platform because the layers they switch do not exist on
# every OS. A switch that can stay ON while the thing it switches cannot
# exist is a switch that eventually lies in --backend-info.
if(WIN32)
    set(LT_BUILD_X11_DEFAULT OFF)
else()
    set(LT_BUILD_X11_DEFAULT ON)
endif()
option(LT_BUILD_X11 "Build the X11 (XI2/RECORD) passive hotkey backend" ${LT_BUILD_X11_DEFAULT})

if(WIN32 AND LT_BUILD_X11)
    message(FATAL_ERROR
        "LT_BUILD_X11=ON on Windows: there is no X server to observe. The X11 "
        "layer is off there by default; do not turn it on.")
endif()

# There used to be an LT_SHELL (auto|kde|gnome|windows) and an LT_BUILD_KDE
# picking between a Plasma/KF6 shell and the GNOME shell. Tier 3 deleted the
# KDE shell: the GNOME composition (Qt + D-Bus + exec) works on Plasma too, so
# Linux builds one binary and Windows builds traduku.exe, chosen by OS.

# Which tray a build starts with (the implementation is QtTray on every
# platform). "none" is for builds that must not put an icon in the panel
# (kiosk, --translate-only image). There used to be a "kde" value selecting
# KStatusNotifierItem; the Qt tray replaced it in Plasma and the KDE one is
# deleted, so asking for it is now a configuration error - old packaging
# recipes carry `-DLT_TRAY=kde` and must fail here, not silently ship
# something else. TRADUKU_TRAY overrides it per run.
set(LT_TRAY "qt" CACHE STRING "Tray implementation: qt|none")
set_property(CACHE LT_TRAY PROPERTY STRINGS qt none)
if(NOT LT_TRAY MATCHES "^(qt|none)$")
    message(FATAL_ERROR "LT_TRAY must be one of qt, none (got '${LT_TRAY}'). "
        "The KDE (KStatusNotifierItem) tray was removed; all shells use the Qt "
        "one, which registers with the same StatusNotifier hosts (Plasma, "
        "GNOME appindicator).")
endif()

add_subdirectory(src)
add_subdirectory(tests)

# ---- install rules (used by the distro packages) --------------------------
# The binary, its .desktop and the udev rule are installed by the shell that
# was built (src/app/gnome, src/app/windows) - one build contains exactly one
# shell, chosen by OS.
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}
        OPTIONAL)
