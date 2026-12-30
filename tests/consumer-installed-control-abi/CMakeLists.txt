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
option(HYREMOTE_LINKED_CONTROL_CONSUMER "Build independent Linux linked control consumer" OFF)
if(HYREMOTE_LINKED_CONTROL_CONSUMER)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_C_COMPILER_ID STREQUAL "GNU")
        message(FATAL_ERROR "P02c linked consumer qualification currently Linux/GCC only")
    endif()
    enable_language(CXX)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL CMAKE_C_COMPILER_ID OR
       NOT CMAKE_CXX_COMPILER_VERSION STREQUAL CMAKE_C_COMPILER_VERSION)
        message(FATAL_ERROR "P02c requires the same actual C/C++ compiler ABI")
    endif()
    find_package(HyRemote CONFIG REQUIRED)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
    find_package(Threads REQUIRED)
    add_library(hyremote-linked-provider STATIC hycontrolprovider.c)
    set_target_properties(hyremote-linked-provider PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
    target_include_directories(hyremote-linked-provider PRIVATE "${HYREMOTE_CONTROL_ABI_INCLUDE}")
    target_link_libraries(hyremote-linked-provider PRIVATE Threads::Threads)
    add_executable(hyremote-linked-control-consumer hycontrolhost.cpp)
    target_compile_features(hyremote-linked-control-consumer PRIVATE cxx_std_17)
    target_link_libraries(hyremote-linked-control-consumer PRIVATE
        HyRemote::RemoteAccess Qt6::Widgets hyremote-linked-provider Threads::Threads)
endif()
