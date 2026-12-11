# HyRemote qmake entry (Qt 5.15 LTS / C++ Widgets scope)
#
# Builds the same Shared Runtime product as the CMake entry, from source, with
# the Kit that invokes qmake: core, runtime, C++ facade, RFB transport, Widgets
# target adapter, application-surface model, watermark compositor and the Qt
# input ingress (Qt Gui private headers). Qt Quick, QuickPrivate, GL PBO and
# D3D11 native capture are intentionally absent: Qt 5 Quick is not a qualified
# product path and native capture is an exact-Qt6.8.3 capability.
#
# Usage with the Qt 5.15.2 MSVC kit (the prefix comes from the environment so an
# application .pro can locate the installed hyremote.pri the same way):
#   set HYREMOTE_PREFIX=<install-prefix>
#   qmake hyremote.pro && nmake && nmake install
#
# The prefix receives lib/HyRemoteRemoteAccess.{dll,lib},
# include/HyRemote/{RemoteAccess.h,RemoteAccessExport.h} and
# lib/cmake/HyRemote/hyremote.pri.

!win32-msvc*: error("The qmake source entry currently implements the Windows MSVC route")
!equals(QT_ARCH, x86_64): error("The qmake source entry currently implements the x64 target")
!equals(QT_MAJOR_VERSION, 5): error("Use the CMake source entry for Qt 6")
!equals(QT_MINOR_VERSION, 15): error("The Qt 5 source entry requires Qt 5.15 LTS")

TEMPLATE = lib
TARGET = HyRemoteRemoteAccess
CONFIG += shared c++17
QT += core network gui widgets gui-private

HYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)
isEmpty(HYREMOTE_PREFIX): HYREMOTE_PREFIX = $$OUT_PWD/prefix

# The release gate updates this canonical project declaration. Do not keep
# a second version literal in qmake or require CMake to execute.
HYREMOTE_PROJECT_LINES = $$cat("$$PWD/CMakeLists.txt", lines)
HYREMOTE_PROJECT_LINE = $$find(HYREMOTE_PROJECT_LINES, "^project[(]HyRemote VERSION ")
HYREMOTE_VERSION = $$section(HYREMOTE_PROJECT_LINE, " ", 2, 2)
!contains(HYREMOTE_VERSION, "^[0-9]+[.][0-9]+[.][0-9]+([.][0-9]+)?$"): error("Cannot read the canonical HyRemote version")

HYREMOTE_DEFAULT_PORT = 5921
HYREMOTE_DIAGNOSTIC_ARCH = AMD64

# A Git checkout is authoritative. Accept an explicit 40-hex attribution
# only for a Git-less source archive; never mask an unrelated HEAD.
HYREMOTE_SUPPLIED_SHA = $$(HYREMOTE_SOURCE_SHA)
!isEmpty(HYREMOTE_SUPPLIED_SHA) {
    !contains(HYREMOTE_SUPPLIED_SHA, "^[0-9a-fA-F]{40}$"): error("HYREMOTE_SOURCE_SHA must be exactly 40 hexadecimal characters")
    HYREMOTE_SUPPLIED_SHA = $$lower($$HYREMOTE_SUPPLIED_SHA)
}
HYREMOTE_SOURCE_SHA = unknown
HYREMOTE_SOURCE_ORIGIN = unknown
HYREMOTE_GIT_DIR = $$system_quote($$system_path($$PWD))
HYREMOTE_GIT_PREFIX = $$system(git -C $$HYREMOTE_GIT_DIR rev-parse --show-prefix 2>NUL, lines, HYREMOTE_GIT_RC)
equals(HYREMOTE_GIT_RC, 0):isEmpty(HYREMOTE_GIT_PREFIX) {
    HYREMOTE_SOURCE_SHA = $$system(git -C $$HYREMOTE_GIT_DIR rev-parse HEAD 2>NUL, lines, HYREMOTE_GIT_HEAD_RC)
    !equals(HYREMOTE_GIT_HEAD_RC, 0): error("Cannot resolve HyRemote Git HEAD")
    !contains(HYREMOTE_SOURCE_SHA, "^[0-9a-f]{40}$"): error("Invalid HyRemote Git HEAD")
    HYREMOTE_SOURCE_ORIGIN = git
}
!isEmpty(HYREMOTE_SUPPLIED_SHA) {
    equals(HYREMOTE_SOURCE_ORIGIN, git) {
        !equals(HYREMOTE_SUPPLIED_SHA, $$HYREMOTE_SOURCE_SHA): error("HYREMOTE_SOURCE_SHA differs from the actual HyRemote Git HEAD")
    } else {
        HYREMOTE_SOURCE_SHA = $$HYREMOTE_SUPPLIED_SHA
        HYREMOTE_SOURCE_ORIGIN = supplied
    }
}

win32: DEFINES += hyremote_remoteaccess_EXPORTS NOMINMAX WIN32_LEAN_AND_MEAN

DEFINES += HYREMOTE_HAS_RFB_TRANSPORT=1 \
           HYREMOTE_HAS_WIDGETS_ADAPTER=1 \
           HYREMOTE_HAS_WATERMARK_RENDERING=1 \
           HYREMOTE_DEFAULT_PORT=$$HYREMOTE_DEFAULT_PORT \
           HYREMOTE_DIAGNOSTIC_VERSION=\\\"$$HYREMOTE_VERSION\\\" \
           HYREMOTE_DIAGNOSTIC_SOURCE_SHA=\\\"$$HYREMOTE_SOURCE_SHA\\\" \
           HYREMOTE_DIAGNOSTIC_SOURCE_ORIGIN=\\\"$$HYREMOTE_SOURCE_ORIGIN\\\"

CONFIG(release, debug|release): DEFINES += HYREMOTE_DIAGNOSTIC_BUILD_TYPE=\\\"Release\\\"
CONFIG(debug, debug|release): DEFINES += HYREMOTE_DIAGNOSTIC_BUILD_TYPE=\\\"Debug\\\"
win32: DEFINES += HYREMOTE_DIAGNOSTIC_OS=\\\"Windows\\\"
DEFINES += HYREMOTE_DIAGNOSTIC_ARCH=\\\"$$HYREMOTE_DIAGNOSTIC_ARCH\\\"

INCLUDEPATH += $$PWD/src/core/include \
               $$PWD/src/core/src \
               $$PWD/src/runtime/src \
               $$PWD/src/integrations/cpp/include \
               $$PWD/qmake/include

include("$$PWD/src/hyremote-shared-sources.pri")
SOURCES += $$HYREMOTE_CORE_SOURCES \
           $$HYREMOTE_RUNTIME_SOURCES \
           $$HYREMOTE_CPP_SOURCES \
           $$HYREMOTE_RFB_SOURCES \
           $$HYREMOTE_WIDGETS_SOURCES \
           $$HYREMOTE_INPUT_SOURCES \
           $$HYREMOTE_AUTOMATIC_SOURCES \
           $$HYREMOTE_WATERMARK_SOURCES

# Optional VNC Authentication, mirroring the CMake option and its OpenSSL
# Crypto dependency. Default OFF preserves the insecure default configuration.
HYREMOTE_WITH_TRANSPORT_SECURITY = $$(HYREMOTE_WITH_TRANSPORT_SECURITY)
equals(HYREMOTE_WITH_TRANSPORT_SECURITY, 1) {
    SOURCES += $$HYREMOTE_SECURITY_SOURCES
    DEFINES += HYREMOTE_HAS_TRANSPORT_SECURITY=1
    OPENSSL_ROOT = $$(OPENSSL_ROOT)
    !isEmpty(OPENSSL_ROOT) {
        INCLUDEPATH += $$OPENSSL_ROOT/include
        LIBS += -L$$OPENSSL_ROOT/lib
    }
    LIBS += -llibcrypto
}

target.path = $$HYREMOTE_PREFIX/lib
INSTALLS += target

win32 {
    CONFIG(release, debug|release): HYREMOTE_IMPORT_LIB = $$OUT_PWD/release/HyRemoteRemoteAccess.lib
    CONFIG(debug, debug|release): HYREMOTE_IMPORT_LIB = $$OUT_PWD/debug/HyRemoteRemoteAccess.lib
    importlib.files = $$HYREMOTE_IMPORT_LIB
    importlib.path = $$HYREMOTE_PREFIX/lib
    INSTALLS += importlib
}

headers.files = src/integrations/cpp/include/HyRemote/RemoteAccess.h \
                qmake/include/HyRemote/RemoteAccessExport.h
headers.path = $$HYREMOTE_PREFIX/include/HyRemote
INSTALLS += headers

pri.files = hyremote.pri
pri.path = $$HYREMOTE_PREFIX/lib/cmake/HyRemote
INSTALLS += pri

# Install the same project notices as the CMake SDK. Qt and OpenSSL remain
# the adopter's own dependencies, with their separate distribution obligations.
licenses.files = $$PWD/LICENSE $$PWD/NOTICE.md
licenses.path = $$HYREMOTE_PREFIX/share/HyRemote/licenses
INSTALLS += licenses
