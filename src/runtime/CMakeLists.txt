include(GenerateExportHeader)
include(GNUInstallDirs)

# Common product runtime for all HyRemote integration frontends.
#
# The delivered HyRemoteRemoteAccess binary/target identity stays stable while implementation ownership
# lives here. Integration frontends contribute only their entry/facade sources and consume this runtime.
if(TARGET hyremote-remoteaccess OR TARGET HyRemote::RemoteAccess)
    message(FATAL_ERROR "HyRemote common runtime target already exists")
endif()

hyremote_shared_sources(RUNTIME _hyremote_runtime_sources)
add_library(hyremote-remoteaccess SHARED
    ${_hyremote_runtime_sources}
)
add_library(HyRemote::RemoteAccess ALIAS hyremote-remoteaccess)

set_target_properties(hyremote-remoteaccess PROPERTIES
    EXPORT_NAME RemoteAccess
    OUTPUT_NAME HyRemoteRemoteAccess
    POSITION_INDEPENDENT_CODE ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)

if(UNIX AND NOT APPLE)
    set_property(TARGET hyremote-remoteaccess PROPERTY BUILD_RPATH "$ORIGIN")
    set_property(TARGET hyremote-remoteaccess PROPERTY BUILD_RPATH_USE_ORIGIN TRUE)
    set_property(TARGET hyremote-remoteaccess PROPERTY INSTALL_RPATH "$ORIGIN")
endif()

target_compile_features(hyremote-remoteaccess PUBLIC cxx_std_17)

# #609/#789: unprivileged Windows/Linux stage CPU attribution on a separate
# developer worktree. OFF in all shipped/qualified builds, not a public API.
# Linux CLOCK_*_CPUTIME_ID covers ARM64/Buildroot without perf privileges.
option(HYREMOTE_ENABLE_CPU_PROBE "Developer-only Windows/Linux Host stage CPU probes" OFF)
if(HYREMOTE_ENABLE_CPU_PROBE)
    if(NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "HYREMOTE_ENABLE_CPU_PROBE requires Windows or Linux")
    endif()
    target_compile_definitions(hyremote-remoteaccess PRIVATE HYREMOTE_ENABLE_CPU_PROBE=1)
    message(WARNING "HyRemote #609/#789 CPU probe is ON: diagnostic-only, NOT release-qualified")
endif()

# Run the unprivileged Linux clock regression only for explicitly opt-in
# diagnostic builds. The default product/CI build remains unaffected.
if(HYREMOTE_BUILD_TESTS AND HYREMOTE_ENABLE_CPU_PROBE
   AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_executable(hyremote-linux-cpu-probe-test
        tests/hytestcpuprobelinuxclock.cpp
    )
    target_compile_features(hyremote-linux-cpu-probe-test PRIVATE cxx_std_17)
    target_compile_definitions(hyremote-linux-cpu-probe-test PRIVATE HYREMOTE_ENABLE_CPU_PROBE=1)
    target_include_directories(hyremote-linux-cpu-probe-test PRIVATE src)
    add_test(NAME hyremote-linux-cpu-probe-test
        COMMAND hyremote-linux-cpu-probe-test
            "${CMAKE_CURRENT_BINARY_DIR}/cpu-probe-linux-selftest.jsonl"
    )
    set_tests_properties(hyremote-linux-cpu-probe-test PROPERTIES TIMEOUT 15)
endif()

# #335/#1008 build/process identity. A Git checkout is authoritative. When
# an authorized target builder consumes a *detached source archive* (as the
# existing Buildroot Generic integration does), it may explicitly name the
# frozen 40-hex Git commit from which that archive was obtained.
# This is an attribution *claim*, not a digest of the resulting ELF. Its origin
# remains visible in diagnostics; exact deployed bytes still need SHA-256.
set(HYREMOTE_SOURCE_SHA "" CACHE STRING
    "Optional 40-hex source commit for a Git-less source archive (must match HEAD when Git exists)")
set(_hyremote_diagnostic_source_sha "unknown")
set(_hyremote_diagnostic_source_origin "unknown")
# git -C can walk up into a consuming application's repository. Accept a SHA only when the
# Git worktree root is this HyRemote source tree, not an enclosing checkout.
execute_process(
    COMMAND git -C "${PROJECT_SOURCE_DIR}" rev-parse --show-toplevel
    RESULT_VARIABLE _hyremote_diagnostic_root_rc
    OUTPUT_VARIABLE _hyremote_diagnostic_git_root
    ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE
)
if(_hyremote_diagnostic_root_rc EQUAL 0 AND NOT _hyremote_diagnostic_git_root STREQUAL "")
    file(REAL_PATH "${PROJECT_SOURCE_DIR}" _hyremote_diagnostic_source_root)
    file(REAL_PATH "${_hyremote_diagnostic_git_root}" _hyremote_diagnostic_git_root)
    if(_hyremote_diagnostic_source_root STREQUAL _hyremote_diagnostic_git_root)
        execute_process(
            COMMAND git -C "${PROJECT_SOURCE_DIR}" rev-parse HEAD
            RESULT_VARIABLE _hyremote_diagnostic_git_rc
            OUTPUT_VARIABLE _hyremote_diagnostic_git_out
            ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        if(_hyremote_diagnostic_git_rc EQUAL 0 AND NOT _hyremote_diagnostic_git_out STREQUAL "")
            set(_hyremote_diagnostic_source_sha "${_hyremote_diagnostic_git_out}")
            set(_hyremote_diagnostic_source_origin "git")
        endif()
    endif()
endif()
if(NOT HYREMOTE_SOURCE_SHA STREQUAL "")
    string(LENGTH "${HYREMOTE_SOURCE_SHA}" _hyremote_supplied_sha_length)
    if(NOT _hyremote_supplied_sha_length EQUAL 40
       OR NOT HYREMOTE_SOURCE_SHA MATCHES "^[0123456789abcdefABCDEF]+$")
        message(FATAL_ERROR
            "HYREMOTE_SOURCE_SHA must be exactly 40 hexadecimal characters; "
            "do not use an abbreviated commit or a non-Git version string")
    endif()
    string(TOLOWER "${HYREMOTE_SOURCE_SHA}" _hyremote_supplied_sha)
    if(_hyremote_diagnostic_source_origin STREQUAL "git"
       AND NOT _hyremote_supplied_sha STREQUAL _hyremote_diagnostic_source_sha)
        message(FATAL_ERROR
            "HYREMOTE_SOURCE_SHA differs from the actual HyRemote Git HEAD; "
            "a checked-out source tree cannot claim an unrelated commit")
    endif()
    if(_hyremote_diagnostic_source_origin STREQUAL "unknown")
        set(_hyremote_diagnostic_source_sha "${_hyremote_supplied_sha}")
        set(_hyremote_diagnostic_source_origin "supplied")
    endif()
endif()
set(_hyremote_diagnostic_arch "${CMAKE_SYSTEM_PROCESSOR}")
if(_hyremote_diagnostic_arch STREQUAL "")
    set(_hyremote_diagnostic_arch "unknown")
endif()
target_compile_definitions(hyremote-remoteaccess PRIVATE
    HYREMOTE_DIAGNOSTIC_VERSION="${PROJECT_VERSION}"
    HYREMOTE_DIAGNOSTIC_SOURCE_SHA="${_hyremote_diagnostic_source_sha}"
    HYREMOTE_DIAGNOSTIC_SOURCE_ORIGIN="${_hyremote_diagnostic_source_origin}"
    HYREMOTE_DIAGNOSTIC_OS="${CMAKE_SYSTEM_NAME}"
    HYREMOTE_DIAGNOSTIC_ARCH="${_hyremote_diagnostic_arch}"
    HYREMOTE_DIAGNOSTIC_BUILD_TYPE="$<CONFIG>"
)
unset(_hyremote_diagnostic_arch)
unset(_hyremote_diagnostic_git_out)
unset(_hyremote_diagnostic_git_rc)
unset(_hyremote_diagnostic_source_sha)
unset(_hyremote_diagnostic_source_origin)
unset(_hyremote_supplied_sha)
unset(_hyremote_supplied_sha_length)

generate_export_header(hyremote-remoteaccess
    BASE_NAME HYREMOTE_REMOTEACCESS
    EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/generated/HyRemote/RemoteAccessExport.h
)

target_include_directories(hyremote-remoteaccess
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/generated>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
    INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(hyremote-remoteaccess
    PUBLIC
        ${HYREMOTE_QT_PUBLIC_PREFIX}::Core
        ${HYREMOTE_QT_PUBLIC_PREFIX}::Network
    PRIVATE
        HyRemote::Core
)

if(HYREMOTE_BUILD_TESTS)
    target_compile_definitions(hyremote-remoteaccess
        PUBLIC $<BUILD_INTERFACE:HYREMOTE_ENABLE_PRIVATE_TEST_EXPORTS=1>
    )
endif()

if(HYREMOTE_WITH_VNC)
    hyremote_shared_sources(RFB _hyremote_rfb_sources)
    target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_rfb_sources})
    target_compile_definitions(hyremote-remoteaccess PRIVATE HYREMOTE_HAS_RFB_TRANSPORT=1)

    if(HYREMOTE_TRANSPORT_SECURITY_AVAILABLE)
        hyremote_shared_sources(SECURITY _hyremote_security_sources)
        target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_security_sources})
        target_link_libraries(hyremote-remoteaccess PRIVATE OpenSSL::Crypto)
        target_compile_definitions(hyremote-remoteaccess PRIVATE HYREMOTE_HAS_TRANSPORT_SECURITY=1)
    endif()
endif()

set(HYREMOTE_REMOTEACCESS_WITH_WIDGETS FALSE CACHE INTERNAL
    "Common runtime was built with the Qt Widgets target adapter" FORCE)
if(HYREMOTE_BUILD_WIDGETS_ADAPTER)
    if(NOT TARGET Qt6::Widgets)
        find_package(Qt6 6.8 QUIET COMPONENTS Widgets)
    endif()

    if(TARGET Qt6::Widgets)
        hyremote_shared_sources(WIDGETS _hyremote_widgets_sources)
        target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_widgets_sources})
        target_link_libraries(hyremote-remoteaccess PRIVATE Qt6::Widgets)
        target_compile_definitions(hyremote-remoteaccess PRIVATE HYREMOTE_HAS_WIDGETS_ADAPTER=1)
        set(HYREMOTE_REMOTEACCESS_WITH_WIDGETS TRUE CACHE INTERNAL
            "Common runtime was built with the Qt Widgets target adapter" FORCE)
    else()
        message(STATUS "  Widgets adapter skipped: Qt 6.8+ Widgets not found")
    endif()
endif()

# 开发产品默认启用现有原生采集实现；正式发行资格仍需独立验收。
# 保留旧 CMake 选项名和显式 OFF，避免破坏已有构建配置。
# 未适配 Qt Kit、图形后端和 surface 继续使用公共 Qt 回退。
set(HYREMOTE_QUICK_GL_PBO_DEFAULT OFF)
set(HYREMOTE_QUICK_D3D11_DEFAULT OFF)
if(HYREMOTE_BUILD_QUICK_ADAPTER AND NOT HYREMOTE_QT_MAJOR STREQUAL "5"
   AND Qt6Core_VERSION VERSION_EQUAL 6.8.3)
    set(HYREMOTE_QUICK_GL_PBO_DEFAULT ON)
    if(WIN32)
        set(HYREMOTE_QUICK_D3D11_DEFAULT ON)
    endif()
endif()
set(HYREMOTE_QUICK_GL_PBO_EXPLICIT FALSE)
if(DEFINED HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO)
    set(HYREMOTE_QUICK_GL_PBO_EXPLICIT TRUE)
endif()
option(HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO
    "Enable Qt6.8.3 OpenGL RHI PBO capture (public fallback retained)"
    ${HYREMOTE_QUICK_GL_PBO_DEFAULT})
set(HYREMOTE_QUICK_D3D11_EXPLICIT FALSE)
if(DEFINED HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING)
    set(HYREMOTE_QUICK_D3D11_EXPLICIT TRUE)
endif()
option(HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING
    "Enable Windows Qt6.8.3 D3D11 staging capture (public fallback retained)"
    ${HYREMOTE_QUICK_D3D11_DEFAULT})
option(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE
    "TEST ONLY: compile Qt5/Qt6 activity-driven capture; HYREMOTE_QUICK_ACTIVITY_WAKE=1 opts in at runtime" OFF)

set(HYREMOTE_REMOTEACCESS_WITH_QUICK FALSE CACHE INTERNAL
    "Common runtime was built with the Qt Quick target adapter" FORCE)
if(HYREMOTE_BUILD_QUICK_ADAPTER)
    if(NOT TARGET Qt6::Quick)
        find_package(Qt6 6.8 QUIET COMPONENTS Quick)
    endif()

    if(TARGET Qt6::Quick)
        target_sources(hyremote-remoteaccess PRIVATE
            src/quick/hyquicktarget.cpp
        )
        target_link_libraries(hyremote-remoteaccess PRIVATE Qt6::Quick)
        target_compile_definitions(hyremote-remoteaccess PRIVATE HYREMOTE_HAS_QUICK_ADAPTER=1)
        if(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
            target_compile_definitions(hyremote-remoteaccess PRIVATE
                HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE=1)
            message(WARNING
                "TEST ONLY Qt Quick activity-triggered capture is ON; no viewer latency GO")
        endif()
        if(HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO)
            if(HYREMOTE_QT_MAJOR STREQUAL "5")
                if(NOT HYREMOTE_QT5_ENABLE_QUICK
                   OR Qt5Core_VERSION VERSION_LESS 5.15.0)
                    message(FATAL_ERROR
                        "Experimental Qt5 direct-GL PBO requires explicit Qt5.15+ Quick opt-in")
                endif()
                message(WARNING
                    "TEST ONLY Qt5.15 direct-OpenGL PBO CaptureSource is ON; not product qualified")
            elseif(HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX)
                message(STATUS "  A2a qualification only: Linux exact Qt6.12.1 GL PBO, public fallback retained")
                target_compile_definitions(hyremote-remoteaccess PRIVATE HYREMOTE_A2_GL_PBO_LINUX=1)
            elseif(NOT Qt6Core_VERSION VERSION_EQUAL 6.8.3)
                if(HYREMOTE_QUICK_GL_PBO_EXPLICIT)
                    message(FATAL_ERROR
                        "OpenGL PBO product capture requires exact Qt6.8.3; this Qt Kit is not qualified")
                endif()
                set(HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO OFF CACHE BOOL
                    "Enable qualified Qt6.8.3 OpenGL RHI PBO CaptureSource (public fallback retained)" FORCE)
                message(STATUS "  Qualified GL PBO capture unavailable on this Qt Kit; public fallback retained")
            else()
                message(STATUS "  Qt6.8.3 OpenGL PBO capture enabled; public fallback retained")
            endif()
            if(HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO)
                target_sources(hyremote-remoteaccess PRIVATE
                    src/quick/hyquickglpbocapturesource.cpp)
                target_compile_definitions(hyremote-remoteaccess PRIVATE
                    HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO=1)
            endif()
        endif()
        if(HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING)
            if(NOT WIN32 OR NOT Qt6Core_VERSION VERSION_EQUAL 6.8.3)
                message(FATAL_ERROR
                    "D3D11 staging product capture requires Windows + exact Qt 6.8.3")
            endif()
            target_sources(hyremote-remoteaccess PRIVATE
                src/quick/hyquickd3d11stagingcapturesource.cpp)
            target_link_libraries(hyremote-remoteaccess PRIVATE d3d11 dxgi)
            target_compile_definitions(hyremote-remoteaccess PRIVATE
                HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING=1)
            message(STATUS "  Windows Qt6.8.3 D3D11 staging capture enabled; public fallback retained")
        endif()
        if(NOT HYREMOTE_QT_MAJOR STREQUAL "5"
           AND (Qt6Core_VERSION VERSION_EQUAL 6.8.3 OR HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX)
           AND (HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO
                OR HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING))
            # AR-04 minimal exception: native Quick capture may read the real
            # window's renderControl/windowManager and synchronize ordinary
            # basic/threaded loops. Private types never leave this Runtime
            # translation unit and never enter the public Qt dependency surface.
            if(NOT HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX)
                find_package(Qt6 6.8.3 EXACT QUIET COMPONENTS QuickPrivate)
            endif()
            if(NOT TARGET Qt6::QuickPrivate)
                message(FATAL_ERROR
                    "Native Quick capture requires the exact Qt 6.8.3 QuickPrivate development target")
            endif()
            target_link_libraries(hyremote-remoteaccess PRIVATE Qt6::QuickPrivate)
            target_compile_definitions(hyremote-remoteaccess PRIVATE
                HYREMOTE_HAS_QUICK_PRIVATE=1)
        endif()
        set(HYREMOTE_REMOTEACCESS_WITH_QUICK TRUE CACHE INTERNAL
            "Common runtime was built with the Qt Quick target adapter" FORCE)
    else()
        if(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
            message(FATAL_ERROR
                "Activity-triggered Quick capture requires the enabled Qt Quick adapter")
        endif()
        message(STATUS "  Quick adapter skipped: Qt 6.8+ Quick not found")
    endif()
elseif(HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
    message(FATAL_ERROR
        "Activity-triggered Quick capture requires HYREMOTE_BUILD_QUICK_ADAPTER=ON")
endif()

# Pointer input enters Qt at the same QPA/window-system boundary used by platform plugins. Keep the
# private dependency isolated to one Runtime translation unit; integration frontends remain peers and
# never need to include or understand Qt private headers themselves.
if(HYREMOTE_REMOTEACCESS_WITH_WIDGETS OR HYREMOTE_REMOTEACCESS_WITH_QUICK)
    if(NOT TARGET Qt6::Gui)
        find_package(Qt6 6.8 QUIET COMPONENTS Gui)
    endif()
    # Newer Qt6 SDKs may expose GuiPrivate only via an explicit package lookup.
    # Preserve the inherited public Kit, requesting its exact private version;
    # do not search for a Qt6 private package in the Qt5 compatibility lane.
    if(NOT TARGET Qt6::GuiPrivate AND NOT HYREMOTE_QT_MAJOR STREQUAL "5"
       AND Qt6Core_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
        set(_hyremote_input_qt_version "${Qt6Core_VERSION}")
        set(_hyremote_input_qt_core_dir "${Qt6Core_DIR}")
        find_package(Qt6 ${_hyremote_input_qt_version} EXACT QUIET COMPONENTS GuiPrivate)
        if(NOT Qt6_FOUND
           OR NOT "${Qt6Core_VERSION}" STREQUAL "${_hyremote_input_qt_version}"
           OR NOT "${Qt6Core_DIR}" STREQUAL "${_hyremote_input_qt_core_dir}")
            message(FATAL_ERROR
                "HyRemote Qt input ingress could not resolve GuiPrivate for the selected Qt Core Kit "
                "(${_hyremote_input_qt_version}, ${_hyremote_input_qt_core_dir})")
        endif()
        unset(_hyremote_input_qt_version)
        unset(_hyremote_input_qt_core_dir)
    endif()
    if(NOT TARGET Qt6::GuiPrivate)
        message(FATAL_ERROR
            "HyRemote Qt input ingress requires the Qt Gui private development target (Qt6::GuiPrivate) "
            "matching the Qt build used by the application")
    endif()

    # Qt5's compatibility alias follows its existing contract. For native Qt6,
    # the private headers must come from the same physical Kit as the public
    # Core/Gui targets, including a GuiPrivate target inherited from the caller.
    if(NOT HYREMOTE_QT_MAJOR STREQUAL "5")
        function(_hyremote_canonical_kit_path path out)
            if(NOT IS_ABSOLUTE "${path}" OR NOT IS_DIRECTORY "${path}")
                message(FATAL_ERROR "HyRemote Qt input ingress cannot verify Kit directory: ${path}")
            endif()
            file(REAL_PATH "${path}" _canonical)
            if(WIN32)
                string(TOLOWER "${_canonical}" _canonical)
            endif()
            set(${out} "${_canonical}" PARENT_SCOPE)
        endfunction()

        # The CMake package directories are sibling module directories in the
        # Qt Kit. Older Qt exports GuiPrivate within the public Gui package.
        get_filename_component(_core_packages "${Qt6Core_DIR}" DIRECTORY)
        _hyremote_canonical_kit_path("${_core_packages}" _kit_packages)
        foreach(_module IN ITEMS Gui GuiPrivate CorePrivate)
            if(Qt6${_module}_DIR)
                get_filename_component(_module_packages "${Qt6${_module}_DIR}" DIRECTORY)
                _hyremote_canonical_kit_path("${_module_packages}" _module_kit)
                if(NOT _module_kit STREQUAL _kit_packages)
                    message(FATAL_ERROR "HyRemote Qt input ingress rejects a different Qt Kit for ${_module}")
                endif()
            endif()
        endforeach()

        # The public Gui target declares the real module include directory.
        # Require one canonical QtGui root shared with the public Core Kit.
        function(_hyremote_public_module_include target module out)
            get_target_property(_includes "${target}" INTERFACE_INCLUDE_DIRECTORIES)
            set(_root "")
            foreach(_include IN LISTS _includes)
                get_filename_component(_name "${_include}" NAME)
                if(IS_ABSOLUTE "${_include}" AND _name STREQUAL module)
                    _hyremote_canonical_kit_path("${_include}" _module_root)
                    if(_root AND NOT _root STREQUAL _module_root)
                        message(FATAL_ERROR "HyRemote Qt input ingress rejects ambiguous ${module} include roots")
                    endif()
                    set(_root "${_module_root}")
                endif()
            endforeach()
            if(NOT _root)
                message(FATAL_ERROR "HyRemote Qt input ingress cannot verify ${module} public include root")
            endif()
            set(${out} "${_root}" PARENT_SCOPE)
        endfunction()

        _hyremote_public_module_include(Qt6::Core QtCore _core_include)
        _hyremote_public_module_include(Qt6::Gui QtGui _gui_include)
        get_filename_component(_core_include_kit "${_core_include}" DIRECTORY)
        get_filename_component(_gui_include_kit "${_gui_include}" DIRECTORY)
        if(NOT _core_include_kit STREQUAL _gui_include_kit)
            message(FATAL_ERROR "HyRemote Qt input ingress rejects different Core/Gui Kit include roots")
        endif()

        function(_hyremote_verify_private_include module public_include)
            _hyremote_canonical_kit_path("${public_include}/${Qt6Core_VERSION}" _private_root)
            _hyremote_canonical_kit_path("${_private_root}/Qt${module}" _private_module_root)
            get_target_property(_private_includes "Qt6::${module}Private" INTERFACE_INCLUDE_DIRECTORIES)
            set(_saw_root FALSE)
            set(_saw_module_root FALSE)
            set(_qt_condition [=[^\$<\$<BOOL:\$<TARGET_PROPERTY:Qt6::MODULE,_qt_module_has_private_headers>>:(.*)>$]=])
            string(REPLACE "MODULE" "${module}" _qt_condition "${_qt_condition}")
            foreach(_include IN LISTS _private_includes)
                # Qt 6.12 exports conditional private headers; older installed
                # SDKs export literal paths. Only unwrap this known Qt expression.
                if(_include MATCHES "${_qt_condition}")
                    set(_include "${CMAKE_MATCH_1}")
                endif()
                if(_include STREQUAL "")
                    continue()
                endif()
                _hyremote_canonical_kit_path("${_include}" _canonical_include)
                if(_canonical_include STREQUAL _private_root)
                    set(_saw_root TRUE)
                elseif(_canonical_include STREQUAL _private_module_root)
                    set(_saw_module_root TRUE)
                else()
                    message(FATAL_ERROR "HyRemote Qt input ingress rejects a different Qt Kit private include: ${_include}")
                endif()
            endforeach()
            if(NOT _saw_root OR NOT _saw_module_root)
                message(FATAL_ERROR "HyRemote Qt input ingress cannot verify the complete ${module}Private include roots")
            endif()
        endfunction()

        _hyremote_verify_private_include(Gui "${_gui_include}")
        # GuiPrivate itself links CorePrivate in native Qt exports. Do not
        # allow an inherited transitive foreign private header root either.
        if(TARGET Qt6::CorePrivate)
            _hyremote_verify_private_include(Core "${_core_include}")
        endif()
    endif()

    hyremote_shared_sources(INPUT _hyremote_input_sources)
    target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_input_sources})
    target_link_libraries(hyremote-remoteaccess PRIVATE Qt6::Gui Qt6::GuiPrivate)
endif()

set(HYREMOTE_AUTOMATIC_RUNTIME_AVAILABLE FALSE CACHE INTERNAL
    "Common runtime contains the application-level automatic access controller" FORCE)
if(HYREMOTE_REMOTEACCESS_WITH_WIDGETS
   OR HYREMOTE_REMOTEACCESS_WITH_QUICK
   OR HYREMOTE_WITH_GENERIC_PLUGIN
   OR HYREMOTE_WITH_QPA_PROXY)
    if(NOT TARGET Qt6::Gui)
        find_package(Qt6 6.8 QUIET COMPONENTS Gui)
    endif()

    if(TARGET Qt6::Gui)
        hyremote_shared_sources(AUTOMATIC _hyremote_automatic_sources)
        target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_automatic_sources})
        target_link_libraries(hyremote-remoteaccess PRIVATE Qt6::Gui)
        set(HYREMOTE_AUTOMATIC_RUNTIME_AVAILABLE TRUE CACHE INTERNAL
            "Common runtime contains the application-level automatic access controller" FORCE)
    elseif(HYREMOTE_WITH_GENERIC_PLUGIN OR HYREMOTE_WITH_QPA_PROXY)
        message(FATAL_ERROR
            "HyRemote zero-code integration requires Qt 6.8+ Gui for application-surface discovery")
    endif()
endif()

# #589 W2: the server-side watermark compositor paints text, so it is a real capability only where Qt Gui exists.
# The macro is declared explicitly (never left undefined) so a build cannot silently claim a compositor it does
# not contain; a build without Gui keeps refusing an enabled policy at start().
if(TARGET Qt6::Gui)
    set(HYREMOTE_WATERMARK_RENDERING_AVAILABLE 1 CACHE INTERNAL
        "Server-side static text watermark compositor (#589 W2)" FORCE)
    hyremote_shared_sources(WATERMARK _hyremote_watermark_sources)
    target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_watermark_sources})
    target_link_libraries(hyremote-remoteaccess PRIVATE Qt6::Gui)
else()
    set(HYREMOTE_WATERMARK_RENDERING_AVAILABLE 0 CACHE INTERNAL
        "Server-side static text watermark compositor (#589 W2)" FORCE)
endif()
target_compile_definitions(hyremote-remoteaccess PRIVATE
    HYREMOTE_HAS_WATERMARK_RENDERING=${HYREMOTE_WATERMARK_RENDERING_AVAILABLE}
)

if(HYREMOTE_BUILD_TESTS)
    # #789: private gate correctness under a slower idle probe. No Qt GUI is
    # needed to assert that remote input and a reconnect wake a blocked worker.
    add_executable(hyremote-viewer-capture-demand-test
        tests/hytestviewercapturedemand.cpp
    )
    target_compile_features(hyremote-viewer-capture-demand-test PRIVATE cxx_std_17)
    target_compile_definitions(hyremote-viewer-capture-demand-test
        PRIVATE HYREMOTE_VIEWER_DEMAND_TEST_HOOK=1)
    target_include_directories(hyremote-viewer-capture-demand-test PRIVATE src)
    target_link_libraries(hyremote-viewer-capture-demand-test PRIVATE Qt6::Core)
    add_test(NAME hyremote-viewer-capture-demand-test COMMAND hyremote-viewer-capture-demand-test)
    set_tests_properties(hyremote-viewer-capture-demand-test PROPERTIES
        TIMEOUT 10 LABELS "component;runtime;fast")

    add_executable(hyremote-runtime-diagnostics-test
        tests/hytestruntimediagnostics.cpp
    )
    target_compile_features(hyremote-runtime-diagnostics-test PRIVATE cxx_std_17)
    target_include_directories(hyremote-runtime-diagnostics-test PRIVATE src)
    target_link_libraries(hyremote-runtime-diagnostics-test PRIVATE Qt6::Core HyRemote::RemoteAccess)
    # The same existing test also scans the actual linked Runtime binary:
    # the field identity marker must survive optimized/stripped builds.
    add_test(NAME hyremote-runtime-diagnostics-test
             COMMAND hyremote-runtime-diagnostics-test $<TARGET_FILE:hyremote-remoteaccess>)
    set_tests_properties(hyremote-runtime-diagnostics-test PROPERTIES TIMEOUT 15)

    add_subdirectory(tests)
endif()

install(
    TARGETS hyremote-remoteaccess
    EXPORT HyRemoteTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

install(
    FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/HyRemote/RemoteAccessExport.h"
          "${CMAKE_CURRENT_SOURCE_DIR}/include/HyRemote/hycontrolabi_v1.h"
          "${CMAKE_CURRENT_SOURCE_DIR}/include/HyRemote/hysessionabi_v1.h"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/HyRemote"
)
