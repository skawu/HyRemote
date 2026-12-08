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

!win32: error("The qmake entry currently qualifies Windows x64 with Qt 5.15 LTS only")

TEMPLATE = lib
TARGET = HyRemoteRemoteAccess
CONFIG += shared c++17
QT += core network gui widgets gui-private

HYREMOTE_PREFIX = $$(HYREMOTE_PREFIX)
isEmpty(HYREMOTE_PREFIX): HYREMOTE_PREFIX = $$OUT_PWD/prefix

HYREMOTE_VERSION = 0.0.0
HYREMOTE_DEFAULT_PORT = 5921
HYREMOTE_DIAGNOSTIC_ARCH = $$(HYREMOTE_DIAGNOSTIC_ARCH)
isEmpty(HYREMOTE_DIAGNOSTIC_ARCH) {
    contains(QT_ARCH, arm64): HYREMOTE_DIAGNOSTIC_ARCH = ARM64
    else: contains(QT_ARCH, x86_64): HYREMOTE_DIAGNOSTIC_ARCH = AMD64
    else: HYREMOTE_DIAGNOSTIC_ARCH = unknown
}
# Build identity. An env-supplied HYREMOTE_SOURCE_SHA covers a detached source
# archive; a Git checkout is authoritative only when the worktree root really is
# this source tree, so an enclosing application repository can never be claimed
# as the platform commit (the same rule the CMake entry enforces).
HYREMOTE_SOURCE_SHA = $$(HYREMOTE_SOURCE_SHA)
HYREMOTE_SOURCE_ORIGIN = unknown
!isEmpty(HYREMOTE_SOURCE_SHA) {
    HYREMOTE_SOURCE_ORIGIN = supplied
} else {
    win32: HYREMOTE_GIT_ROOT = $$system(git -C $$shell_path($$PWD) rev-parse --show-toplevel 2>NUL)
    else: HYREMOTE_GIT_ROOT = $$system(git -C $$shell_path($$PWD) rev-parse --show-toplevel 2>/dev/null)
    equals(HYREMOTE_GIT_ROOT, $$clean_path($$PWD)) {
        win32: HYREMOTE_SOURCE_SHA = $$system(git -C $$shell_path($$PWD) rev-parse HEAD 2>NUL)
        else: HYREMOTE_SOURCE_SHA = $$system(git -C $$shell_path($$PWD) rev-parse HEAD 2>/dev/null)
        !isEmpty(HYREMOTE_SOURCE_SHA): HYREMOTE_SOURCE_ORIGIN = git
    }
    isEmpty(HYREMOTE_SOURCE_SHA): HYREMOTE_SOURCE_SHA = unknown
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

SOURCES += \
    src/core/src/capabilities.cpp \
    src/core/src/detail/mailbox.cpp \
    src/core/src/frame.cpp \
    src/core/src/input.cpp \
    src/core/src/session.cpp \
    src/core/src/storage.cpp \
    src/core/src/types.cpp \
    src/integrations/cpp/src/remote_access.cpp \
    src/runtime/src/access_instance.cpp \
    src/runtime/src/automatic/application_surface_model.cpp \
    src/runtime/src/automatic/automatic_access_controller.cpp \
    src/runtime/src/automatic/composite_target.cpp \
    src/runtime/src/automatic/composite_target_routing.cpp \
    src/runtime/src/automatic/interactive_composite_target.cpp \
    src/runtime/src/detail/component_factories.cpp \
    src/runtime/src/detail/composition_support.cpp \
    src/runtime/src/detail/host_paths.cpp \
    src/runtime/src/detail/listener_binding.cpp \
    src/runtime/src/detail/qt_window_system_input.cpp \
    src/runtime/src/detail/runtime_diagnostics.cpp \
    src/runtime/src/detail/runtime_notifications.cpp \
    src/runtime/src/detail/security_descriptor.cpp \
    src/runtime/src/detail/watermark_compositor.cpp \
    src/runtime/src/detail/watermark_frame_decorator.cpp \
    src/runtime/src/detail/watermark_policy.cpp \
    src/runtime/src/detail/watermark_store.cpp \
    src/runtime/src/transport/rfb_transport.cpp \
    src/runtime/src/widgets/widget_surface_scope.cpp \
    src/runtime/src/widgets/widget_target.cpp

# Optional VNC Authentication, mirroring the CMake option and its OpenSSL
# Crypto dependency. Default OFF preserves the insecure default configuration.
HYREMOTE_WITH_TRANSPORT_SECURITY = $$(HYREMOTE_WITH_TRANSPORT_SECURITY)
equals(HYREMOTE_WITH_TRANSPORT_SECURITY, 1) {
    SOURCES += src/runtime/src/transport/vnc_auth.cpp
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
