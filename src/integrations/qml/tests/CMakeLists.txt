add_executable(hyremote-qml-module-test
    hytestqmlmodule.cpp
)

target_link_libraries(hyremote-qml-module-test
    PRIVATE
        Qt6::Core
        Qt6::Qml
)

if(HYREMOTE_BUILD_CPP_API)
    target_link_libraries(hyremote-qml-module-test PRIVATE HyRemote::RemoteAccess)
    target_compile_definitions(hyremote-qml-module-test PRIVATE HYREMOTE_TEST_CPP_DIAGNOSTIC_PARITY=1)
endif()

target_compile_definitions(hyremote-qml-module-test
    PRIVATE
        HYREMOTE_QML_IMPORT_PATH="${CMAKE_BINARY_DIR}/qml"
)

add_dependencies(hyremote-qml-module-test hyremote-qml hyremote-qmlplugin)

# Keep the repository's CMake 3.21 contract: ENVIRONMENT_MODIFICATION was added after that
# baseline, so launch the test through a tiny CMake script that explicitly prepends the generated
# QML module runtime directory to the platform loader path.
add_test(
    NAME hyremote-qml-module-test
    COMMAND ${CMAKE_COMMAND}
        -DTEST_EXE=$<TARGET_FILE:hyremote-qml-module-test>
        -DMODULE_RUNTIME_DIR=$<TARGET_FILE_DIR:hyremote-qml>
        -DADDITIONAL_RUNTIME_DIR=$<TARGET_FILE_DIR:HyRemote::RemoteAccess>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_qml_module_test.cmake
)

# #259: the declarative frontend must be driven by the shared runtime's typed notifications, on this
# object's thread, with the same one shared runtime underneath. Linking HyRemote::RemoteAccess is what
# lets this test install the runtime's private test factories - the same seam the C++ facade tests use -
# so an event can be injected instead of waited for.
add_executable(hyremote-qml-notifications-test
    hytestqmlnotifications.cpp
)

target_compile_features(hyremote-qml-notifications-test PRIVATE cxx_std_17)

# HyRemote::Core is a test-only dependency here, exactly as in the runtime and facade test targets: the
# private factory header is written against the Core contracts. The QML payload itself still links only
# Qt and HyRemote::RemoteAccess.
target_link_libraries(hyremote-qml-notifications-test
    PRIVATE
        Qt6::Core
        Qt6::Qml
        HyRemote::Core
        HyRemote::RemoteAccess
)

target_compile_definitions(hyremote-qml-notifications-test
    PRIVATE
        HYREMOTE_QML_IMPORT_PATH="${CMAKE_BINARY_DIR}/qml"
)

add_dependencies(hyremote-qml-notifications-test hyremote-qml hyremote-qmlplugin)

add_test(
    NAME hyremote-qml-notifications-test
    COMMAND ${CMAKE_COMMAND}
        -DTEST_EXE=$<TARGET_FILE:hyremote-qml-notifications-test>
        -DMODULE_RUNTIME_DIR=$<TARGET_FILE_DIR:hyremote-qml>
        -DADDITIONAL_RUNTIME_DIR=$<TARGET_FILE_DIR:HyRemote::RemoteAccess>
        -P ${CMAKE_CURRENT_SOURCE_DIR}/run_qml_module_test.cmake
)
set_tests_properties(hyremote-qml-notifications-test PROPERTIES TIMEOUT 60)
# The authenticated anonymous-membership qualification uses the real socket
# transport and both public frontends in one existing targeted test.
if(HYREMOTE_WITH_VNC AND HYREMOTE_TRANSPORT_SECURITY_AVAILABLE AND HYREMOTE_BUILD_CPP_API)
    target_sources(hyremote-qml-notifications-test PRIVATE ../../../runtime/src/transport/hyvncauth.cpp)
    target_link_libraries(hyremote-qml-notifications-test PRIVATE Qt6::Network OpenSSL::Crypto)
    target_compile_definitions(hyremote-qml-notifications-test PRIVATE HYREMOTE_TEST_REAL_CLIENT_SESSIONS=1)
endif()


# The public SDK owns one deployment helper. These configure-only fixtures use deterministic Qt
# command doubles to prove that ordinary applications select qt_generate_deploy_app_script() while
# declarative applications select qt_generate_deploy_qml_app_script() exclusively.
add_test(
    NAME hyremote-qml-deploy-helper-non-qml
    COMMAND ${CMAKE_COMMAND}
        -S ${CMAKE_CURRENT_SOURCE_DIR}/deploy_helper_fixture
        -B ${CMAKE_CURRENT_BINARY_DIR}/deploy-helper-non-qml
        -DHYREMOTE_SOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DTEST_QML=OFF
)

add_test(
    NAME hyremote-qml-deploy-helper-qml
    COMMAND ${CMAKE_COMMAND}
        -S ${CMAKE_CURRENT_SOURCE_DIR}/deploy_helper_fixture
        -B ${CMAKE_CURRENT_BINARY_DIR}/deploy-helper-qml
        -DHYREMOTE_SOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DTEST_QML=ON
)

include("${PROJECT_SOURCE_DIR}/tests/semantic_ctest_labels.cmake")
hyremote_label_test_family("integration;qml;fast"
    hyremote-qml-module-test
    hyremote-qml-notifications-test
)
hyremote_label_test_family("contract;qml;installed"
    hyremote-qml-deploy-helper-non-qml
    hyremote-qml-deploy-helper-qml
)

# Real public QML + Qt Widgets + standard RFB loopback: no injected capture or transport.
if(HYREMOTE_REMOTEACCESS_WITH_WIDGETS AND HYREMOTE_WITH_VNC AND HYREMOTE_WATERMARK_RENDERING_AVAILABLE)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Network)
    add_executable(hyremote-qml-resolved-watermark-test hytestqmlresolvedwatermark.cpp)
    target_link_libraries(hyremote-qml-resolved-watermark-test PRIVATE Qt6::Core Qt6::Qml Qt6::Widgets Qt6::Network)
    target_compile_definitions(hyremote-qml-resolved-watermark-test PRIVATE HYREMOTE_QML_IMPORT_PATH="${CMAKE_BINARY_DIR}/qml")
    add_dependencies(hyremote-qml-resolved-watermark-test hyremote-qml hyremote-qmlplugin)
    add_test(NAME hyremote-qml-resolved-watermark-test
        COMMAND ${CMAKE_COMMAND}
            -DTEST_EXE=$<TARGET_FILE:hyremote-qml-resolved-watermark-test>
            -DMODULE_RUNTIME_DIR=$<TARGET_FILE_DIR:hyremote-qml>
            -DADDITIONAL_RUNTIME_DIR=$<TARGET_FILE_DIR:HyRemote::RemoteAccess>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_qml_module_test.cmake)
    set_tests_properties(hyremote-qml-resolved-watermark-test PROPERTIES TIMEOUT 60)
    hyremote_label_test_family("integration;qml;wire" hyremote-qml-resolved-watermark-test)
    add_executable(hyremote-qml-named-instance-scope-test hytestqmlnamedinstancescope.cpp)
    target_link_libraries(hyremote-qml-named-instance-scope-test PRIVATE Qt6::Core Qt6::Qml Qt6::Widgets Qt6::Network)
    target_compile_definitions(hyremote-qml-named-instance-scope-test PRIVATE HYREMOTE_QML_IMPORT_PATH="${CMAKE_BINARY_DIR}/qml")
    add_dependencies(hyremote-qml-named-instance-scope-test hyremote-qml hyremote-qmlplugin)
    add_test(NAME hyremote-qml-named-instance-scope-test
        COMMAND ${CMAKE_COMMAND}
            -DTEST_EXE=$<TARGET_FILE:hyremote-qml-named-instance-scope-test>
            -DMODULE_RUNTIME_DIR=$<TARGET_FILE_DIR:hyremote-qml>
            -DADDITIONAL_RUNTIME_DIR=$<TARGET_FILE_DIR:HyRemote::RemoteAccess>
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_qml_module_test.cmake)
    set_tests_properties(hyremote-qml-named-instance-scope-test PROPERTIES TIMEOUT 60)
    hyremote_label_test_family("integration;qml;wire" hyremote-qml-named-instance-scope-test)
endif()
