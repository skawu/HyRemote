add_executable(hyremote-qpa-proxy-smoke
    hyqpaproxysmoke.cpp
)

set_target_properties(hyremote-qpa-proxy-smoke PROPERTIES AUTOMOC ON)
target_compile_features(hyremote-qpa-proxy-smoke PRIVATE cxx_std_17)
target_link_libraries(hyremote-qpa-proxy-smoke PRIVATE Qt6::Core Qt6::Gui)
add_dependencies(hyremote-qpa-proxy-smoke hyremote-qpa-platform)


# Native-semantics qualification remains mandatory for the exact Qt private-ABI QPA payload.
add_executable(hyremote-qpa-native-semantics
    hyqpanativesemantics.cpp
)
set_target_properties(hyremote-qpa-native-semantics PROPERTIES AUTOMOC ON)
target_compile_features(hyremote-qpa-native-semantics PRIVATE cxx_std_17)
target_link_libraries(hyremote-qpa-native-semantics PRIVATE Qt6::Core Qt6::Gui Qt6::GuiPrivate)
add_dependencies(hyremote-qpa-native-semantics hyremote-qpa-platform)


# QPA owns only launch/configuration vocabulary. Application-surface composition is tested by
# src/runtime/tests and must not be rebuilt through QPA-owned predecessor sources.
add_executable(hyremote-qpa-remote-config-test
    hyqparemoteconfigtest.cpp
    ../hyqpaconfig.cpp
    # #589: position tokens are validated by the one shared watermark policy helper.
    ${PROJECT_SOURCE_DIR}/src/runtime/src/detail/hywatermarkpolicy.cpp
)
target_compile_features(hyremote-qpa-remote-config-test PRIVATE cxx_std_17)
# #589: the launch vocabulary parser validates watermark position tokens with the one shared policy helper, so the
# test compiles the same header the plugin does.
target_include_directories(hyremote-qpa-remote-config-test PRIVATE
    ..
    ${_hyremote_root_dir}/src/runtime/src
)
target_link_libraries(hyremote-qpa-remote-config-test PRIVATE Qt6::Core Qt6::Network)

if(TARGET Qt6::Widgets)
    # E4 is deliberately an ordinary Qt application. Compile its real source in the QPA build graph
    # with Qt Widgets only; do not add HyRemote targets here. The platform plugin remains a launch /
    # deployment concern rather than an application-source dependency.
    add_executable(hyremote-qpa-existing-app-build-check
        ${_hyremote_root_dir}/examples/learning/05-qpa/main.cpp
    )
    target_compile_features(hyremote-qpa-existing-app-build-check PRIVATE cxx_std_17)
    target_link_libraries(hyremote-qpa-existing-app-build-check PRIVATE Qt6::Widgets)

    add_executable(hyremote-qpa-auto-remoteaccess-smoke
        hyqpaautoremoteaccesssmoke.cpp
    )
    target_compile_features(hyremote-qpa-auto-remoteaccess-smoke PRIVATE cxx_std_17)
    target_link_libraries(hyremote-qpa-auto-remoteaccess-smoke
        PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Widgets
    )
    add_dependencies(hyremote-qpa-auto-remoteaccess-smoke hyremote-qpa-platform)


    add_executable(hyremote-qpa-remote-failure-native-survival-smoke
        hyqparemotefailurenativesurvivalsmoke.cpp
    )
    target_compile_features(hyremote-qpa-remote-failure-native-survival-smoke PRIVATE cxx_std_17)
    target_link_libraries(hyremote-qpa-remote-failure-native-survival-smoke
        PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets
    )
    if(WIN32)
        target_link_libraries(hyremote-qpa-remote-failure-native-survival-smoke PRIVATE ws2_32)
    endif()
    add_dependencies(hyremote-qpa-remote-failure-native-survival-smoke hyremote-qpa-platform)


    add_executable(hyremote-qpa-multi-surface-connection-smoke
        hyqpamultisurfaceconnectionsmoke.cpp
    )
    target_compile_features(hyremote-qpa-multi-surface-connection-smoke PRIVATE cxx_std_17)
    target_link_libraries(hyremote-qpa-multi-surface-connection-smoke
        PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Widgets
    )
    add_dependencies(hyremote-qpa-multi-surface-connection-smoke hyremote-qpa-platform)


    add_executable(hyremote-qpa-widget-popup-connection-smoke
        hyqpawidgetpopupconnectionsmoke.cpp
    )
    target_compile_features(hyremote-qpa-widget-popup-connection-smoke PRIVATE cxx_std_17)
    target_link_libraries(hyremote-qpa-widget-popup-connection-smoke
        PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Widgets
    )
    add_dependencies(hyremote-qpa-widget-popup-connection-smoke hyremote-qpa-platform)


    # Production capture classification for QWidget + QOpenGLWidget through the real sidecar path.
    if(NOT HYREMOTE_QPA_QUALIFY_6121 AND NOT HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
        find_package(Qt6 6.8.3 EXACT QUIET COMPONENTS OpenGLWidgets)
    endif()
    if(TARGET Qt6::OpenGLWidgets AND NOT HYREMOTE_QPA_QUALIFY_6121 AND NOT HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
        add_executable(hyremote-qpa-widget-opengl-capture-smoke
            hyqpawidgetopenglcapturesmoke.cpp
        )
        target_compile_features(hyremote-qpa-widget-opengl-capture-smoke PRIVATE cxx_std_17)
        target_link_libraries(hyremote-qpa-widget-opengl-capture-smoke
            PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Widgets Qt6::OpenGLWidgets
        )
        add_dependencies(hyremote-qpa-widget-opengl-capture-smoke hyremote-qpa-platform)

    endif()
endif()

if(TARGET Qt6::Quick AND NOT HYREMOTE_QPA_QUALIFY_6121 AND NOT HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
    add_executable(hyremote-qpa-quick-multi-window-connection-smoke
        hyqpaquickmultiwindowconnectionsmoke.cpp
    )
    target_compile_features(hyremote-qpa-quick-multi-window-connection-smoke PRIVATE cxx_std_17)
    target_link_libraries(hyremote-qpa-quick-multi-window-connection-smoke
        PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Quick
    )
    add_dependencies(hyremote-qpa-quick-multi-window-connection-smoke hyremote-qpa-platform)

endif()

# Preserve each smoke executable, private plugin and environment contract, while
# eliminating two redundant CTest/CMake grouping processes. The separate Quick
# multi-window test is startup-sensitive and must NOT be merged.
set(_hyremote_qpa_group all)
if(HYREMOTE_QPA_QUALIFY_6121)
    set(_hyremote_qpa_group a0)
elseif(HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
    set(_hyremote_qpa_group a1)
endif()
set(_hyremote_qpa_runtime_args
    "-DQT_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins"
    "-DGROUP=${_hyremote_qpa_group}"
    "-DPROXY_EXE=$<TARGET_FILE:hyremote-qpa-proxy-smoke>"
    "-DNATIVE_EXE=$<TARGET_FILE:hyremote-qpa-native-semantics>"
    "-DREMOTE_CONFIG_EXE=$<TARGET_FILE:hyremote-qpa-remote-config-test>"
)
if(TARGET hyremote-qpa-widget-opengl-capture-smoke)
    list(APPEND _hyremote_qpa_runtime_args
        "-DOPENGL_EXE=$<TARGET_FILE:hyremote-qpa-widget-opengl-capture-smoke>")
endif()
if(TARGET hyremote-qpa-multi-surface-connection-smoke)
    list(APPEND _hyremote_qpa_runtime_args
        "-DMULTI_EXE=$<TARGET_FILE:hyremote-qpa-multi-surface-connection-smoke>")
endif()
if(TARGET hyremote-qpa-widget-popup-connection-smoke)
    list(APPEND _hyremote_qpa_runtime_args
        "-DPOPUP_EXE=$<TARGET_FILE:hyremote-qpa-widget-popup-connection-smoke>")
endif()
if(TARGET hyremote-qpa-auto-remoteaccess-smoke)
    list(APPEND _hyremote_qpa_runtime_args
        "-DAUTO_EXE=$<TARGET_FILE:hyremote-qpa-auto-remoteaccess-smoke>")
endif()
if(TARGET hyremote-qpa-remote-failure-native-survival-smoke)
    list(APPEND _hyremote_qpa_runtime_args
        "-DFAILURE_EXE=$<TARGET_FILE:hyremote-qpa-remote-failure-native-survival-smoke>")
endif()
add_test(NAME hyremote-qpa-runtime
    COMMAND "${CMAKE_COMMAND}" ${_hyremote_qpa_runtime_args}
        -P "${CMAKE_CURRENT_SOURCE_DIR}/run_qpa_runtime.cmake")
set_tests_properties(hyremote-qpa-runtime PROPERTIES
    TIMEOUT 300
    RESOURCE_LOCK hyremote-qpa-runtime)

if(TARGET hyremote-qpa-quick-multi-window-connection-smoke)
    add_test(NAME hyremote-qpa-quick-multi-window-connection-smoke
        COMMAND hyremote-qpa-quick-multi-window-connection-smoke)
    set_tests_properties(hyremote-qpa-quick-multi-window-connection-smoke PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=hyremote:hyremote-port=5995;QT_PLUGIN_PATH=${CMAKE_BINARY_DIR}/plugins;QT_QUICK_BACKEND=software"
        TIMEOUT 30
        RESOURCE_LOCK hyremote-qpa-runtime)
endif()

include("${PROJECT_SOURCE_DIR}/tests/semantic_ctest_labels.cmake")
hyremote_label_test_family("integration;qpa;fast"
    hyremote-qpa-runtime
    hyremote-qpa-quick-multi-window-connection-smoke
)
hyremote_label_test_family("contract;qpa;fast"
    hyremote-qpa-runtime
)

# The parent QPA directory registers the T4 deployment matrix after this subdirectory returns.
cmake_language(DEFER DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/.." CALL hyremote_apply_qpa_deploy_semantic_test_labels)
