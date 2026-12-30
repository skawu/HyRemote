include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HyRemoteQpaA0.cmake")

# Internal development qualification; not a Supported route or a public
# frontend. The installed verifier deliberately requires no private headers.
option(HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX "A2a internal Linux Qt6.12.1 GL PBO qualification" OFF)
function(_hyremote_a2_validate_selector)
    get_property(_type CACHE HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX PROPERTY TYPE)
    get_property(_value CACHE HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX PROPERTY VALUE)
    if(NOT _type STREQUAL "BOOL" OR NOT _value MATCHES "^(ON|OFF)$"
       OR NOT "${HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX}" STREQUAL "${_value}")
        message(FATAL_ERROR "A2a requires canonical BOOL ON/OFF, no shadow or alternate type")
    endif()
endfunction()
_hyremote_a2_validate_selector()

function(_hyremote_a2_check_kit out kit name expected)
    if(NOT EXISTS "${name}")
        message(FATAL_ERROR "A2a required official Kit payload missing: ${name}")
    endif()
    file(REAL_PATH "${name}" _real)
    cmake_path(IS_PREFIX kit "${_real}" NORMALIZE _same)
    file(SHA256 "${_real}" _hash)
    if(NOT _same OR NOT _hash STREQUAL expected)
        message(FATAL_ERROR "A2a foreign or unqualified Kit payload: ${name}")
    endif()
    set(${out} "${_real}" PARENT_SCOPE)
endfunction()

function(_hyremote_a2_verify_public out)
    get_property(_multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$"
       OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CROSSCOMPILING
       OR _multi OR NOT CMAKE_BUILD_TYPE STREQUAL "Release")
        message(FATAL_ERROR "A2a is native Linux x86_64 GCC single-config Release qualification only")
    endif()
    find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Core Gui Widgets Quick Network Qml OpenGL QmlModels QmlMeta QmlWorkerScript DBus)
    if(NOT Qt6Core_VERSION STREQUAL "6.12.1")
        message(FATAL_ERROR "A2a requires exact Qt 6.12.1")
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
        message(FATAL_ERROR "A2a requires explicit CMAKE_PREFIX_PATH naming the actual Qt Kit")
    endif()
    # Same approved official QtBase/Declarative/ICU archives as A0.
    # Only actual Runtime dependencies, not the A0 QPA plugin.
    set(_mods Core Gui Widgets Quick Network Qml OpenGL QmlModels QmlMeta QmlWorkerScript DBus)
    set(_expected
        c18d2792c2317835f47d54356e43fd0233df81a2b2f3db106b4578cd699704f8
        9e9451a49d3b41f23025c4bcdbe111846fed33ad51a9f41a5d145afd372191cb
        93ad52efccbab5233a6f58775dd13993e5ababd210783c1f038e6b6194c875fa
        3f46d0c753bd211ef3209a72aff4d95169ecb561668aafeb1050270c36242d6d
        fb0df8691ba381c46ede98d0721d1a7b63716e11194f48dd6aac46e0abe9b739
        3b449c1eefd3a82e745c5c122b847f86182ef2d2e4202ee37227f6b43fda646f
        212d3cf4a47e142666627e1562ef02bbd42ed94a58eb32f18473db5a4c7d8274
        e318b9e3553fff5dcaafee260b41043c1573131a9499494d3aae868ca68dfbb1
        02b3006b41204b95a7e83f255906fbc509b965011994ef8b392edc670ffa2476
        cb18a9da49d6ef2deb61ec794f860e4c23dfcc78e63faf15171711ed190aef52
        27a78ce8fae006286f04aa9506fb173c700286e0d8a79f7aa62475256f34d26c
    )
    set(_digests "")
    foreach(_m _hash IN ZIP_LISTS _mods _expected)
        # A correct library hash alone does not authorize foreign public
        # package metadata or headers.
        file(REAL_PATH "${Qt6${_m}_DIR}" _package)
        if(NOT _package STREQUAL "${_kit}/lib/cmake/Qt6${_m}")
            message(FATAL_ERROR "A2a foreign public package: ${_m}")
        endif()
        get_target_property(_public_includes Qt6::${_m} INTERFACE_INCLUDE_DIRECTORIES)
        foreach(_inc IN LISTS _public_includes)
            if(NOT IS_DIRECTORY "${_inc}")
                message(FATAL_ERROR "A2a unresolved public include: ${_m}")
            endif()
            file(REAL_PATH "${_inc}" _include_real)
            cmake_path(IS_PREFIX _kit "${_include_real}" NORMALIZE _include_inside)
            if(NOT _include_inside)
                message(FATAL_ERROR "A2a foreign public include: ${_m}")
            endif()
        endforeach()
        _hyremote_a0_release_location("Qt6::${_m}" _file)
        _hyremote_a2_check_kit(_real "${_kit}" "${_file}" "${_hash}")
        _hyremote_a2_check_kit(_soname "${_kit}" "${_kit}/lib/libQt6${_m}.so.6" "${_hash}")
        if(NOT _soname STREQUAL _real)
            message(FATAL_ERROR "A2a imported Qt payload and runtime SONAME differ: ${_m}")
        endif()
        list(APPEND _digests "${_m}=${_hash}")
    endforeach()
    set(_icu_names libicudata.so.73 libicui18n.so.73 libicuuc.so.73)
    set(_icu_hashes
        4f182a855296cf96d39f75c9028b12765a78fe6afff3d3781d633110525b7a8b
        a18e48266e59efff3ec872d9dc5cc99b776e180b8ede57269d354e6bc6595778
        b76380b2c15c8ff8b3c94576ac98b40d34fc0a091db4a89324d72e271c7699f0
    )
    foreach(_name _hash IN ZIP_LISTS _icu_names _icu_hashes)
        _hyremote_a2_check_kit(_real "${_kit}" "${_kit}/${_name}" "${_hash}")
        list(APPEND _digests "${_name}=${_hash}")
    endforeach()
    list(JOIN _digests "
" _canonical)
    string(SHA256 _fingerprint "${_canonical}")
    set(${out} "${_fingerprint}" PARENT_SCOPE)
    if(ARGC GREATER 1)
        set(${ARGV1} "${_kit}" PARENT_SCOPE)
    endif()
endfunction()

function(_hyremote_a2_private_module kit m tree config targets links)
    if(NOT TARGET Qt6::${m}Private)
        message(FATAL_ERROR "A2a actual private target missing: ${m}")
    endif()
    get_target_property(_imported Qt6::${m}Private IMPORTED)
    get_target_property(_includes Qt6::${m}Private INTERFACE_INCLUDE_DIRECTORIES)
    get_target_property(_links Qt6::${m}Private INTERFACE_LINK_LIBRARIES)
    set(_base "${kit}/include/Qt${m}/6.12.1")
    set(_prefix "$<$<BOOL:$<TARGET_PROPERTY:Qt6::${m},_qt_module_has_private_headers>>:")
    set(_expected "${_prefix}>;${_prefix}>;${_prefix}${_base}>;${_prefix}${_base}/Qt${m}>")
    if(NOT _imported OR NOT _includes STREQUAL _expected OR NOT _links STREQUAL links)
        message(FATAL_ERROR "A2a foreign private include/link interface: ${m}")
    endif()
    get_target_property(_has_private Qt6::${m} _qt_module_has_private_headers)
    if(NOT _has_private)
        message(FATAL_ERROR "A2a private headers are disabled for ${m}")
    endif()
    set(_dir "${kit}/lib/cmake/Qt6${m}Private")
    file(REAL_PATH "${Qt6${m}Private_DIR}" _found)
    if(NOT _found STREQUAL _dir)
        message(FATAL_ERROR "A2a foreign private package: ${m}")
    endif()
    _hyremote_a2_check_kit(_real "${kit}" "${_dir}/Qt6${m}PrivateConfig.cmake" "${config}")
    _hyremote_a2_check_kit(_real "${kit}" "${_dir}/Qt6${m}PrivateTargets.cmake" "${targets}")
    file(GLOB_RECURSE _headers LIST_DIRECTORIES FALSE RELATIVE "${_base}" "${_base}/*")
    list(SORT _headers)
    set(_inventory "")
    foreach(_header IN LISTS _headers)
        if(IS_SYMLINK "${_base}/${_header}")
            message(FATAL_ERROR "A2a unexpected private header symlink: ${m}/${_header}")
        endif()
        file(REAL_PATH "${_base}/${_header}" _real)
        cmake_path(IS_PREFIX _base "${_real}" NORMALIZE _inside)
        if(NOT _inside)
            message(FATAL_ERROR "A2a foreign private header: ${m}/${_header}")
        endif()
        file(SHA256 "${_real}" _hash)
        string(APPEND _inventory "${_header}=${_hash}
")
    endforeach()
    string(SHA256 _actual "${_inventory}")
    if(NOT _actual STREQUAL tree)
        message(FATAL_ERROR "A2a unqualified complete private header identity: ${m}")
    endif()
endfunction()

function(_hyremote_a2_verify_source out)
    _hyremote_a2_validate_selector()
    if(NOT HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX OR NOT PROJECT_VERSION STREQUAL "0.0.0"
       OR NOT HYREMOTE_BUILD_REMOTE_ACCESS OR NOT HYREMOTE_BUILD_QUICK_ADAPTER
       OR HYREMOTE_QT_MAJOR STREQUAL "5" OR HYREMOTE_WITH_QPA_PROXY
       OR HYREMOTE_QPA_QUALIFY_6121 OR HYREMOTE_QPA_QUALIFY_6121_WINDOWS
       OR HYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING OR HYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE)
        message(FATAL_ERROR "A2a requires dedicated development Runtime/Quick profile; no QPA, D3D11, activity or Qt5")
    endif()
    get_property(_gl_type CACHE HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO PROPERTY TYPE)
    get_property(_gl_value CACHE HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO PROPERTY VALUE)
    if(NOT _gl_type MATCHES "^(BOOL|UNINITIALIZED)$" OR NOT _gl_value STREQUAL "ON"
       OR NOT "${HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO}" STREQUAL "ON")
        message(FATAL_ERROR "A2a requires explicit HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO=ON")
    endif()
    _hyremote_a2_verify_public(_public _kit)
    find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS CorePrivate GuiPrivate QuickPrivate)
    _hyremote_a2_private_module("${_kit}" Core
        a3e3afc38527a0013353dc8803ebea19c61650df7035de0e1c0252a66bfe2637
        b3c131a11c49febd5b0d52073d6987f506e27a3e48ed4e69eb16a3a38988d000
        da9a2de2748e3fbe7dfd9e102e3333b363a0d21e9f1cb3d8cd0c3f9cd3750a3d
        "Qt6::Core")
    _hyremote_a2_private_module("${_kit}" Gui
        ce9f2897b4aded830c97037a855495e3ee6040d8a3b34158e3ac2e2b63db167a
        60b300ecc351ebd22442be1626691d0e520939eaec8b4c0f5a1062c6d4f5229e
        9e6eb909ee475d0a69eb333aa22d4eb821e93d3466476ee48ec0744a56b3af51
        "Qt6::CorePrivate;Qt6::Gui;XKB::XKB")
    _hyremote_a2_private_module("${_kit}" Quick
        acfe9f24e08262ff7ba68a1728e2ab71477e617967cf13116743ba3c12817f9c
        9e0477bfd3885fac41574448846211d59c764f272b94772799654254d7098461
        56d8626406667e0fea181051725e5a26ee30fa6dee213997fac5a848b921cb5f
        "Qt6::CorePrivate;Qt6::GuiPrivate;Qt6::QmlModelsPrivate;Qt6::QmlPrivate;Qt6::QmlMetaPrivate;Qt6::Quick;Qt6::CorePrivate;Qt6::GuiPrivate;Qt6::QmlPrivate")
    _hyremote_a2_private_module("${_kit}" Qml
        37bdc436937a20af6c145b311ecb0b35ec9ec5cd52b17f921d43470f7f739da5
        e5a096e0802573e8d81d52a71f298babb73ba610dab4182adeaba6d37ee8452a
        5aa59f0fda8e671e57bd04ea1ab986db12d4fbe325ce1b6f67d9100a545ac992
        "Qt6::CorePrivate;Qt6::Qml")
    _hyremote_a2_private_module("${_kit}" QmlModels
        d6c3f9890ab8c8cb102fb424c8c0dd51e97b511fc4effeab9c96bc3c2c1a8f4c
        2a284731eea5fe0f8330e87c4ba9b540bb19f7cf568972b9560fca09cc01d6a8
        6e249d1178a0f52f06e02af4e8feeaa5bfde0c486d82b937e35c9c46371941bf
        "Qt6::CorePrivate;Qt6::QmlPrivate;Qt6::QmlModels")
    _hyremote_a2_private_module("${_kit}" QmlMeta
        a4118b837c5ae543f3f06f3c3c4ae6be9bebdfed4ad21b1447337bc941590520
        382d8e966b5efe8b5fb5a67531b2e68425cdaa67258b9f01becbd436beeb7ae5
        7c3d08deb861a10dd2311660a3124980daee2643bdcad63270051a0977b8f40d
        "Qt6::QmlPrivate;Qt6::QmlModelsPrivate;Qt6::QmlWorkerScriptPrivate;Qt6::QmlMeta")
    _hyremote_a2_private_module("${_kit}" QmlWorkerScript
        cdc6b3aee701f3cb296d2b934ae0a5fa4655cce954b758c2f4a96d5b0a7227ca
        addf5903784988dbb410357f1fe8226eef4cd11cd0f35b3b9aadf4f96c5fd90e
        30049e12d596e8835ac1b77435d2aebc0a531398676701c51357a9aa54a8e7fa
        "Qt6::CorePrivate;Qt6::QmlPrivate;Qt6::QmlWorkerScript")

    # The package fingerprint identifies the actual public runtime payload;
    # private trees are independently fixed at source qualification above.
    set(${out} "${_public}" PARENT_SCOPE)
endfunction()
