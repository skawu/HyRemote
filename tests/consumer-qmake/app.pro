QT += widgets

TEMPLATE = app
TARGET = hyremote-qmake-consumer
CONFIG += c++17 console
SOURCES += main.cpp

# Set HYREMOTE_PREFIX to the prefix installed by the qmake source build, e.g.
#   set HYREMOTE_PREFIX=C:\path\to\hyremote-qmake-prefix
HYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)
isEmpty(HYREMOTE_PREFIX): error("HYREMOTE_PREFIX must point at the installed HyRemote prefix")
include("$$HYREMOTE_PREFIX/lib/cmake/HyRemote/hyremote.pri")
