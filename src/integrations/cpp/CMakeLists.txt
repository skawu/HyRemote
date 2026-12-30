include(GNUInstallDirs)

# `src/integrations/cpp` is the Embedded C++ integration frontend. The common HyRemote product runtime is owned
# by `src/runtime`; this directory contributes only the public RemoteAccess facade and its tests/headers.
if(NOT HYREMOTE_BUILD_CPP_API)
    return()
endif()

if(NOT TARGET hyremote-remoteaccess OR NOT TARGET HyRemote::RemoteAccess)
    message(FATAL_ERROR
        "Embedded C++ integration requires the root build to create the common HyRemote runtime first")
endif()

# Qt imported targets are directory scoped. The common runtime resolves optional Widgets/Quick targets
# in its own child scope, but Embedded C++ tests are configured from this directory and need the same
# targets visible here. Re-resolve only the capabilities the runtime actually enabled.
if(HYREMOTE_REMOTEACCESS_WITH_WIDGETS AND NOT TARGET Qt6::Widgets)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
endif()
if(HYREMOTE_REMOTEACCESS_WITH_QUICK AND NOT TARGET Qt6::Quick)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Quick)
endif()

# Embedded C++ facade only. The implementation delegates target/transport construction to the Common Runtime.
hyremote_shared_sources(CPP _hyremote_cpp_sources)
target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_cpp_sources})

target_include_directories(hyremote-remoteaccess
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

install(
    DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    FILES_MATCHING PATTERN "*.h" PATTERN "RemoteAccessControlV1.h" EXCLUDE
)

# Optional linked-control SDK entry: only the explicitly approved Qt6
# x64 compiler/platform cells. Do not install a callable extension header
# or export its symbols from the legacy Qt5/qmake or other SDK builds.
if(HYREMOTE_QT_MAJOR STREQUAL "6" AND HYREMOTE_QT_VERSION VERSION_GREATER_EQUAL "6.8"
   AND CMAKE_SIZEOF_VOID_P EQUAL 8
   AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|x64)$"
   AND ((WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC") OR
        (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")))
    target_compile_definitions(hyremote-remoteaccess PRIVATE HYREMOTE_ENABLE_LINKED_CONTROL_SDK_V1=1)
    install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/include/HyRemote/RemoteAccessControlV1.h"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/HyRemote")
endif()

if(HYREMOTE_BUILD_TESTS)
    add_subdirectory(tests)
endif()
