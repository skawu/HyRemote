include_guard(GLOBAL)
# Windows A1 is a separate exact, qualification-only profile. It does not
# grant the Linux A0 profile or the existing Qt 6.8.3 production route.
option(HYREMOTE_QPA_QUALIFY_6121_WINDOWS "Internal A1 qualification only: official Windows Qt6.12.1 qwindows" OFF)
function(_hyremote_a1_validate_profile)
    get_property(_type CACHE HYREMOTE_QPA_QUALIFY_6121_WINDOWS PROPERTY TYPE)
    get_property(_value CACHE HYREMOTE_QPA_QUALIFY_6121_WINDOWS PROPERTY VALUE)
    if(NOT _type STREQUAL "BOOL" OR NOT _value MATCHES "^(ON|OFF)$"
       OR NOT "${HYREMOTE_QPA_QUALIFY_6121_WINDOWS}" STREQUAL "${_value}")
        message(FATAL_ERROR "A1 profile requires one canonical BOOL ON or OFF; no shadow or alternate type")
    endif()
    if(HYREMOTE_QPA_QUALIFY_6121_WINDOWS AND HYREMOTE_QPA_QUALIFY_6121)
        message(FATAL_ERROR "A0 Linux and A1 Windows QPA qualification profiles are mutually exclusive")
    endif()
endfunction()
_hyremote_a1_validate_profile()

function(_hyremote_a1_hash_file kit path expected out)
    if(NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
        message(FATAL_ERROR "A1 expected Kit payload missing: ${path}")
    endif()
    file(REAL_PATH "${path}" _real)
    cmake_path(IS_PREFIX kit "${_real}" NORMALIZE _inside)
    file(SHA256 "${_real}" _actual)
    if(NOT _inside OR NOT _actual STREQUAL expected)
        message(FATAL_ERROR "A1 rejects foreign or changed Qt Kit payload: ${path}")
    endif()
    set(${out} "${_real}" PARENT_SCOPE)
endfunction()

function(_hyremote_a1_verify out)
    _hyremote_a1_validate_profile()
    get_property(_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Windows" OR NOT MSVC
       OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "MSVC"
       OR (CMAKE_C_COMPILER_LOADED AND (NOT CMAKE_C_COMPILER_ID STREQUAL "MSVC"
           OR NOT CMAKE_C_COMPILER_VERSION STREQUAL CMAKE_CXX_COMPILER_VERSION))
       OR NOT MSVC_TOOLSET_VERSION STREQUAL "143" OR NOT CMAKE_CXX_COMPILER_VERSION MATCHES "^19[.]44[.]"
       OR CMAKE_CROSSCOMPILING
       OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64)$"
       OR _multi OR NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "A1 requires native Windows x64 MSVC single-config Release")
    endif()
    find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Core Gui Widgets Quick Network
        Qml OpenGL QmlModels QmlMeta QmlWorkerScript DBus CorePrivate GuiPrivate QuickPrivate)
    if(NOT TARGET Qt6::QWindowsIntegrationPlugin)
        find_package(Qt6QWindowsIntegrationPlugin REQUIRED PATHS "${Qt6Gui_DIR}" NO_DEFAULT_PATH)
    endif()
    file(REAL_PATH "${Qt6_DIR}/../../.." _kit)
    set(_explicit FALSE)
    foreach(_prefix IN LISTS CMAKE_PREFIX_PATH)
        if(IS_DIRECTORY "${_prefix}")
            file(REAL_PATH "${_prefix}" _candidate)
            if(_candidate STREQUAL _kit)
                set(_explicit TRUE)
            endif()
        endif()
    endforeach()
    if(NOT _explicit)
        message(FATAL_ERROR "A1 requires explicit CMAKE_PREFIX_PATH naming the actual official Qt Kit")
    endif()
    # Official MSVC2022 x64 QtBase/QtDeclarative archive SHA256:
    # 7e96dac9569f350c4e328be9f4a53ed18175ebfeec3e997cdd16832582ceb71e
    # 00e0c3b59893fdb19379a50d695a795ba0264c5038c99b6f291f5b42752ebbe1
    # Qt's PE import closure refers to Windows' system ICU, not a Kit ICU DLL.
    set(_modules Core Gui Widgets Quick Network Qml OpenGL QmlModels QmlMeta QmlWorkerScript DBus)
    set(_dll_hashes
        3b803976495efa3f9e53b95d1dbdeec78504d6a6c9136665f119f8c6f37602a2
        b78e2fd6e66abe4965cec8fe5d70b386aa5e54fc703b248176bc153d8b6c947f
        6bad5cb160b00467e2e41f30312509bc148dae259cbf4d7050ed62464f899aa9
        f85658739078bee02de20ce515bc905741da0b0d1ca9bcd3586cb4f3c520a207
        33a483d772f327303c6992da5c4e6fa36d77f4f72e1d144ba1388e5fa07b2dcf
        d8597781b867360372aa10521c729b76cef00ff66d8a84a1bd6995562f0c898e
        2d27ed200708de661376a1a143528500e8d2e2a3e693339dfa747badf9149c34
        696f65db3e7c35fd3237e517f163a3239f08dad3dcc2d2e967903aad673e90c6
        1b04f164702e0011e4959fb756aaf80120ca78c83840d54c36ccb8e273443d1e
        caf27d33c5dd9610f2e8cee2c00118ff2975187482887fa1970f41f5d3ef1997
        cf311c0e60b86476f940a30eb15989a3a06ca1f9acedfbe43eccf7508cad8c92
    )
    set(_implib_hashes
        0acef9905ea3724d815ed43fac2a3f87413779e9430a7fef64a4e0e996d96966
        4f47c97bf2b3abee7b1db630cccf9eed7993d0614480bb79b88f0e34e7ef229f
        1c5c5fb23ebcd6f3cc0dcb3aab042bcf74882f5b581f7cd1ca712c84a5ddcae1
        9453b4dfa842814f384ed427932732025aa06a774f7ef203cf0b8154cb1a34e5
        34e1ad27c9676c679d2fc4476097166f8be827c16bc33675840f637a2834a37c
        adcbcc2734c5c03177f678b15b0e768d8bee7bce4849418d57fa9b5e695f4af0
        d08b9ee2ab38886a9676851f7f84a4997d216d4d18d6575ba32eafe1b1d6b263
        6d3ae2833c43a85c959ca94ae1c3d1ec95eb2f363a21e49ff59c350e93505d7a
        26907f3419488d1bba875be5476d906403bdaffc57f07bbe4cc7f6bf0e67ba37
        360e68af0c56417537d8309e638e070066f8c6c19355134f3f6726889fcea222
        739a343dd366adb373e597a67a14348434868784562b364381062d75f5e5fe9f
    )
    set(_official_map "Release;RelWithDebInfo;MinSizeRel;None;NoConfig;")
    set(_official_map_no_trailing "Release;RelWithDebInfo;MinSizeRel;None;NoConfig")
    set(_runtime_paths "")
    set(_digests "A1-Windows-MSVC-x64" "Compiler=${CMAKE_CXX_COMPILER_VERSION}")
    foreach(_i RANGE 0 10)
        list(GET _modules ${_i} _module)
        list(GET _dll_hashes ${_i} _dll_expected)
        list(GET _implib_hashes ${_i} _implib_expected)
        set(_target "Qt6::${_module}")
        if(NOT TARGET "${_target}")
            message(FATAL_ERROR "A1 expected imported Qt target ${_target}")
        endif()
        get_target_property(_imported "${_target}" IMPORTED)
        get_target_property(_public_includes "${_target}" INTERFACE_INCLUDE_DIRECTORIES)
        if(NOT "${_public_includes}" STREQUAL "${_kit}/include/Qt${_module};${_kit}/include")
            message(FATAL_ERROR "A1 public target has missing or foreign include paths: ${_module}")
        endif()
        get_target_property(_map "${_target}" MAP_IMPORTED_CONFIG_RELEASE)
        if(NOT _imported OR (_map AND NOT _map STREQUAL _official_map AND NOT _map STREQUAL _official_map_no_trailing AND NOT _map MATCHES "^(RelWithDebInfo|RELWITHDEBINFO)$"))
            message(FATAL_ERROR "A1 rejects foreign Release configuration mapping for ${_target}")
        endif()
        # Official Windows Qt release payload is exported as RelWithDebInfo;
        # select it explicitly instead of CMake's arbitrary Debug fallback.
        set_property(TARGET "${_target}" PROPERTY MAP_IMPORTED_CONFIG_RELEASE RelWithDebInfo)
        get_target_property(_dll "${_target}" IMPORTED_LOCATION_RELWITHDEBINFO)
        get_target_property(_implib "${_target}" IMPORTED_IMPLIB_RELWITHDEBINFO)
        _hyremote_a1_hash_file("${_kit}" "${_dll}" "${_dll_expected}" _dll_real)
        _hyremote_a1_hash_file("${_kit}" "${_implib}" "${_implib_expected}" _implib_real)
        list(APPEND _runtime_paths "${_dll_real}")
        list(APPEND _digests "${_module}=${_dll_expected}" "${_module}.lib=${_implib_expected}")
    endforeach()
    set(_native_target Qt6::QWindowsIntegrationPlugin)
    get_target_property(_imported "${_native_target}" IMPORTED)
    get_target_property(_map "${_native_target}" MAP_IMPORTED_CONFIG_RELEASE)
    if(NOT _imported OR (_map AND NOT _map STREQUAL _official_map AND NOT _map STREQUAL _official_map_no_trailing AND NOT _map MATCHES "^(RelWithDebInfo|RELWITHDEBINFO)$"))
        message(FATAL_ERROR "A1 rejects foreign qwindows Release mapping")
    endif()
    set_property(TARGET "${_native_target}" PROPERTY MAP_IMPORTED_CONFIG_RELEASE RelWithDebInfo)
    get_target_property(_native "${_native_target}" IMPORTED_LOCATION_RELWITHDEBINFO)
    set(_native_expected e6c4a38afdee49baffd207ccd7001bd409141f2c61a3798720350630ae5400ee)
    _hyremote_a1_hash_file("${_kit}" "${_native}" "${_native_expected}" _native_real)
    list(APPEND _digests "QWindowsIntegrationPlugin=${_native_expected}")
    # Fingerprint the complete versioned private-header trees, rather than
    # trusting the version text or a single representative header. The
    # imported targets must use those exact versioned include directories.
    set(_private_modules Core Gui Quick)
    set(_private_hashes
        ff9aa6eedddbc1f2967aaf644e5754b44bbd159b81b188fbf41e39dff3cd9bd5
        560eedf20424f3d479da29c7ef7ebce6448d4949d922796b023240c6f0721fc2
        854ce94ef6f13bf5fac55ab0ecb3a9c42111a1c887991cb49ecfae1369d27356
    )
    foreach(_i RANGE 0 2)
        list(GET _private_modules ${_i} _module)
        list(GET _private_hashes ${_i} _expected)
        get_target_property(_includes "Qt6::${_module}Private" INTERFACE_INCLUDE_DIRECTORIES)
        set(_root "${_kit}/include/Qt${_module}/6.12.1")
        set(_expected_includes
            "$<$<BOOL:$<TARGET_PROPERTY:Qt6::${_module},_qt_module_has_private_headers>>:>"
            "$<$<BOOL:$<TARGET_PROPERTY:Qt6::${_module},_qt_module_has_private_headers>>:>"
            "$<$<BOOL:$<TARGET_PROPERTY:Qt6::${_module},_qt_module_has_private_headers>>:${_root}>"
            "$<$<BOOL:$<TARGET_PROPERTY:Qt6::${_module},_qt_module_has_private_headers>>:${_root}/Qt${_module}>")
        if(NOT "${_includes}" STREQUAL "${_expected_includes}")
            message(FATAL_ERROR "A1 private target has missing or foreign include paths: ${_module}")
        endif()
        file(GLOB_RECURSE _files LIST_DIRECTORIES FALSE RELATIVE "${_root}" "${_root}/*")
        list(SORT _files)
        set(_manifest "")
        foreach(_file IN LISTS _files)
            file(REAL_PATH "${_root}/${_file}" _real)
            cmake_path(IS_PREFIX _kit "${_real}" NORMALIZE _inside)
            if(NOT _inside)
                message(FATAL_ERROR "A1 foreign private header ${_file}")
            endif()
            file(SHA256 "${_real}" _hash)
            string(APPEND _manifest "${_file}=${_hash}\n")
        endforeach()
        string(SHA256 _actual "${_manifest}")
        if(NOT _actual STREQUAL _expected)
            message(FATAL_ERROR "A1 changed or incomplete private headers: ${_module}")
        endif()
        list(APPEND _digests "${_module}Private=${_expected}")
    endforeach()
    list(JOIN _digests "," _fingerprint)
    set(${out} "${_fingerprint}" PARENT_SCOPE)
    if(ARGC GREATER 1)
        set(${ARGV1} "${_runtime_paths}" PARENT_SCOPE)
    endif()
endfunction()
