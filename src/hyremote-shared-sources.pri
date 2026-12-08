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

HYREMOTE_RUNTIME_SOURCES += src/runtime/src/access_instance.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/component_factories.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/runtime_notifications.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/runtime_diagnostics.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/security_descriptor.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/host_paths.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/watermark_policy.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/watermark_store.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/composition_support.cpp
HYREMOTE_RUNTIME_SOURCES += src/runtime/src/detail/listener_binding.cpp

HYREMOTE_RFB_SOURCES += src/runtime/src/transport/hyrfbtransport.cpp

HYREMOTE_SECURITY_SOURCES += src/runtime/src/transport/hyvncauth.cpp

HYREMOTE_WIDGETS_SOURCES += src/runtime/src/widgets/widget_target.cpp
HYREMOTE_WIDGETS_SOURCES += src/runtime/src/widgets/widget_surface_scope.cpp

HYREMOTE_INPUT_SOURCES += src/runtime/src/detail/qt_window_system_input.cpp

HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/application_surface_model.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/composite_target.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/composite_target_routing.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/interactive_composite_target.cpp
HYREMOTE_AUTOMATIC_SOURCES += src/runtime/src/automatic/automatic_access_controller.cpp

HYREMOTE_WATERMARK_SOURCES += src/runtime/src/detail/watermark_compositor.cpp
HYREMOTE_WATERMARK_SOURCES += src/runtime/src/detail/watermark_frame_decorator.cpp

HYREMOTE_CPP_SOURCES += src/integrations/cpp/src/remote_access.cpp
