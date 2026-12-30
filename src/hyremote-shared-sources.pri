# Shared production translation units, relative to the repository root.
# One declarative assignment per line; both qmake and CMake consume this list.
# Keep capability groups separate so CMake retains its existing conditions.

HYREMOTE_CORE_SOURCES += src/core/src/hycapabilities.cpp
HYREMOTE_CORE_SOURCES += src/core/src/detail/hymailbox.cpp
HYREMOTE_CORE_SOURCES += src/core/src/hyframe.cpp
HYREMOTE_CORE_SOURCES += src/core/src/hyinput.cpp
HYREMOTE_CORE_SOURCES += src/core/src/hysession.cpp
HYREMOTE_CORE_SOURCES += src/core/src/hystorage.cpp
HYREMOTE_CORE_SOURCES += src/core/src/hytypes.cpp

HYREMOTE_RUNTIME_SOURCES += src/runtime/src/hyaccessinstance.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hycomponentfactories.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hyruntimenotifications.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hyruntimediagnostics.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hysecuritydescriptor.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hymanagedcredentialstore.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hyhostpaths.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hywatermarkpolicy.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hywatermarkstore.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hycompositionsupport.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/hylistenerbinding.cpp

HYREMOTE_RFB_SOURCES += src/runtime/src/transport/hyrfbtransport.cpp

HYREMOTE_SECURITY_SOURCES += src/runtime/src/transport/hyvncauth.cpp

HYREMOTE_WIDGETS_SOURCES += src/runtime/src/widgets/hywidgettarget.cpp
HYREMOTE_WIDGETS_SOURCES += src/runtime/src/widgets/hywidgetsurfacescope.cpp

HYREMOTE_INPUT_SOURCES += src/runtime/src/detail/hyqtwindowsysteminput.cpp

HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/hyapplicationsurfacemodel.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/hycompositetarget.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/hycompositetargetrouting.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/hyinteractivecompositetarget.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/hyautomaticaccesscontroller.cpp

HYREMOTE_WATERMARK_SOURCES += src/runtime/src/detail/hywatermarkcompositor.cpp
HYREMOTE_WATERMARK_SOURCES += src/runtime/src/detail/hywatermarkframedecorator.cpp

HYREMOTE_CPP_SOURCES += src/integrations/cpp/src/hyremoteaccess.cpp
