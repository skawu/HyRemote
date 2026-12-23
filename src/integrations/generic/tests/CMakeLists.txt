if(TARGET Qt6::Widgets)
    add_executable(hyremote-generic-plugin-smoke
        hygenericpluginsmoke.cpp
    )
    target_compile_features(hyremote-generic-plugin-smoke PRIVATE cxx_std_17)
    target_link_libraries(hyremote-generic-plugin-smoke
        PRIVATE
            Qt6::Core
            Qt6::Gui
            Qt6::Network
            Qt6::Widgets
    )
    add_dependencies(hyremote-generic-plugin-smoke hyremote-generic-plugin)

    # #405: keep one Generic integration smoke and strengthen its responsibility. The plugin is still loaded by
    # Qt's public generic-plugin mechanism and keeps the native platform selected, but now the same smoke also proves
    # that a production RFB PointerEvent reaches a normal Qt Widgets target when remote input is explicitly enabled.
    add_test(NAME hyremote-generic-plugin-smoke COMMAND hyremote-generic-plugin-smoke)
    set_tests_properties(hyremote-generic-plugin-smoke PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_GENERIC_PLUGINS=hyremote:port=5992\;input=true;QT_PLUGIN_PATH=${PROJECT_BINARY_DIR}/plugins"
        TIMEOUT 10
    )
endif()

# #174: the Generic Plugin launch-syntax mapping, on its own so it neither needs Qt's plugin loader nor a real
# adapter. It compiles the parser directly, the way the QPA frontend's config test does.
add_executable(hyremote-generic-config-test
    hygenericconfigtest.cpp
    ../hygenericconfig.cpp
    # #589: position tokens are validated by the one shared watermark policy helper.
    ${PROJECT_SOURCE_DIR}/src/runtime/src/detail/hywatermarkpolicy.cpp
)
target_compile_features(hyremote-generic-config-test PRIVATE cxx_std_17)
target_include_directories(hyremote-generic-config-test PRIVATE ${CMAKE_SOURCE_DIR}/src/runtime/src)
target_link_libraries(hyremote-generic-config-test PRIVATE Qt6::Core Qt6::Network)
add_test(NAME hyremote-generic-config-test COMMAND hyremote-generic-config-test)
set_tests_properties(hyremote-generic-config-test PROPERTIES TIMEOUT 15)

include("${PROJECT_SOURCE_DIR}/tests/semantic_ctest_labels.cmake")
hyremote_label_test_family("integration;generic;fast"
    hyremote-generic-plugin-smoke
)
hyremote_label_test_family("contract;generic;fast"
    hyremote-generic-config-test
)
