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
