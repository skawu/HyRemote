include_guard(GLOBAL)
# Both source and installed acquisition use exactly one typed, canonical
# cache profile; a normal variable or differently typed cache cannot shadow it.
option(HYREMOTE_QPA_QUALIFY_6121 "Internal A0 qualification only: official Linux Qt6.12.1 qxcb" OFF)
function(_hyremote_a0_validate_profile)
    get_property(_hyremote_a0_type CACHE HYREMOTE_QPA_QUALIFY_6121 PROPERTY TYPE)
    get_property(_hyremote_a0_value CACHE HYREMOTE_QPA_QUALIFY_6121 PROPERTY VALUE)
    if(NOT _hyremote_a0_type STREQUAL "BOOL" OR NOT _hyremote_a0_value MATCHES "^(ON|OFF)$"
       OR NOT "${HYREMOTE_QPA_QUALIFY_6121}" STREQUAL "${_hyremote_a0_value}")
        message(FATAL_ERROR "A0 profile must be a canonical BOOL cache value ON or OFF; no shadow or alternate type")
    endif()
endfunction()
_hyremote_a0_validate_profile()


# Internal, exact official Linux qualification only. A version string alone
# cannot authorize the private ABI, even for an identically named relocated Kit.
function(_hyremote_a0_release_location target out)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "A0 requires the actual Qt imported target ${target}")
    endif()
    get_target_property(_imported "${target}" IMPORTED)
    if(NOT _imported)
        message(FATAL_ERROR "A0 requires imported Qt payload ${target}")
    endif()
    get_target_property(_mapped "${target}" MAP_IMPORTED_CONFIG_RELEASE)
    set(_locations "")
    if(_mapped)
        foreach(_config IN LISTS _mapped)
            string(TOUPPER "${_config}" _config)
            if(_config STREQUAL "")
                get_target_property(_loc "${target}" IMPORTED_LOCATION)
            else()
                get_target_property(_loc "${target}" "IMPORTED_LOCATION_${_config}")
            endif()
            if(_loc)
                list(APPEND _locations "${_loc}")
            endif()
        endforeach()
    else()
        get_target_property(_loc "${target}" IMPORTED_LOCATION_RELEASE)
        if(_loc)
            list(APPEND _locations "${_loc}")
        else()
            get_target_property(_loc "${target}" IMPORTED_LOCATION)
            if(_loc)
                list(APPEND _locations "${_loc}")
            else()
                get_target_property(_configs "${target}" IMPORTED_CONFIGURATIONS)
                foreach(_config IN LISTS _configs)
                    string(TOUPPER "${_config}" _config)
                    get_target_property(_loc "${target}" "IMPORTED_LOCATION_${_config}")
                    if(_loc)
                        list(APPEND _locations "${_loc}")
                    endif()
                endforeach()
            endif()
        endif()
    endif()
    list(REMOVE_DUPLICATES _locations)
    list(LENGTH _locations _count)
    if(NOT _count EQUAL 1)
        message(FATAL_ERROR "A0 cannot establish a single Release imported location for ${target}")
    endif()
    list(GET _locations 0 _location)
    if(NOT IS_ABSOLUTE "${_location}" OR NOT EXISTS "${_location}")
        message(FATAL_ERROR "A0 imported payload is missing: ${target}")
    endif()
    file(REAL_PATH "${_location}" _file)
    set(${out} "${_file}" PARENT_SCOPE)
endfunction()

function(_hyremote_qpa_a0_verify out)
    _hyremote_a0_validate_profile()
    get_property(_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$"
       OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CROSSCOMPILING
       OR _multi OR NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "A0 is qualification-only: native Linux x86_64 GCC single-config Release")
    endif()
    if(NOT Qt6Core_VERSION STREQUAL "6.12.1")
        message(FATAL_ERROR "A0 requires exact Qt 6.12.1 Core; got ${Qt6Core_VERSION}")
    endif()
    find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Core Gui Widgets Quick XcbQpaPrivate Network Qml OpenGL QmlModels QmlMeta QmlWorkerScript DBus)
    if(NOT TARGET Qt6::QXcbIntegrationPlugin)
        find_package(Qt6QXcbIntegrationPlugin REQUIRED PATHS "${Qt6Gui_DIR}" NO_DEFAULT_PATH)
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
        message(FATAL_ERROR "A0 requires an explicit CMAKE_PREFIX_PATH naming the actual Qt Kit")
    endif()
    # Approved official Linux x86_64 archive provenance:
    # QtBase SHA256 4d788ab11c38af56f0d6fead23cf6e133e5fb9c8c31ffe41bfc1df2a21c1dc39
    # QtDeclarative f1099a9debf5c610ea4d59504dda85b62536febc62e68f47e47cb65c870f08d5
    # ICU 5e2f2e0016e4c3264a2eb38073e65f4a39b7aea8d48424e205551b3ac44c5937
    # Fixed approved archived official QtBase/Declarative/ICU identity. The
    # fingerprint is derived from the actual imported targets, not a caller's
    # arbitrary expected-version or path assertion.
    # The verified installed E4 closure must include the Runtime's actual
    # QtQuick transitive dependencies too; otherwise a distro Qt can satisfy
    # the same SONAME and silently mix the private ABI.
    set(_targets Core Gui Widgets Quick XcbQpaPrivate QXcbIntegrationPlugin
        Network Qml OpenGL QmlModels QmlMeta QmlWorkerScript DBus)
    set(_approved
        c18d2792c2317835f47d54356e43fd0233df81a2b2f3db106b4578cd699704f8
        9e9451a49d3b41f23025c4bcdbe111846fed33ad51a9f41a5d145afd372191cb
        93ad52efccbab5233a6f58775dd13993e5ababd210783c1f038e6b6194c875fa
        3f46d0c753bd211ef3209a72aff4d95169ecb561668aafeb1050270c36242d6d
        293e7789d489b28384840418a58f779d50a436fd9ce0efbbf326c1cf850ebe13
        eed31ddbb0b43e3715f797aa5024d57edfa9c9438f6080a9a24e51a8586146f5
        fb0df8691ba381c46ede98d0721d1a7b63716e11194f48dd6aac46e0abe9b739
        3b449c1eefd3a82e745c5c122b847f86182ef2d2e4202ee37227f6b43fda646f
        212d3cf4a47e142666627e1562ef02bbd42ed94a58eb32f18473db5a4c7d8274
        e318b9e3553fff5dcaafee260b41043c1573131a9499494d3aae868ca68dfbb1
        02b3006b41204b95a7e83f255906fbc509b965011994ef8b392edc670ffa2476
        cb18a9da49d6ef2deb61ec794f860e4c23dfcc78e63faf15171711ed190aef52
        27a78ce8fae006286f04aa9506fb173c700286e0d8a79f7aa62475256f34d26c)
    set(_digests "")
    set(_runtime_paths "")
    foreach(_i RANGE 0 12)
        list(GET _targets ${_i} _module)
        list(GET _approved ${_i} _expected)
        _hyremote_a0_release_location("Qt6::${_module}" _file)
        cmake_path(IS_PREFIX _kit "${_file}" NORMALIZE _same_kit)
        if(NOT _same_kit)
            message(FATAL_ERROR "A0 rejects foreign Qt payload for ${_module}")
        endif()
        file(SHA256 "${_file}" _hash)
        if(NOT _hash STREQUAL _expected)
            message(FATAL_ERROR "A0 rejects unqualified Qt binary identity for ${_module}")
        endif()
        list(APPEND _digests "${_module}=${_hash}")
        if(NOT _module STREQUAL "QXcbIntegrationPlugin")
            set(_soname_module "${_module}")
            if(_module STREQUAL "XcbQpaPrivate")
                set(_soname_module XcbQpa)
            endif()
            get_filename_component(_parent "${_file}" DIRECTORY)
            set(_soname "${_parent}/libQt6${_soname_module}.so.6")
            if(NOT EXISTS "${_soname}")
                message(FATAL_ERROR "A0 actual Qt SONAME missing: ${_module}")
            endif()
            file(REAL_PATH "${_soname}" _resolved_soname)
            if(NOT _resolved_soname STREQUAL _file)
                message(FATAL_ERROR "A0 Qt imported payload and SONAME differ: ${_module}")
            endif()
            list(APPEND _runtime_paths "${_soname}")
        endif()
    endforeach()
    # The approved official ICU archive lives at the Kit root, not lib/.
    # Include those actual runtime dependencies in the package identity and
    # expose configure-local paths only to the internal deployment generator.
    set(_icu_names libicudata.so.73 libicui18n.so.73 libicuuc.so.73)
    set(_icu_approved
        4f182a855296cf96d39f75c9028b12765a78fe6afff3d3781d633110525b7a8b
        a18e48266e59efff3ec872d9dc5cc99b776e180b8ede57269d354e6bc6595778
        b76380b2c15c8ff8b3c94576ac98b40d34fc0a091db4a89324d72e271c7699f0)
    set(_icu_paths "")
    foreach(_i RANGE 0 2)
        list(GET _icu_names ${_i} _name)
        list(GET _icu_approved ${_i} _expected)
        set(_path "${_kit}/${_name}")
        if(NOT EXISTS "${_path}")
            message(FATAL_ERROR "A0 official ICU dependency missing: ${_name}")
        endif()
        file(REAL_PATH "${_path}" _file)
        cmake_path(IS_PREFIX _kit "${_file}" NORMALIZE _same_kit)
        file(SHA256 "${_file}" _hash)
        if(NOT _same_kit OR NOT _hash STREQUAL _expected)
            message(FATAL_ERROR "A0 rejects unqualified ICU runtime identity: ${_name}")
        endif()
        list(APPEND _digests "${_name}=${_hash}")
        list(APPEND _icu_paths "${_path}")
    endforeach()
    list(JOIN _digests "," _fingerprint)
    set(${out} "${_fingerprint}" PARENT_SCOPE)
    if(ARGC GREATER 1)
        set(${ARGV1} "${_runtime_paths};${_icu_paths}" PARENT_SCOPE)
    endif()
endfunction()
