cmake_minimum_required(VERSION 3.21)

project(HyRemoteQpaExistingAppExample LANGUAGES CXX)

include(GNUInstallDirs)

# In the repository the selected QPA frontend should deploy by default.
# Standalone native learning builds are Qt-only unless explicitly requested.
if(TARGET hyremote-qpa-platform)
    set(_qpa_deploy_default ON)
else()
    set(_qpa_deploy_default OFF)
endif()
option(HYREMOTE_EXAMPLE_DEPLOY_QPA
    "Deploy this ordinary Qt application using the installed/source QPA package"
    ${_qpa_deploy_default})
option(HYREMOTE_QPA_QUALIFY_6121 "Internal A0 qualification-only Linux Qt6.12.1" OFF)
option(HYREMOTE_QPA_QUALIFY_6121_WINDOWS "Internal A1 qualification-only Windows Qt6.12.1" OFF)
foreach(_profile IN ITEMS HYREMOTE_QPA_QUALIFY_6121 HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
    get_property(_type CACHE ${_profile} PROPERTY TYPE)
    get_property(_value CACHE ${_profile} PROPERTY VALUE)
    if(NOT _type STREQUAL "BOOL" OR NOT _value MATCHES "^(ON|OFF)$"
       OR NOT "${${_profile}}" STREQUAL "${_value}")
        message(FATAL_ERROR "QPA example profile ${_profile} must be a canonical BOOL ON or OFF")
    endif()
endforeach()
if(HYREMOTE_QPA_QUALIFY_6121 AND HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
    message(FATAL_ERROR "QPA example requires exactly one qualification profile")
endif()
set(_qpa_qualification OFF)
set(_qpa_example_qt_version "6.8.3")
if(HYREMOTE_QPA_QUALIFY_6121 OR HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
    set(_qpa_qualification ON)
    set(_qpa_example_qt_version "6.12.1")
    if(NOT HYREMOTE_EXAMPLE_DEPLOY_QPA)
        message(FATAL_ERROR "QPA qualification example requires HYREMOTE_EXAMPLE_DEPLOY_QPA=ON")
    endif()
    if((HYREMOTE_QPA_QUALIFY_6121 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
       OR (HYREMOTE_QPA_QUALIFY_6121_WINDOWS AND NOT CMAKE_SYSTEM_NAME STREQUAL "Windows"))
        message(FATAL_ERROR "QPA example qualification profile does not match the target OS")
    endif()
endif()
find_package(Qt6 ${_qpa_example_qt_version} EXACT REQUIRED COMPONENTS Widgets)

# Resolve the selected package BEFORE inspecting installed QPA metadata.
# Explicit deployment must never silently fall back to a native-only build.
if(HYREMOTE_EXAMPLE_DEPLOY_QPA AND NOT TARGET hyremote-qpa-platform)
    find_package(HyRemote CONFIG REQUIRED)
    if(NOT HyRemote_QPA_AVAILABLE)
        message(FATAL_ERROR "Selected HyRemote SDK does not provide the QPA payload")
    endif()
    if(_qpa_qualification)
        if(NOT HyRemote_QPA_QUALIFICATION_ONLY
           OR NOT HyRemote_QPA_QT_VERSION STREQUAL "6.12.1"
           OR NOT HyRemote_QPA_QUALIFICATION_FINGERPRINT)
            message(FATAL_ERROR "QPA qualification example requires the exact qualification-only SDK metadata")
        endif()
    elseif(HyRemote_QPA_QUALIFICATION_ONLY OR NOT HyRemote_QPA_QT_VERSION STREQUAL "6.8.3")
        message(FATAL_ERROR "Normal QPA example requires the normal exact Qt 6.8.3 SDK")
    endif()
endif()

add_executable(hyremote-qpa-proxy-existing-app
    main.cpp
    ../../hyremotebranding.cpp
    ../../../logo/hyremote-branding.qrc
)

# Ensure the canonical Qt logo .qrc is compiled into the application, including standalone GUI builds.
set_target_properties(hyremote-qpa-proxy-existing-app PROPERTIES AUTORCC ON)
# #241: the native Windows file icon is separate acceptance from the Qt window icon.
if(WIN32 AND EXISTS "${CMAKE_CURRENT_LIST_DIR}/../../../logo/hyremote-app-icon.rc")
    target_sources(hyremote-qpa-proxy-existing-app PRIVATE
        "${CMAKE_CURRENT_LIST_DIR}/../../../logo/hyremote-app-icon.rc")
endif()
target_compile_features(hyremote-qpa-proxy-existing-app PRIVATE cxx_std_17)
target_link_libraries(hyremote-qpa-proxy-existing-app PRIVATE Qt6::Widgets)

# The application is installed unconditionally, and the target above stays Qt-only: it links no HyRemote target and
# includes no HyRemote header, in a repository build and in an installed SDK alike. HyRemote is consulted below for
# package-owned deployment metadata only.
install(TARGETS hyremote-qpa-proxy-existing-app
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    BUNDLE DESTINATION .
)

if(HYREMOTE_EXAMPLE_DEPLOY_QPA)
    if(NOT COMMAND hyremote_deploy)
        message(FATAL_ERROR "QPA deployment helper is unavailable")
    endif()
    # The existing production helper checks the exact imported Kit fingerprint
    # and payload closure; the learning example does not weaken or bypass it.
    hyremote_deploy(TARGET hyremote-qpa-proxy-existing-app QPA)
    message(STATUS "  hyremote-qpa-proxy-existing-app: QPA deployment enabled (Qt ${_qpa_example_qt_version}, qualification-only=${_qpa_qualification})")
else()
    message(STATUS "  hyremote-qpa-proxy-existing-app: native-only Qt learning build (explicitly no QPA deployment)")
endif()
