cmake_minimum_required(VERSION 3.21)
project(HyRemoteInstalledSessionAbi LANGUAGES C CXX)
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
   NOT ((WIN32 AND CMAKE_C_COMPILER_ID STREQUAL "MSVC") OR
        (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_C_COMPILER_ID STREQUAL "GNU")) OR
   NOT CMAKE_C_COMPILER_ID STREQUAL CMAKE_CXX_COMPILER_ID OR
   NOT CMAKE_C_COMPILER_VERSION STREQUAL CMAKE_CXX_COMPILER_VERSION)
    message(FATAL_ERROR "P03a requires actual matching x64 C/C++ candidate ABI")
endif()
find_package(HyRemote CONFIG REQUIRED)
if(NOT HyRemote_QT_MAJOR STREQUAL "6" OR NOT IS_ABSOLUTE "${HYREMOTE_SESSION_ABI_INCLUDE}" OR
   NOT EXISTS "${HYREMOTE_SESSION_ABI_INCLUDE}/HyRemote/hysessionabi_v1.h")
    message(FATAL_ERROR "P03a requires actual installed Qt6 SDK and installed public Session ABI")
endif()
if(WIN32)
    find_package(Qt6 6.8.3 EXACT REQUIRED COMPONENTS Widgets)
else()
    find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
endif()
add_library(hyremote-p03a-provider STATIC hysessionprovider.c)
set_target_properties(hyremote-p03a-provider PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED YES C_EXTENSIONS NO)
if(WIN32)
    target_compile_options(hyremote-p03a-provider PRIVATE /std:c11)
endif()
target_include_directories(hyremote-p03a-provider PRIVATE "${HYREMOTE_SESSION_ABI_INCLUDE}")
add_executable(hyremote-p03a-consumer hysessionhost.cpp)
target_compile_features(hyremote-p03a-consumer PRIVATE cxx_std_17)
target_link_libraries(hyremote-p03a-consumer PRIVATE HyRemote::RemoteAccess Qt6::Widgets hyremote-p03a-provider)
