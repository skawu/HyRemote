# HyRemote qmake consumption shim for the qmake source build.
#
# Installed at <prefix>/lib/cmake/HyRemote/hyremote.pri, next to the CMake
# package. It states the same integration contract as cmake/hyremote.pri.in
# (public header/lib paths plus the Qt modules RemoteAccess needs) with the
# fixed include/lib directories a qmake build has no GNUInstallDirs for. A
# qmake application still owns its UI modules and its own deployment.
#
# Usage:
#   include(<prefix>/lib/cmake/HyRemote/hyremote.pri)
#   QT += widgets
#   SOURCES += main.cpp

HYREMOTE_PREFIX = $$clean_path($$PWD/../../..)

QT += core network gui
CONFIG += c++17
INCLUDEPATH += $$HYREMOTE_PREFIX/include
LIBS += -L$$HYREMOTE_PREFIX/lib -lHyRemoteRemoteAccess
