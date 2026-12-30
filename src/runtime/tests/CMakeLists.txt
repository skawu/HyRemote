# The #174 listener binding contract: mode inference, the four interface resolutions and the locality rule, decided
# from an injected interface snapshot so none of it depends on the host or on timing.
add_executable(hyremote-runtime-listener-binding-test
    hytestlistenerbinding.cpp
)
target_compile_features(hyremote-runtime-listener-binding-test PRIVATE cxx_std_17)
target_include_directories(hyremote-runtime-listener-binding-test PRIVATE ../src)
target_link_libraries(hyremote-runtime-listener-binding-test PRIVATE Qt6::Core HyRemote::RemoteAccess)
add_test(NAME hyremote-runtime-listener-binding-test
         COMMAND hyremote-runtime-listener-binding-test)
set_tests_properties(hyremote-runtime-listener-binding-test PROPERTIES TIMEOUT 15)

if(WIN32 AND HYREMOTE_BUILD_CPP_API AND HYREMOTE_WITH_VNC
   AND HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO
   AND Qt6Core_VERSION VERSION_EQUAL 6.8.3
   AND TARGET Qt6::Quick)
    target_sources(hyremote-remoteaccess PRIVATE hydlllifecyclebridge.cpp)
    add_executable(hyremote-runtime-dll-lifecycle-test hytestdlllifecycle.cpp)
    target_compile_features(hyremote-runtime-dll-lifecycle-test PRIVATE cxx_std_17)
    target_link_libraries(hyremote-runtime-dll-lifecycle-test PRIVATE
        Qt6::Quick Qt6::Network)
    add_dependencies(hyremote-runtime-dll-lifecycle-test hyremote-remoteaccess)
    add_test(NAME hyremote-runtime-dll-lifecycle-test
             COMMAND hyremote-runtime-dll-lifecycle-test $<TARGET_FILE:hyremote-remoteaccess>)
    set_tests_properties(hyremote-runtime-dll-lifecycle-test PROPERTIES
        TIMEOUT 45
        PASS_REGULAR_EXPRESSION "SDK_DLL_TWO_CYCLES=PASS"
        ENVIRONMENT "QSG_RHI_BACKEND=opengl;QSG_RENDER_LOOP=threaded"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    if(HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING)
        add_test(NAME hyremote-runtime-dll-d3d11-lifecycle-test
                 COMMAND hyremote-runtime-dll-lifecycle-test $<TARGET_FILE:hyremote-remoteaccess>)
        set_tests_properties(hyremote-runtime-dll-d3d11-lifecycle-test PROPERTIES
            TIMEOUT 45
            PASS_REGULAR_EXPRESSION "SDK_DLL_TWO_CYCLES=PASS"
            ENVIRONMENT "QSG_RHI_BACKEND=d3d11;QSG_RENDER_LOOP=threaded"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
    endif()
endif()

# Application-level automatic access controller tests plus the private notification seam. These were
# only ever reachable because the whole tests directory used to be entered behind
# HYREMOTE_AUTOMATIC_RUNTIME_AVAILABLE, so they keep that same effective guard here: freeing the
# Runtime-owned regressions below must not silently change what the runtime-only and frontend-less
# configurations register.
if(HYREMOTE_AUTOMATIC_RUNTIME_AVAILABLE)
    add_executable(hyremote-runtime-automatic-surface-model-test
        hyautomaticapplicationsurfacemodeltest.cpp
        ../src/automatic/hyapplicationsurfacemodel.cpp
    )
    target_compile_features(hyremote-runtime-automatic-surface-model-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-runtime-automatic-surface-model-test PRIVATE ../src)
    target_link_libraries(hyremote-runtime-automatic-surface-model-test PRIVATE Qt6::Core)
    add_test(NAME hyremote-runtime-automatic-surface-model-test
             COMMAND hyremote-runtime-automatic-surface-model-test)
    set_tests_properties(hyremote-runtime-automatic-surface-model-test PROPERTIES TIMEOUT 15)

    add_executable(hyremote-runtime-automatic-composite-capture-test
        hyautomaticcompositecapturetest.cpp
        ../src/automatic/hyapplicationsurfacemodel.cpp
        ../src/automatic/hycompositetarget.cpp
    )
    target_compile_features(hyremote-runtime-automatic-composite-capture-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-runtime-automatic-composite-capture-test PRIVATE ../src)
    target_link_libraries(hyremote-runtime-automatic-composite-capture-test
        PRIVATE Qt6::Core Qt6::Gui HyRemote::Core HyRemote::RemoteAccess
    )
    add_test(NAME hyremote-runtime-automatic-composite-capture-test
             COMMAND hyremote-runtime-automatic-composite-capture-test)
    set_tests_properties(hyremote-runtime-automatic-composite-capture-test PROPERTIES TIMEOUT 15)

    add_executable(hyremote-runtime-automatic-composite-input-test
        hyautomaticcompositeinputtest.cpp
        ../src/automatic/hyapplicationsurfacemodel.cpp
        ../src/automatic/hycompositetarget.cpp
        ../src/automatic/hycompositetargetrouting.cpp
        ../src/automatic/hyinteractivecompositetarget.cpp
    )
    target_compile_features(hyremote-runtime-automatic-composite-input-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-runtime-automatic-composite-input-test PRIVATE ../src)
    target_link_libraries(hyremote-runtime-automatic-composite-input-test
        PRIVATE Qt6::Core Qt6::Gui HyRemote::Core HyRemote::RemoteAccess
    )
    add_test(NAME hyremote-runtime-automatic-composite-input-test
             COMMAND hyremote-runtime-automatic-composite-input-test)
    set_tests_properties(hyremote-runtime-automatic-composite-input-test PROPERTIES TIMEOUT 15)

    # #259: the private typed notification seam of the shared runtime. It drives real event boundaries
    # through the private test factories, so a notification is proven by the event that produced it rather
    # than by a timer or a wall-clock wait.
    add_executable(hyremote-runtime-notifications-test
        hyaccessinstancenotificationstest.cpp
        ../src/detail/hyruntimenotifications.cpp
    )
    target_compile_features(hyremote-runtime-notifications-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-runtime-notifications-test PRIVATE ../src)
    target_link_libraries(hyremote-runtime-notifications-test
        PRIVATE Qt6::Core HyRemote::Core HyRemote::RemoteAccess
    )
    add_test(NAME hyremote-runtime-notifications-test
             COMMAND hyremote-runtime-notifications-test)
    set_tests_properties(hyremote-runtime-notifications-test PROPERTIES TIMEOUT 60)
endif()

# Runtime-owned regressions. These exercise Shared Runtime internals through the C++ test-exports the
# runtime target already exposes to the build tree, so they register whenever tests are enabled -
# not only when the C++ frontend or the application-level automatic controller is built.
add_executable(hyremote-host-paths-test
    hytesthostpaths.cpp
    ../src/detail/hyhostpaths.cpp
)
target_link_libraries(hyremote-host-paths-test
    PRIVATE
        hyremote-remoteaccess
        Qt6::Core
        Qt6::Network
)
add_test(NAME hyremote-host-paths-test COMMAND hyremote-host-paths-test)
set_tests_properties(hyremote-host-paths-test PROPERTIES TIMEOUT 60)

# #589 W1: the shared static text watermark policy. Product defaults, bounded validation and the rule that an
# explicitly enabled watermark is refused rather than silently dropped are all Runtime contracts, so they are
# tested without a capture adapter or a viewer.
add_executable(hyremote-watermark-policy-test
    hytestwatermarkpolicy.cpp
)
target_compile_features(hyremote-watermark-policy-test PRIVATE cxx_std_17)
target_link_libraries(hyremote-watermark-policy-test
    PRIVATE
        hyremote-remoteaccess
        Qt6::Core
        Qt6::Network
)
target_include_directories(hyremote-watermark-policy-test PRIVATE ../src)
# The Core/Shared Runtime policy test registers for every supported frontend set, including
# Generic/QPA-only builds. Its optional public-C++ facade default-parity assertion is meaningful
# only when that facade is enabled. Never force the C++ frontend into such builds merely to
# resolve a test-only include: #761 identified this as a real scoped-CI build break.
if(HYREMOTE_BUILD_CPP_API)
    target_include_directories(hyremote-watermark-policy-test
        PRIVATE "${PROJECT_SOURCE_DIR}/src/integrations/cpp/include")
    target_compile_definitions(hyremote-watermark-policy-test
        PRIVATE HYREMOTE_TEST_CPP_SURFACE_AVAILABLE=1)
endif()
# The test states the capability contract of the build it runs in, so it must see the same macro as the runtime.
target_compile_definitions(hyremote-watermark-policy-test PRIVATE
    HYREMOTE_HAS_WATERMARK_RENDERING=${HYREMOTE_WATERMARK_RENDERING_AVAILABLE}
)
add_test(NAME hyremote-watermark-policy-test COMMAND hyremote-watermark-policy-test)
set_tests_properties(hyremote-watermark-policy-test PROPERTIES TIMEOUT 15)

# #589 W2: pixel-level compositor acceptance. It needs Qt Gui for text rendering, so it registers only where the
# Gui module exists; the runtime-only configuration without any capture adapter simply has no compositor to test.
if(TARGET Qt6::Gui)
    add_executable(hyremote-watermark-compositor-test
        hytestwatermarkcompositor.cpp
        ../src/detail/hywatermarkcompositor.cpp
        ../src/detail/hywatermarkpolicy.cpp
    )
    target_compile_features(hyremote-watermark-compositor-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-watermark-compositor-test PRIVATE ../src)
    target_link_libraries(hyremote-watermark-compositor-test
        PRIVATE
            Qt6::Core
            Qt6::Gui
    )
    # Deliberately not registered with QT_QPA_PLATFORM=offscreen: the compositor's whole acceptance is rendered
    # pixels, and the offscreen platform plugin ships no usable font database on Windows (Qt 5 lane), which would
    # turn "no glyphs" into a fake compositor failure. The test itself fails loudly when no font is available.
    add_test(NAME hyremote-watermark-compositor-test COMMAND hyremote-watermark-compositor-test)
    set_tests_properties(hyremote-watermark-compositor-test PROPERTIES TIMEOUT 60)

    # #589 W2b: the transport-facing decorator. It pins the frame identity the damage bookkeeping depends on and the
    # rule that the captured buffer is never modified.
    add_executable(hyremote-watermark-frame-decorator-test
        hytestwatermarkframedecorator.cpp
        ../src/detail/hywatermarkframedecorator.cpp
        ../src/detail/hywatermarkcompositor.cpp
    )
    target_compile_features(hyremote-watermark-frame-decorator-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-watermark-frame-decorator-test PRIVATE ../src)
    target_link_libraries(hyremote-watermark-frame-decorator-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
    )
    add_test(NAME hyremote-watermark-frame-decorator-test COMMAND hyremote-watermark-frame-decorator-test)
    set_tests_properties(hyremote-watermark-frame-decorator-test PROPERTIES TIMEOUT 60)
endif()

add_executable(hyremote-security-descriptor-test
    hytestsecuritydescriptor.cpp
    ../src/detail/hysecuritydescriptor.cpp
    ../src/detail/hymanagedcredentialstore.cpp
)
target_link_libraries(hyremote-security-descriptor-test
    PRIVATE
        hyremote-remoteaccess
        Qt6::Core
        Qt6::Network
)
target_include_directories(hyremote-security-descriptor-test
    PRIVATE
        ../src
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_definitions(hyremote-security-descriptor-test PRIVATE HYREMOTE_MANAGED_V2_PRIVATE_TEST)
    target_link_options(hyremote-security-descriptor-test PRIVATE -Wl,--wrap=renameat -Wl,--wrap=fsync -Wl,--wrap=write)
endif()
add_test(NAME hyremote-security-descriptor-test COMMAND hyremote-security-descriptor-test)
set_tests_properties(hyremote-security-descriptor-test PROPERTIES TIMEOUT 15)

add_executable(hyremote-target-component-provider-test
    hytesttargetcomponentprovider.cpp
)
target_link_libraries(hyremote-target-component-provider-test
    PRIVATE
        hyremote-remoteaccess
        HyRemote::Core
        Qt6::Core
)
target_include_directories(hyremote-target-component-provider-test
    PRIVATE
        ../src
)
add_test(NAME hyremote-target-component-provider-test COMMAND hyremote-target-component-provider-test)

add_executable(hyremote-input-mailbox-admission-test
    hytestinputmailboxadmission.cpp
)
target_link_libraries(hyremote-input-mailbox-admission-test
    PRIVATE
        hyremote-remoteaccess
        HyRemote::Core
        Qt6::Core
)
target_include_directories(hyremote-input-mailbox-admission-test
    PRIVATE
        ../src
)
add_test(NAME hyremote-input-mailbox-admission-test COMMAND hyremote-input-mailbox-admission-test)
set_tests_properties(hyremote-input-mailbox-admission-test PROPERTIES TIMEOUT 15)

if(HYREMOTE_WITH_VNC)
    # Deterministic transport-level regression for simultaneous viewers sharing one Qt target.
    add_executable(hyremote-rfb-multi-client-input-test
        hytestrfbmulticlientinput.cpp
    )
    target_link_libraries(hyremote-rfb-multi-client-input-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Network
    )
    target_include_directories(hyremote-rfb-multi-client-input-test
        PRIVATE
            ../src
    )
    add_test(NAME hyremote-rfb-multi-client-input-test COMMAND hyremote-rfb-multi-client-input-test)
    set_tests_properties(hyremote-rfb-multi-client-input-test PROPERTIES TIMEOUT 15)

    # TG-013/TG-014: drive the production RFB socket parser with fragmented input and bounded
    # malformed/oversized messages. This deliberately reuses the real transport instead of adding
    # a parser-only seam merely for tests.
    add_executable(hyremote-rfb-wire-robustness-test
        hytestrfbwirerobustness.cpp
    )
    target_link_libraries(hyremote-rfb-wire-robustness-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Network
    )
    target_include_directories(hyremote-rfb-wire-robustness-test
        PRIVATE
            ../src
    )
    add_test(NAME hyremote-rfb-wire-robustness-test COMMAND hyremote-rfb-wire-robustness-test)
    set_tests_properties(hyremote-rfb-wire-robustness-test PROPERTIES TIMEOUT 60)
    if(HYREMOTE_REMOTEACCESS_WITH_QUICK AND Qt6Core_VERSION VERSION_EQUAL 6.8.3)
        target_link_libraries(hyremote-rfb-wire-robustness-test PRIVATE Qt6::Quick)
        target_compile_definitions(hyremote-rfb-wire-robustness-test PRIVATE HYREMOTE_TEST_QUICK_RFB=1)
        add_test(NAME hyremote-quick-rfb-page-consistency-test
                 COMMAND hyremote-rfb-wire-robustness-test --quick-rfb-page-consistency)
        set_tests_properties(hyremote-quick-rfb-page-consistency-test PROPERTIES
            TIMEOUT 45 LABELS "integration;quick;rfb"
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_SCALE_FACTOR=1")
    endif()
endif()

# Private VNC Authentication contracts. They need the real capability pair - the RFB transport has to
# exist and the transport-security implementation has to be built - because they drive the actual wire
# exchange. Linking the Shared Runtime target is component identity, not a C++ frontend dependency.
if(HYREMOTE_WITH_VNC AND HYREMOTE_TRANSPORT_SECURITY_AVAILABLE)
    add_executable(hyremote-vnc-auth-test
        hytestvncauth.cpp
        ../src/transport/hyvncauth.cpp
    )
    target_link_libraries(hyremote-vnc-auth-test
        PRIVATE
            hyremote-remoteaccess
            OpenSSL::Crypto
            Qt6::Core
            Qt6::Network
    )
    target_include_directories(hyremote-vnc-auth-test
        PRIVATE
            ../src
    )
    add_test(NAME hyremote-vnc-auth-test COMMAND hyremote-vnc-auth-test)
    set_tests_properties(hyremote-vnc-auth-test PROPERTIES TIMEOUT 15)

    add_executable(hyremote-rfb-vnc-auth-handshake-test
        hytestrfbvncauthhandshake.cpp
        ../src/transport/hyvncauth.cpp
    )
    target_link_libraries(hyremote-rfb-vnc-auth-handshake-test
        PRIVATE
            hyremote-remoteaccess
            OpenSSL::Crypto
            HyRemote::Core
            Qt6::Core
            Qt6::Network
    )
    target_include_directories(hyremote-rfb-vnc-auth-handshake-test
        PRIVATE
            ../src
    )
    add_test(NAME hyremote-rfb-vnc-auth-handshake-test
             COMMAND hyremote-rfb-vnc-auth-handshake-test)
    set_tests_properties(hyremote-rfb-vnc-auth-handshake-test PROPERTIES TIMEOUT 15)
endif()

# Widgets target-adapter contracts belong to the Shared Runtime. Their registration follows the
# adapter capability itself and is independent of whether the Embedded C++ facade is built.
if(HYREMOTE_REMOTEACCESS_WITH_WIDGETS)
    add_executable(hyremote-widgets-capture-test
        hytestwidgetscapture.cpp
    )
    target_link_libraries(hyremote-widgets-capture-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
    )
    target_include_directories(hyremote-widgets-capture-test PRIVATE ../src)
    add_test(NAME hyremote-widgets-capture-test COMMAND hyremote-widgets-capture-test)
    set_tests_properties(hyremote-widgets-capture-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
    add_test(NAME hyremote-widgets-capture-forced-dpr-test COMMAND hyremote-widgets-capture-test)
    set_tests_properties(hyremote-widgets-capture-forced-dpr-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5;HYREMOTE_EXPECT_DPR=1.5"
    )
    add_test(NAME hyremote-widgets-capture-dpr2-test COMMAND hyremote-widgets-capture-test)
    set_tests_properties(hyremote-widgets-capture-dpr2-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=2;HYREMOTE_EXPECT_DPR=2"
    )

    # #404 physical follow-up: a real QLineEdit standard QMenu captured while it lies completely inside the
    # configured root. It needs a genuine window system, so it is gated on a native Windows build and is
    # deliberately NOT registered with QT_QPA_PLATFORM=offscreen; the test itself skips on other platforms.
    if(WIN32)
        add_executable(hyremote-widgets-native-popup-capture-test
            hytestwidgetsnativepopupcapture.cpp
        )
        target_link_libraries(hyremote-widgets-native-popup-capture-test
            PRIVATE
                hyremote-remoteaccess
                HyRemote::Core
                Qt6::Core
                Qt6::Gui
                Qt6::Widgets
        )
        target_include_directories(hyremote-widgets-native-popup-capture-test PRIVATE ../src)
        add_test(NAME hyremote-widgets-native-popup-capture-test
                 COMMAND hyremote-widgets-native-popup-capture-test)
        set_tests_properties(hyremote-widgets-native-popup-capture-test PROPERTIES TIMEOUT 60)
        hyremote_label_test_family("integration;widgets;fast"
            hyremote-widgets-native-popup-capture-test
        )
    endif()

    add_executable(hyremote-widgets-input-backpressure-test
        hytestwidgetsinputbackpressure.cpp
    )
    target_link_libraries(hyremote-widgets-input-backpressure-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
    )
    target_include_directories(hyremote-widgets-input-backpressure-test PRIVATE ../src)
    add_test(NAME hyremote-widgets-input-backpressure-test COMMAND hyremote-widgets-input-backpressure-test)
    set_tests_properties(hyremote-widgets-input-backpressure-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    add_executable(hyremote-widgets-input-routing-test
        hytestwidgetsinputrouting.cpp
    )
    target_link_libraries(hyremote-widgets-input-routing-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
    )
    target_include_directories(hyremote-widgets-input-routing-test PRIVATE ../src)
    add_test(NAME hyremote-widgets-input-routing-test COMMAND hyremote-widgets-input-routing-test)
    set_tests_properties(hyremote-widgets-input-routing-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    # Behavioral acceptance for the shared Qt window-system pointer ingress.
    add_executable(hyremote-widgets-input-preflight-test
        hytestwidgetsinputpreflight.cpp
    )
    target_link_libraries(hyremote-widgets-input-preflight-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
    )
    target_include_directories(hyremote-widgets-input-preflight-test PRIVATE ../src)
    add_test(NAME hyremote-widgets-input-preflight-test COMMAND hyremote-widgets-input-preflight-test)
    set_tests_properties(hyremote-widgets-input-preflight-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    # TG-020: this composition test drives the real RFB transport as well as the Widgets adapter.
    # When VNC is unavailable it must be absent from the test graph rather than left unbuildable or skipped.
    if(HYREMOTE_WITH_VNC)
        add_executable(hyremote-rfb-widget-disconnect-backpressure-test
            hytestrfbwidgetdisconnectbackpressure.cpp
        )
        target_link_libraries(hyremote-rfb-widget-disconnect-backpressure-test
            PRIVATE
                hyremote-remoteaccess
                HyRemote::Core
                Qt6::Core
                Qt6::Network
                Qt6::Widgets
        )
        target_include_directories(hyremote-rfb-widget-disconnect-backpressure-test PRIVATE ../src)
        add_test(NAME hyremote-rfb-widget-disconnect-backpressure-test
                 COMMAND hyremote-rfb-widget-disconnect-backpressure-test)
        set_tests_properties(hyremote-rfb-widget-disconnect-backpressure-test PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )

        # Production RFB raw-pointer acceptance through the shared Qt window-system ingress.
        add_executable(hyremote-rfb-input-preflight-test
            hytestrfbinputpreflight.cpp
        )
        target_link_libraries(hyremote-rfb-input-preflight-test
            PRIVATE
                hyremote-remoteaccess
                HyRemote::Core
                Qt6::Core
                Qt6::Gui
                Qt6::Network
                Qt6::Widgets
        )
        target_include_directories(hyremote-rfb-input-preflight-test PRIVATE ../src)
        add_test(NAME hyremote-rfb-input-preflight-test COMMAND hyremote-rfb-input-preflight-test)
        set_tests_properties(hyremote-rfb-input-preflight-test PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )
    endif()
endif()

# Qt Quick target-adapter contracts are likewise Runtime-owned and follow only the Quick adapter capability.
if(HYREMOTE_REMOTEACCESS_WITH_QUICK)
    # #609: read-only QImage backing storage, independent of any GPU backend.
    # Exercise both Qt5 and Qt6 when the corresponding Quick adapter is enabled.
    add_executable(hyremote-quick-image-storage-test
        hytestquickimageframestorage.cpp
    )
    target_compile_features(hyremote-quick-image-storage-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-quick-image-storage-test PRIVATE ../src)
    target_link_libraries(hyremote-quick-image-storage-test PRIVATE
        HyRemote::Core Qt6::Core Qt6::Gui
    )
    add_test(NAME hyremote-quick-image-storage-test COMMAND hyremote-quick-image-storage-test)
    set_tests_properties(hyremote-quick-image-storage-test PROPERTIES TIMEOUT 15)

    add_executable(hyremote-quick-capture-test
        hytestquickcapture.cpp
    )
    target_link_libraries(hyremote-quick-capture-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Quick
    )
    target_include_directories(hyremote-quick-capture-test PRIVATE ../src)
    if(HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO)
        # The GL PBO session hooks only exist when the experimental provider
        # is compiled; never reference them from a default-off build.
        target_compile_definitions(hyremote-quick-capture-test PRIVATE HYREMOTE_TEST_QUICK_GL_PBO=1)
    endif()
    add_test(NAME hyremote-quick-capture-test COMMAND hyremote-quick-capture-test)
    set_tests_properties(hyremote-quick-capture-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
    )
    if(UNIX AND NOT APPLE AND HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO)
        # #962 review B1/B2: the offscreen QPA cannot create a desktop GL
        # context, so the PBO-reuse/invalidation-recovery self-test would be
        # skipped. Run the same binary on the native xcb platform (CI starts
        # Xvfb) so the regression actually executes.
        add_test(NAME hyremote-quick-gl-pbo-session-test COMMAND hyremote-quick-capture-test)
        set_tests_properties(hyremote-quick-gl-pbo-session-test PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=xcb;QT_QUICK_BACKEND=software;HYREMOTE_EXPECT_GL_PBO_SESSION=1"
            TIMEOUT 60
        )
    endif()
    add_test(NAME hyremote-quick-capture-forced-dpr-test COMMAND hyremote-quick-capture-test)
    set_tests_properties(hyremote-quick-capture-forced-dpr-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_SCALE_FACTOR=1.5;HYREMOTE_EXPECT_DPR=1.5"
    )
    add_test(NAME hyremote-quick-capture-dpr2-test COMMAND hyremote-quick-capture-test)
    set_tests_properties(hyremote-quick-capture-dpr2-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_SCALE_FACTOR=2;HYREMOTE_EXPECT_DPR=2"
    )

    add_executable(hyremote-quick-input-routing-test
        hytestquickinputrouting.cpp
    )
    target_link_libraries(hyremote-quick-input-routing-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Quick
    )
    target_include_directories(hyremote-quick-input-routing-test PRIVATE ../src)
    add_test(NAME hyremote-quick-input-routing-test COMMAND hyremote-quick-input-routing-test)
    set_tests_properties(hyremote-quick-input-routing-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
    )

    add_executable(hyremote-quick-input-backpressure-test
        hytestquickinputbackpressure.cpp
    )
    target_link_libraries(hyremote-quick-input-backpressure-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Quick
    )
    target_include_directories(hyremote-quick-input-backpressure-test PRIVATE ../src)
    add_test(NAME hyremote-quick-input-backpressure-test COMMAND hyremote-quick-input-backpressure-test)
    set_tests_properties(hyremote-quick-input-backpressure-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
    )

    # Behavioral acceptance for Qt Quick below the shared window-system pointer ingress.
    add_executable(hyremote-quick-input-preflight-test
        hytestquickinputpreflight.cpp
    )
    target_link_libraries(hyremote-quick-input-preflight-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Gui
            Qt6::Qml
            Qt6::Quick
    )
    target_include_directories(hyremote-quick-input-preflight-test PRIVATE ../src)
    set_target_properties(hyremote-quick-input-preflight-test PROPERTIES AUTOMOC TRUE)
    add_test(NAME hyremote-quick-input-preflight-test COMMAND hyremote-quick-input-preflight-test)
    set_tests_properties(hyremote-quick-input-preflight-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
    )

    # The control matrix needs the optional QtQuick.Controls QML module. Keep it capability-gated so
    # minimal Quick-only configurations stay valid; this is product coverage, not input routing code.
    find_package(Qt6 QUIET COMPONENTS QuickControls2)
    if(Qt6QuickControls2_FOUND)
        add_executable(hyremote-quick-controls-preflight-test
            hytestquickcontrolspreflight.cpp
        )
        target_link_libraries(hyremote-quick-controls-preflight-test
            PRIVATE
                hyremote-remoteaccess
                HyRemote::Core
                Qt6::Core
                Qt6::Gui
                Qt6::Qml
                Qt6::Quick
        )
        target_include_directories(hyremote-quick-controls-preflight-test PRIVATE ../src)
        set_target_properties(hyremote-quick-controls-preflight-test PROPERTIES AUTOMOC TRUE)
        add_test(NAME hyremote-quick-controls-preflight-test COMMAND hyremote-quick-controls-preflight-test)
        set_tests_properties(hyremote-quick-controls-preflight-test PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
        )
        hyremote_label_test_family("integration;quick;fast"
            hyremote-quick-controls-preflight-test
        )
    endif()
endif()

# Real RFB listener reachability/reconciliation is a Runtime integration contract. It requires the
# Widgets target adapter used by the fixture and the VNC/RFB backend, but not the Embedded C++ facade.
if(HYREMOTE_REMOTEACCESS_WITH_WIDGETS AND HYREMOTE_WITH_VNC)
    add_executable(hyremote-rfb-listener-reachability-test
        hytestrfblistenerreachability.cpp
    )
    target_link_libraries(hyremote-rfb-listener-reachability-test
        PRIVATE
            hyremote-remoteaccess
            HyRemote::Core
            Qt6::Core
            Qt6::Network
            Qt6::Widgets
    )
    target_include_directories(hyremote-rfb-listener-reachability-test PRIVATE ../src)
    add_test(NAME hyremote-rfb-listener-reachability-test
             COMMAND hyremote-rfb-listener-reachability-test)
    set_tests_properties(hyremote-rfb-listener-reachability-test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endif()

# ZT-72: source-only P01a C ABI contract; no Qt link, product installation or provider invocation.
if(CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|x64)$" AND
   ((WIN32 AND MSVC) OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    add_executable(hyremote-control-abi-contract-test hytestcontrolabi.c)
    set_target_properties(hyremote-control-abi-contract-test PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    target_include_directories(hyremote-control-abi-contract-test PRIVATE ../include ../src)
    add_library(hyremote-control-abi-cxx17-smoke OBJECT hytestcontrolabicxx.cpp)
    set_target_properties(hyremote-control-abi-cxx17-smoke PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_include_directories(hyremote-control-abi-cxx17-smoke PRIVATE ../include)
    add_dependencies(hyremote-control-abi-contract-test hyremote-control-abi-cxx17-smoke)
    add_test(NAME hyremote-control-abi-contract-test COMMAND hyremote-control-abi-contract-test)
    set_tests_properties(hyremote-control-abi-contract-test PROPERTIES TIMEOUT 15)
endif()

include("${PROJECT_SOURCE_DIR}/tests/semantic_ctest_labels.cmake")
hyremote_label_test_family("component;runtime;fast"
    hyremote-control-abi-contract-test
    hyremote-runtime-listener-binding-test
    hyremote-runtime-automatic-surface-model-test
    hyremote-runtime-automatic-composite-capture-test
    hyremote-runtime-automatic-composite-input-test
    hyremote-runtime-notifications-test
    hyremote-security-descriptor-test
    hyremote-host-paths-test
    hyremote-watermark-policy-test
    hyremote-watermark-compositor-test
    hyremote-watermark-frame-decorator-test
    hyremote-target-component-provider-test
    hyremote-input-mailbox-admission-test
)
hyremote_label_test_family("integration;rfb;fast"
    hyremote-rfb-multi-client-input-test
    hyremote-rfb-wire-robustness-test
    hyremote-vnc-auth-test
    hyremote-rfb-vnc-auth-handshake-test
    hyremote-rfb-widget-disconnect-backpressure-test
    hyremote-rfb-input-preflight-test
    hyremote-rfb-listener-reachability-test
)
hyremote_label_test_family("integration;widgets;fast"
    hyremote-widgets-capture-test
    hyremote-widgets-capture-forced-dpr-test
    hyremote-widgets-input-routing-test
    hyremote-widgets-input-backpressure-test
    hyremote-widgets-input-preflight-test
)
hyremote_label_test_family("integration;quick;fast"
    hyremote-quick-image-storage-test
    hyremote-quick-capture-test
    hyremote-quick-capture-forced-dpr-test
    hyremote-quick-input-routing-test
    hyremote-quick-input-backpressure-test
    hyremote-quick-input-preflight-test
)
