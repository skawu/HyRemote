cmake_minimum_required(VERSION 3.21)
project(HyRemoteInstalledControlAbi LANGUAGES C)
include(GNUInstallDirs)

# The consumer has deliberately no Qt, HyRemote C++ package or runtime link.
if(NOT IS_ABSOLUTE "${HYREMOTE_CONTROL_ABI_INCLUDE}" OR
   NOT EXISTS "${HYREMOTE_CONTROL_ABI_INCLUDE}/HyRemote/hycontrolabi_v1.h")
    message(FATAL_ERROR "An explicit installed Control ABI include directory is required")
endif()

add_executable(hyremote-installed-control-abi-consumer hycontrolabiconsumer.c)
set_target_properties(hyremote-installed-control-abi-consumer PROPERTIES
    C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
target_include_directories(hyremote-installed-control-abi-consumer PRIVATE
    "${HYREMOTE_CONTROL_ABI_INCLUDE}")
install(TARGETS hyremote-installed-control-abi-consumer
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

# P02c: separate normal-installed SDK application; the original C-only
# consumer remains Qt-free and unchanged unless explicitly selected.
option(HYREMOTE_LINKED_CONTROL_CONSUMER "Build independent x64 linked control consumer" OFF)
if(HYREMOTE_LINKED_CONTROL_CONSUMER)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
       NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64|x64)$" OR
       NOT ((WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "MSVC") OR
            (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_C_COMPILER_ID STREQUAL "GNU")))
        message(FATAL_ERROR "P02c linked consumer requires Linux GCC x64 or Windows MSVC x64")
    endif()
    enable_language(CXX)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL CMAKE_C_COMPILER_ID OR
       NOT CMAKE_CXX_COMPILER_VERSION STREQUAL CMAKE_C_COMPILER_VERSION)
        message(FATAL_ERROR "P02c requires the same actual C/C++ compiler ABI")
    endif()
    find_package(HyRemote CONFIG REQUIRED)
    if(NOT HyRemote_QT_MAJOR STREQUAL "6")
        message(FATAL_ERROR "P02c requires an installed Qt6 HyRemote SDK")
    endif()
    if(WIN32)
        # The existing Windows first-target qualification is exact Qt6.8.3;
        # the SDK additionally validates the actual consumer/compiler tags.
        find_package(Qt6 6.8.3 EXACT REQUIRED COMPONENTS Widgets)
        if(NOT Qt6Core_VERSION VERSION_EQUAL "6.8.3")
            message(FATAL_ERROR "Windows P02c requires the actual Qt6.8.3 Kit")
        endif()
    else()
        find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
    endif()
    find_package(Threads REQUIRED)
    add_library(hyremote-linked-provider STATIC hycontrolprovider.c)
    set_target_properties(hyremote-linked-provider PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    if(WIN32)
        target_compile_options(hyremote-linked-provider PRIVATE /std:c11)
    endif()
    target_include_directories(hyremote-linked-provider PRIVATE "${HYREMOTE_CONTROL_ABI_INCLUDE}")
    target_link_libraries(hyremote-linked-provider PRIVATE Threads::Threads)
    add_executable(hyremote-linked-control-consumer hycontrolhost.cpp)
    target_compile_features(hyremote-linked-control-consumer PRIVATE cxx_std_17)
    target_link_libraries(hyremote-linked-control-consumer PRIVATE
        HyRemote::RemoteAccess Qt6::Widgets hyremote-linked-provider Threads::Threads)
endif()
