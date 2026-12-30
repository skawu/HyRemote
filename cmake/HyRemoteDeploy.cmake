include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/HyRemoteQpaA0.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/HyRemoteQpaA1.cmake")

function(_hyremote_runtime_deploy_dir output_var)
    if(WIN32)
        set(${output_var} "\${QT_DEPLOY_BIN_DIR}" PARENT_SCOPE)
    else()
        set(${output_var} "\${QT_DEPLOY_LIB_DIR}" PARENT_SCOPE)
    endif()
endfunction()

# One deployed-plugin relocation for every plugin this module stages. A deployed plugin directory is exactly one
# level below the deployment's plugin root, so every deployed plugin reaches the deployed runtime the same way, and
# Linux has to say so explicitly: the copy keeps the runtime path it was built with, and that copy is what a
# deployed application loads. Stating it once keeps the native platform payload and the Generic payload on one
# deployment policy instead of one per path, and the replacement stays bounded to the package-owned segment the
# payloads reserve, so no external ELF patcher is required. Windows needs no rewrite: a deployed plugin there
# resolves from the application's own directory, which is the same "the deployment carries what it loads" outcome.
function(_hyremote_linux_deployed_plugin_relocation plugin_subdirectory plugin_file_name output_var)
    set(${output_var} "" PARENT_SCOPE)
    if(NOT UNIX OR APPLE)
        return()
    endif()
    set(${output_var}
"file(RPATH_CHANGE
    FILE \"\${QT_DEPLOY_PREFIX}/\${QT_DEPLOY_PLUGINS_DIR}/${plugin_subdirectory}/${plugin_file_name}\"
    OLD_RPATH \"$ORIGIN/../../../.\"
    NEW_RPATH \"$ORIGIN/../../\${QT_DEPLOY_LIB_DIR}\"
)
" PARENT_SCOPE)
endfunction()

# Qt's QML import deployment copies the module it found through the import path known at configure time, which in a
# source build is the build tree, so the module that lands beside a deployed application keeps the runtime path the
# build tree gave it. The payload the package installs is the relocatable one. After the QML machinery has run, each
# module file the product installed for this prefix replaces the copy that came from the build tree - the same
# "a deployment stages what the product installs" policy the plugin payloads already follow, expressed through the two
# QML roots rather than through a second deployment system.
function(_hyremote_qml_deployed_module_restoration output_var)
    set(${output_var} "" PARENT_SCOPE)
    if(NOT UNIX OR APPLE)
        return()
    endif()
    # The package states this layout where GNUInstallDirs has run; the plain library directory is the same default the
    # SDK install uses, so a consumer scope that never saw the module still names the right installed root.
    set(_hyremote_qml_installed_libdir "${CMAKE_INSTALL_LIBDIR}")
    if("${_hyremote_qml_installed_libdir}" STREQUAL "")
        set(_hyremote_qml_installed_libdir "lib")
    endif()
    set(${output_var}
"set(_hyremote_qml_deployed_root \"\${QT_DEPLOY_PREFIX}/qml\")
set(_hyremote_qml_installed_root \"\${QT_DEPLOY_PREFIX}/${_hyremote_qml_installed_libdir}/qml\")
if(EXISTS \"\${_hyremote_qml_deployed_root}\" AND EXISTS \"\${_hyremote_qml_installed_root}\")
    file(GLOB_RECURSE _hyremote_qml_deployed_files \"\${_hyremote_qml_deployed_root}/*\")
    foreach(_hyremote_qml_deployed_file IN LISTS _hyremote_qml_deployed_files)
        if(IS_DIRECTORY \"\${_hyremote_qml_deployed_file}\")
            continue()
        endif()
        file(RELATIVE_PATH _hyremote_qml_relative \"\${_hyremote_qml_deployed_root}\" \"\${_hyremote_qml_deployed_file}\")
        set(_hyremote_qml_installed_file \"\${_hyremote_qml_installed_root}/\${_hyremote_qml_relative}\")
        if(EXISTS \"\${_hyremote_qml_installed_file}\")
            file(COPY_FILE \"\${_hyremote_qml_installed_file}\" \"\${_hyremote_qml_deployed_file}\" ONLY_IF_DIFFERENT)
        endif()
    endforeach()
endif()
" PARENT_SCOPE)
endfunction()

function(_hyremote_target_is_local target output_var)
    set(_hyremote_local FALSE)
    if(TARGET "${target}")
        get_target_property(_hyremote_aliased_target "${target}" ALIASED_TARGET)
        if(_hyremote_aliased_target)
            set(_hyremote_build_target "${_hyremote_aliased_target}")
        else()
            set(_hyremote_build_target "${target}")
        endif()
        get_target_property(_hyremote_dependency_imported "${_hyremote_build_target}" IMPORTED)
        if(NOT _hyremote_dependency_imported)
            set(_hyremote_local TRUE)
        endif()
    endif()
    set(${output_var} "${_hyremote_local}" PARENT_SCOPE)
endfunction()

function(_hyremote_add_local_build_dependency consumer dependency)
    _hyremote_target_is_local("${dependency}" _hyremote_dependency_local)
    if(NOT _hyremote_dependency_local)
        return()
    endif()

    get_target_property(_hyremote_aliased_target "${dependency}" ALIASED_TARGET)
    if(_hyremote_aliased_target)
        set(_hyremote_build_target "${_hyremote_aliased_target}")
    else()
        set(_hyremote_build_target "${dependency}")
    endif()
    add_dependencies("${consumer}" "${_hyremote_build_target}")
endfunction()

# The installed shared facade intentionally exposes only Qt Core/Network through its CMake link interface,
# even when the runtime itself was built with private Widgets/Quick adapters. The Linux native qxcb delegate
# likewise carries a private Qt runtime dependency that is not discoverable merely from the consuming
# executable. Bootstrap those private Qt dependencies from the consumer's own exact Qt prefix before handing
# control back to Qt's normal deploy helper. This keeps the public target surface minimal and keeps the deployed
# tree independent of both the HyRemote SDK and the Qt SDK locations.
#
# The optional third argument is the already-selected native QPA plugin filename. Ordinary C++/QML deployment
# scans only RemoteAccess; QPA deployment scans RemoteAccess plus that native delegate so both source and
# installed-SDK acquisition receive the same self-contained Linux runtime closure.
function(_hyremote_linux_private_runtime_bootstrap runtime_deploy_dir output_var)
    if(NOT UNIX OR APPLE)
        set(${output_var} "" PARENT_SCOPE)
        return()
    endif()

    # The bootstrap names the consumer Qt prefix through target-dependent generator expressions, and
    # file(GENERATE) evaluates those in the deploying project. A project that fakes Qt deployment - the
    # deploy-helper fixtures do exactly that - has no Qt targets, and a project that cannot link Qt6::Core
    # cannot link HyRemote::RemoteAccess either, so an absent Core target means there is no private Qt
    # runtime to bootstrap. Without this guard the generate step fails ("No target \"Qt6::Core\"") before any
    # assertion can run, which takes out every deploy-helper fixture case on Linux.
    if(NOT TARGET Qt6::Core)
        set(${output_var} "" PARENT_SCOPE)
        return()
    endif()

    set(_hyremote_bootstrap_libraries
"    \"\${QT_DEPLOY_PREFIX}/${runtime_deploy_dir}/$<TARGET_FILE_NAME:HyRemote::RemoteAccess>\"")
    if(ARGC GREATER 2 AND NOT "${ARGV2}" STREQUAL "")
        string(APPEND _hyremote_bootstrap_libraries
"\n    \"\${QT_DEPLOY_PREFIX}/\${QT_DEPLOY_PLUGINS_DIR}/platforms/${ARGV2}\"")
    endif()

    set(_bootstrap
"file(GET_RUNTIME_DEPENDENCIES
    LIBRARIES
${_hyremote_bootstrap_libraries}
    DIRECTORIES \"$<TARGET_FILE_DIR:Qt6::Core>\"
    RESOLVED_DEPENDENCIES_VAR _hyremote_private_runtime_dependencies
    UNRESOLVED_DEPENDENCIES_VAR _hyremote_private_runtime_unresolved
    CONFLICTING_DEPENDENCIES_PREFIX _hyremote_runtime_conflict
)
if(_hyremote_private_runtime_unresolved)
    message(FATAL_ERROR
        \"HyRemote runtime deployment could not resolve private dependencies: \${_hyremote_private_runtime_unresolved}\")
endif()

# A Linux host routinely exposes a distro Qt in the loader path next to the Qt the consumer selected, so
# the same SONAME resolves to more than one root. CMake refuses to choose between them, and letting it
# refuse would make every clean deployment fail on such a host. The choice is made here instead, and it
# is a choice between copies of the selected Qt lineage, never a choice between Qt lineages. Paths are
# canonicalized only for identity and containment; the original candidate path is retained for copying so
# a normal SONAME symlink chain survives deployment.
set(_hyremote_selected_qt_runtime_root \"$<TARGET_FILE_DIR:Qt6::Core>\")
get_filename_component(_hyremote_selected_qt_runtime_root_real
    \"\${_hyremote_selected_qt_runtime_root}\" REALPATH)
get_filename_component(_hyremote_deploy_prefix_real \"\${QT_DEPLOY_PREFIX}\" REALPATH)

set(_hyremote_runtime_payload \"\")
set(_hyremote_runtime_payload_real \"\")
foreach(_hyremote_dependency IN LISTS _hyremote_private_runtime_dependencies)
    get_filename_component(_hyremote_dependency_real \"\${_hyremote_dependency}\" REALPATH)
    list(FIND _hyremote_runtime_payload_real \"\${_hyremote_dependency_real}\" _hyremote_runtime_payload_index)
    if(_hyremote_runtime_payload_index EQUAL -1)
        list(APPEND _hyremote_runtime_payload \"\${_hyremote_dependency}\")
        list(APPEND _hyremote_runtime_payload_real \"\${_hyremote_dependency_real}\")
    endif()
endforeach()

foreach(_hyremote_conflict_name IN LISTS _hyremote_runtime_conflict_FILENAMES)
    # Only a library the selected consumer Qt runtime root itself provides may be adjudicated, so a
    # conflict on any other dependency - and a conflict with no payload in that root at all - still
    # fails closed instead of being resolved on the caller's behalf.
    set(_hyremote_selected_runtime_file
        \"\${_hyremote_selected_qt_runtime_root}/\${_hyremote_conflict_name}\")
    if(NOT EXISTS \"\${_hyremote_selected_runtime_file}\")
        message(FATAL_ERROR
            \"HyRemote runtime deployment found a conflicting '\${_hyremote_conflict_name}' that the selected consumer Qt runtime root \${_hyremote_selected_qt_runtime_root} does not provide, so it is not a Qt lineage conflict HyRemote may decide. Candidates: \${_hyremote_runtime_conflict_\${_hyremote_conflict_name}}\")
    endif()
    file(SHA256 \"\${_hyremote_selected_runtime_file}\" _hyremote_selected_runtime_hash)

    set(_hyremote_deployed_candidates \"\")
    set(_hyremote_deployed_candidates_real \"\")
    set(_hyremote_selected_candidates \"\")
    set(_hyremote_selected_candidates_real \"\")
    foreach(_hyremote_candidate IN LISTS _hyremote_runtime_conflict_\${_hyremote_conflict_name})
        get_filename_component(_hyremote_candidate_real \"\${_hyremote_candidate}\" REALPATH)
        string(FIND \"\${_hyremote_candidate_real}\" \"\${_hyremote_deploy_prefix_real}/\" _hyremote_in_deploy_tree)
        string(FIND \"\${_hyremote_candidate_real}\" \"\${_hyremote_selected_qt_runtime_root_real}/\" _hyremote_in_selected_root)
        if(_hyremote_in_deploy_tree EQUAL 0)
            list(FIND _hyremote_deployed_candidates_real \"\${_hyremote_candidate_real}\" _hyremote_deployed_candidate_index)
            if(_hyremote_deployed_candidate_index EQUAL -1)
                list(APPEND _hyremote_deployed_candidates \"\${_hyremote_candidate}\")
                list(APPEND _hyremote_deployed_candidates_real \"\${_hyremote_candidate_real}\")
            endif()
        elseif(_hyremote_in_selected_root EQUAL 0)
            list(FIND _hyremote_selected_candidates_real \"\${_hyremote_candidate_real}\" _hyremote_selected_candidate_index)
            if(_hyremote_selected_candidate_index EQUAL -1)
                list(APPEND _hyremote_selected_candidates \"\${_hyremote_candidate}\")
                list(APPEND _hyremote_selected_candidates_real \"\${_hyremote_candidate_real}\")
            endif()
        endif()
    endforeach()
    list(LENGTH _hyremote_deployed_candidates _hyremote_deployed_count)
    list(LENGTH _hyremote_selected_candidates _hyremote_selected_count)

    # A candidate reached through the selected root is authoritative. A candidate already inside the deployment
    # may be reused only when its bytes are exactly the selected root's payload; merely being staged first cannot
    # make a stale or foreign same-SONAME Qt override the consumer's selected lineage.
    set(_hyremote_winner \"\")
    set(_hyremote_winner_real \"\")
    if(_hyremote_selected_count GREATER 1)
        message(FATAL_ERROR
            \"HyRemote runtime deployment could not choose '\${_hyremote_conflict_name}' deterministically: \${_hyremote_deployed_count} candidate(s) inside the deployment tree and \${_hyremote_selected_count} candidate(s) inside the selected consumer Qt runtime root \${_hyremote_selected_qt_runtime_root}. Candidates: \${_hyremote_runtime_conflict_\${_hyremote_conflict_name}}\")
    elseif(_hyremote_selected_count EQUAL 1)
        list(GET _hyremote_selected_candidates 0 _hyremote_winner)
        list(GET _hyremote_selected_candidates_real 0 _hyremote_winner_real)
    elseif(_hyremote_deployed_count EQUAL 1)
        list(GET _hyremote_deployed_candidates 0 _hyremote_deployed_candidate)
        list(GET _hyremote_deployed_candidates_real 0 _hyremote_deployed_candidate_real)
        file(SHA256 \"\${_hyremote_deployed_candidate_real}\" _hyremote_deployed_candidate_hash)
        if(NOT _hyremote_deployed_candidate_hash STREQUAL _hyremote_selected_runtime_hash)
            message(FATAL_ERROR
                \"HyRemote runtime deployment found a staged '\${_hyremote_conflict_name}' at \${_hyremote_deployed_candidate} that does not match the selected consumer Qt runtime \${_hyremote_selected_runtime_file}; a stale or foreign deployed Qt may not override the selected lineage.\")
        endif()
        set(_hyremote_winner \"\${_hyremote_deployed_candidate}\")
        set(_hyremote_winner_real \"\${_hyremote_deployed_candidate_real}\")
    else()
        message(FATAL_ERROR
            \"HyRemote runtime deployment could not choose '\${_hyremote_conflict_name}' deterministically: \${_hyremote_deployed_count} candidate(s) inside the deployment tree and \${_hyremote_selected_count} candidate(s) inside the selected consumer Qt runtime root \${_hyremote_selected_qt_runtime_root}. Candidates: \${_hyremote_runtime_conflict_\${_hyremote_conflict_name}}\")
    endif()

    # Drop every other path claiming that filename, so a foreign same-SONAME library is never staged
    # beside the selected lineage. Compare canonical identities, but retain the winner's original spelling
    # for the copy so FOLLOW_SYMLINK_CHAIN sees the SONAME alias rather than only its final regular file.
    set(_hyremote_payload_without_foreign \"\")
    foreach(_hyremote_dependency IN LISTS _hyremote_runtime_payload)
        get_filename_component(_hyremote_dependency_name \"\${_hyremote_dependency}\" NAME)
        get_filename_component(_hyremote_dependency_real \"\${_hyremote_dependency}\" REALPATH)
        if(_hyremote_dependency_name STREQUAL _hyremote_conflict_name
           AND NOT _hyremote_dependency_real STREQUAL _hyremote_winner_real)
            continue()
        endif()
        list(APPEND _hyremote_payload_without_foreign \"\${_hyremote_dependency}\")
    endforeach()
    set(_hyremote_runtime_payload \"\${_hyremote_payload_without_foreign}\")
    list(APPEND _hyremote_runtime_payload \"\${_hyremote_winner}\")
    list(REMOVE_DUPLICATES _hyremote_runtime_payload)
endforeach()

foreach(_hyremote_dependency IN LISTS _hyremote_runtime_payload)
    get_filename_component(_hyremote_dependency_real \"\${_hyremote_dependency}\" REALPATH)
    string(FIND \"\${_hyremote_dependency_real}\" \"\${_hyremote_selected_qt_runtime_root_real}/\" _hyremote_qt_prefix_index)
    if(_hyremote_qt_prefix_index EQUAL 0)
        # Remove both the SONAME spelling and its real payload before copying. This makes a redeployment replace a
        # stale regular file or stale same-version payload deterministically, then recreates the selected root's
        # symlink chain from the original candidate path.
        get_filename_component(_hyremote_dependency_name \"\${_hyremote_dependency}\" NAME)
        get_filename_component(_hyremote_dependency_real_name \"\${_hyremote_dependency_real}\" NAME)
        file(REMOVE
            \"\${QT_DEPLOY_PREFIX}/${runtime_deploy_dir}/\${_hyremote_dependency_name}\"
            \"\${QT_DEPLOY_PREFIX}/${runtime_deploy_dir}/\${_hyremote_dependency_real_name}\")
        file(COPY \"\${_hyremote_dependency}\"
             DESTINATION \"\${QT_DEPLOY_PREFIX}/${runtime_deploy_dir}\"
             FOLLOW_SYMLINK_CHAIN)
    endif()
endforeach()
")
    set(${output_var} "${_bootstrap}" PARENT_SCOPE)
endfunction()

# The transport security runtime as a deploy-script fragment. Source acquisition knows the exact files because it
# linked against them; installed acquisition reads the prefix-relative metadata the package publishes. The mode
# decides what a deployment may and must add, because the modes mean genuinely different things:
#
#   NONE   - the capability is not part of this build; nothing is added and nothing is required.
#   SYSTEM - the platform's own runtime, resolved through the standard loader paths. Empty files are correct here,
#            and demanding a payload would be another platform's invariant applied where it does not belong.
#   STATIC - OpenSSL is inside the runtime already; there is no dynamic payload at all.
#   BUNDLED- the package carries the runtime and a deploy must carry it too, or the deployed application starts and
#            then fails at first use.
#
# Sources are assembled one full path at a time. Joining a directory and a semicolon-separated list into a single
# string cannot describe more than one file, which is exactly how a two-entry payload used to collapse.
function(_hyremote_security_runtime_deploy_fragment runtime_deploy_dir output_var)
    set(_hyremote_mode "${HYREMOTE_PACKAGE_SECURITY_RUNTIME_MODE}")
    if(DEFINED HyRemote_SECURITY_RUNTIME_MODE AND NOT "${HyRemote_SECURITY_RUNTIME_MODE}" STREQUAL "")
        set(_hyremote_mode "${HyRemote_SECURITY_RUNTIME_MODE}")
    endif()
    if(_hyremote_mode STREQUAL "")
        set(_hyremote_mode "NONE")
    endif()

    if(_hyremote_mode STREQUAL "NONE" OR _hyremote_mode STREQUAL "STATIC" OR _hyremote_mode STREQUAL "SYSTEM")
        set(${output_var} "" PARENT_SCOPE)
        return()
    endif()

    if(NOT _hyremote_mode STREQUAL "BUNDLED")
        message(FATAL_ERROR
            "hyremote_deploy: unknown transport security runtime mode '${_hyremote_mode}'. The deployment closure "
            "cannot be described honestly for a mode this project does not define.")
    endif()

    set(_hyremote_security_sources "")
    if(DEFINED HYREMOTE_PACKAGE_WITH_SECURITY_RUNTIME AND HYREMOTE_PACKAGE_WITH_SECURITY_RUNTIME)
        # Source acquisition: the absolute paths this build resolved.
        list(APPEND _hyremote_security_sources ${HYREMOTE_PACKAGE_SECURITY_RUNTIME_SOURCE_FILES})
    elseif(DEFINED HyRemote_SECURITY_RUNTIME_FILES AND NOT "${HyRemote_SECURITY_RUNTIME_FILES}" STREQUAL ""
           AND DEFINED HyRemote_SECURITY_RUNTIME_DIR AND NOT "${HyRemote_SECURITY_RUNTIME_DIR}" STREQUAL "")
        # Installed acquisition: the package's own prefix plus the names it published. One full path per name, so a
        # payload of any size is described correctly.
        foreach(_hyremote_security_name IN LISTS HyRemote_SECURITY_RUNTIME_FILES)
            list(APPEND _hyremote_security_sources "${HyRemote_SECURITY_RUNTIME_DIR}/${_hyremote_security_name}")
        endforeach()
    endif()

    if(_hyremote_security_sources STREQUAL "")
        message(FATAL_ERROR
            "hyremote_deploy: this HyRemote ships a bundled transport security runtime but publishes no runtime "
            "payload, so a deployed application would start and then fail at first use. Rebuild the SDK so the "
            "capability and its payload come from the same configuration.")
    endif()

    set(_hyremote_security_install "")
    foreach(_hyremote_security_source IN LISTS _hyremote_security_sources)
        if(NOT EXISTS "${_hyremote_security_source}")
            message(FATAL_ERROR
                "HyRemote: the deployed runtime needs '${_hyremote_security_source}', which is not there. Reinstall "
                "the SDK or rebuild without HYREMOTE_WITH_TRANSPORT_SECURITY.")
        endif()
        get_filename_component(_hyremote_security_name "${_hyremote_security_source}" NAME)
        string(APPEND _hyremote_security_install
"file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/${runtime_deploy_dir}\" TYPE FILE FILES \"${_hyremote_security_source}\")\n")
        list(APPEND _hyremote_security_installed "${_hyremote_security_name}")
    endforeach()

    list(LENGTH _hyremote_security_installed _hyremote_security_count)
    list(REMOVE_DUPLICATES _hyremote_security_installed)
    list(LENGTH _hyremote_security_installed _hyremote_security_unique)
    if(NOT _hyremote_security_count EQUAL _hyremote_security_unique)
        message(FATAL_ERROR
            "hyremote_deploy: the transport security runtime payload names the same library twice, so a deployed "
            "tree would carry two copies of it.")
    endif()

    set(${output_var} "${_hyremote_security_install}" PARENT_SCOPE)
endfunction()

# Resolve the declarative module's backing shared library without creating a public C++ package target.
# Source acquisition names the concrete local qt_add_qml_module backing target; installed acquisition
# consumes absolute package metadata. Applications still consume only the stable `import HyRemote` URI.
function(_hyremote_resolve_qml_backing_payload file_var name_var)
    if(TARGET hyremote-qml)
        set(${file_var} "$<TARGET_FILE:hyremote-qml>" PARENT_SCOPE)
        set(${name_var} "$<TARGET_FILE_NAME:hyremote-qml>" PARENT_SCOPE)
        return()
    endif()

    if(DEFINED HyRemote_QML_BACKING_FILE AND NOT "${HyRemote_QML_BACKING_FILE}" STREQUAL "")
        if(NOT IS_ABSOLUTE "${HyRemote_QML_BACKING_FILE}")
            message(FATAL_ERROR "HyRemote_QML_BACKING_FILE must be an absolute installed payload path")
        endif()
        if(NOT EXISTS "${HyRemote_QML_BACKING_FILE}")
            message(FATAL_ERROR
                "installed HyRemote QML backing payload is missing: ${HyRemote_QML_BACKING_FILE}")
        endif()
        get_filename_component(_qml_backing_name "${HyRemote_QML_BACKING_FILE}" NAME)
        set(${file_var} "${HyRemote_QML_BACKING_FILE}" PARENT_SCOPE)
        set(${name_var} "${_qml_backing_name}" PARENT_SCOPE)
        return()
    endif()

    message(FATAL_ERROR
        "hyremote_deploy QML backing payload is unavailable; install/build HyRemote with HYREMOTE_BUILD_QML_API=ON")
endfunction()

function(_hyremote_generate_remoteaccess_deploy_script target output_var)
    if(NOT TARGET HyRemote::RemoteAccess)
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target}) expected shared runtime target HyRemote::RemoteAccess in this SDK")
    endif()
    if(TARGET Qt5::Core AND (NOT DEFINED QT_DEPLOY_SUPPORT OR "${QT_DEPLOY_SUPPORT}" STREQUAL ""))
        # Qt 5.15 has no Qt6 deployment support script. Use the Qt5 windeployqt tool for the
        # basic native desktop closure and install the shared runtime explicitly. This is a
        # bounded Qt5 deployment path, not the Qt6 deployment-helper contract.
        get_target_property(_qt5_core_file Qt5::Core IMPORTED_LOCATION_RELEASE)
        if(NOT _qt5_core_file)
            get_target_property(_qt5_core_file Qt5::Core IMPORTED_LOCATION)
        endif()
        get_filename_component(_qt5_bin "${_qt5_core_file}" DIRECTORY)
        if(EXISTS "${_qt5_bin}/windeployqt.exe")
            install(FILES "$<TARGET_FILE:HyRemote::RemoteAccess>" DESTINATION bin)
            if(EXISTS "${_qt5_bin}/Qt5Network.dll")
                install(FILES "${_qt5_bin}/Qt5Network.dll" DESTINATION bin)
            endif()
            install(CODE "execute_process(COMMAND \"${_qt5_bin}/windeployqt.exe\" --no-translations --no-system-d3d-compiler --libdir \"\${CMAKE_INSTALL_PREFIX}/bin\" --plugindir \"\${CMAKE_INSTALL_PREFIX}/plugins\" \"\${CMAKE_INSTALL_PREFIX}/bin/$<TARGET_FILE_NAME:${target}>\" RESULT_VARIABLE _hyremote_qt5_deploy_result)\nif(NOT _hyremote_qt5_deploy_result EQUAL 0)\n  message(FATAL_ERROR \"Qt5 windeployqt failed for ${target}\")\nendif()\nfile(WRITE \"\${CMAKE_INSTALL_PREFIX}/bin/qt.conf\" \"[Paths]\\nPrefix=..\\nPlugins=plugins\\n\")")
            set(${output_var} "" PARENT_SCOPE)
            return()
        endif()
        message(STATUS "  hyremote_deploy(TARGET ${target}): Qt5 windeployqt unavailable; build only")
        set(${output_var} "" PARENT_SCOPE)
        return()
    endif()
    if(NOT DEFINED QT_DEPLOY_SUPPORT OR "${QT_DEPLOY_SUPPORT}" STREQUAL "")
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target}) requires Qt's deployment support script from Qt6 Core")
    endif()

    _hyremote_runtime_deploy_dir(_runtime_deploy_dir)
    _hyremote_security_runtime_deploy_fragment("${_runtime_deploy_dir}" _security_runtime_install)
    # The ordinary C++ path keeps the application on its native Qt platform, so the deployed tree has to carry that
    # platform plugin exactly as the Generic path does: without it a deployed application cannot start at all unless
    # the machine happens to have the Qt SDK, which is what a clean deployment must not require. The plugin identity
    # comes from the same neutral resolver the Generic and QPA paths use, so no platform-conditional file name is
    # guessed here and the contract cannot drift into a Windows-only accidental pass.
    _hyremote_resolve_native_platform_payload(
        _native_platform_plugin_file _native_platform_plugin_name)
    # The Linux native delegate carries its own private Qt runtime dependency, so the shared bootstrap is given the
    # plugin and produces the closure that lets the deployed plugin resolve against the deployed Qt runtime.
    _hyremote_linux_private_runtime_bootstrap(
        "${_runtime_deploy_dir}" _linux_private_runtime_bootstrap "${_native_platform_plugin_name}")

    # The deployed platform plugin must find the deployed Qt runtime rather than the SDK it was built against - the
    # same relocation the QPA and Generic paths perform for the same plugin, applied here through the one shared
    # deployed-plugin relocation this module owns.
    _hyremote_linux_deployed_plugin_relocation(
        platforms "${_native_platform_plugin_name}" _linux_platform_rpath_rewrite)

    set(_qml_backing_install "")
    set(_qml_additional_library "")
    set(_qml_module_restoration "")
    if(HYREMOTE_DEPLOY_QML)
        _hyremote_resolve_qml_backing_payload(_qml_backing_file _qml_backing_name)
        set(_qml_backing_install
"file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/${_runtime_deploy_dir}\" TYPE FILE FILES \"${_qml_backing_file}\")\n")
        set(_qml_additional_library
"\n    \"${_runtime_deploy_dir}/${_qml_backing_name}\"")
        _hyremote_qml_deployed_module_restoration(_qml_module_restoration)
    endif()

    # Qt 6.8.3's versionless qt_deploy_runtime_dependencies() wrapper forwards ${ARGV}
    # unquoted and therefore loses argument boundaries when an executable filename contains spaces.
    # HyRemote is a Qt 6 package, so call the Qt 6 implementation directly and preserve PARSE_ARGV semantics.
    set(_runtime_script "${CMAKE_CURRENT_BINARY_DIR}/hyremote-runtime-deploy-${target}-$<CONFIG>.cmake")
    file(GENERATE
        OUTPUT "${_runtime_script}"
        CONTENT
"include(\"${QT_DEPLOY_SUPPORT}\")
file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/${_runtime_deploy_dir}\" TYPE FILE FILES \"$<TARGET_FILE:HyRemote::RemoteAccess>\")
file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/\${QT_DEPLOY_PLUGINS_DIR}/platforms\" TYPE FILE FILES
    \"${_native_platform_plugin_file}\")
${_linux_platform_rpath_rewrite}${_qml_backing_install}${_linux_private_runtime_bootstrap}${_security_runtime_install}qt6_deploy_runtime_dependencies(
    EXECUTABLE \"\${QT_DEPLOY_BIN_DIR}/$<TARGET_FILE_NAME:${target}>\"
    ADDITIONAL_MODULES
    \"\${QT_DEPLOY_PLUGINS_DIR}/platforms/${_native_platform_plugin_name}\"
    ADDITIONAL_LIBRARIES
    \"${_runtime_deploy_dir}/$<TARGET_FILE_NAME:HyRemote::RemoteAccess>\"${_qml_additional_library}
)
${_qml_module_restoration}")
    set(${output_var} "${_runtime_script}" PARENT_SCOPE)
endfunction()

function(_hyremote_resolve_qpa_payload file_var name_var)
    if(TARGET HyRemote::QpaPlatform)
        set(${file_var} "$<TARGET_FILE:HyRemote::QpaPlatform>" PARENT_SCOPE)
        set(${name_var} "$<TARGET_FILE_NAME:HyRemote::QpaPlatform>" PARENT_SCOPE)
        return()
    endif()

    if(DEFINED HyRemote_QPA_PLUGIN_FILE AND NOT "${HyRemote_QPA_PLUGIN_FILE}" STREQUAL "")
        if(NOT IS_ABSOLUTE "${HyRemote_QPA_PLUGIN_FILE}")
            message(FATAL_ERROR "HyRemote_QPA_PLUGIN_FILE must be an absolute installed payload path")
        endif()
        if(NOT EXISTS "${HyRemote_QPA_PLUGIN_FILE}")
            message(FATAL_ERROR
                "installed HyRemote QPA payload is missing: ${HyRemote_QPA_PLUGIN_FILE}")
        endif()
        get_filename_component(_qpa_name "${HyRemote_QPA_PLUGIN_FILE}" NAME)
        set(${file_var} "${HyRemote_QPA_PLUGIN_FILE}" PARENT_SCOPE)
        set(${name_var} "${_qpa_name}" PARENT_SCOPE)
        return()
    endif()

    message(FATAL_ERROR
        "Transparent QPA payload is unavailable; install/build HyRemote with HYREMOTE_WITH_QPA_PROXY=ON")
endfunction()

# Resolve the native Qt platform plugin of the consuming Qt build. Qt 6 publishes platform plugins as individual
# CMake packages below Qt6Gui_DIR, and this resolver reads only that: it is deliberately neutral about who needs the
# plugin or why.
#
# Two different contracts need it, and they need it for opposite reasons:
#   - Transparent QPA replaces the application's platform integration, so qhyremote delegates to this plugin and the
#     proxy module therefore cannot link it directly; one hyremote_deploy(... QPA) call owns the complete transparent
#     platform chain in both source and installed SDK consumption.
#   - Generic Plugin preserves the application's platform integration, so the native plugin must simply be present in
#     the deployed tree alongside the generic payload. Without it a deployed Generic application cannot start at all
#     unless the machine happens to have the Qt SDK, which is exactly what a clean deployment must not require.
# Sharing the resolver is about locating the plugin, not about QPA semantics: nothing here reads HyRemote_QPA_QT_VERSION
# or any exact-private-ABI qualification, and Generic must never inherit those (Generic uses public Qt APIs only).
function(_hyremote_resolve_native_platform_payload file_var name_var)
    if(WIN32)
        set(_native_platform_target "Qt6::QWindowsIntegrationPlugin")
        set(_native_platform_package "Qt6QWindowsIntegrationPlugin")
        set(_native_platform_key "windows")
    elseif(UNIX AND NOT APPLE)
        set(_native_platform_target "Qt6::QXcbIntegrationPlugin")
        set(_native_platform_package "Qt6QXcbIntegrationPlugin")
        set(_native_platform_key "xcb")
    else()
        # Neutral wording on purpose: this resolver locates the consumer's own Qt platform plugin for the ordinary
        # C++/QML deployment path, the Generic path and QPA alike, so none of them may be told a QPA-specific or
        # release-specific story here.
        message(FATAL_ERROR
            "hyremote_deploy: the native Qt platform payload is resolvable only on the supported reference desktop "
            "platforms (Windows, Linux)")
    endif()

    if(NOT TARGET "${_native_platform_target}")
        if(NOT DEFINED Qt6Gui_DIR OR "${Qt6Gui_DIR}" STREQUAL "")
            message(FATAL_ERROR
                "hyremote_deploy: cannot locate Qt6Gui_DIR, so the native '${_native_platform_key}' Qt platform "
                "plugin package cannot be resolved")
        endif()
        find_package(${_native_platform_package} QUIET PATHS "${Qt6Gui_DIR}")
    endif()

    if(NOT TARGET "${_native_platform_target}")
        message(FATAL_ERROR
            "hyremote_deploy: the Qt build in use does not provide the native '${_native_platform_key}' Qt platform "
            "plugin package (${_native_platform_package})")
    endif()

    set(${file_var} "$<TARGET_FILE:${_native_platform_target}>" PARENT_SCOPE)
    set(${name_var} "$<TARGET_FILE_NAME:${_native_platform_target}>" PARENT_SCOPE)
endfunction()

function(_hyremote_generate_qpa_deploy_script target output_var)
    if(APPLE OR (NOT WIN32 AND NOT UNIX))
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} QPA) is supported on the supported reference desktop platforms "
            "(Windows, Linux); the QPA proxy is the frontend that carries the exact-Qt private-ABI requirement")
    endif()

    _hyremote_target_is_local(HyRemote::RemoteAccess _hyremote_qpa_source_acquisition)
    set(_qualification OFF)
    set(_fingerprint "")
    if(_hyremote_qpa_source_acquisition)
        set(_required_qt_version "6.8.3")
        if(TARGET hyremote-qpa-platform)
            get_target_property(_source_qt_version hyremote-qpa-platform HYREMOTE_QPA_QT_VERSION)
            if(_source_qt_version)
                set(_required_qt_version "${_source_qt_version}")
            endif()
            if(_required_qt_version STREQUAL "6.12.1")
                set(_qualification ON)
                get_target_property(_fingerprint hyremote-qpa-platform HYREMOTE_QPA_QUALIFICATION_FINGERPRINT)
            endif()
        endif()
    else()
        set(_required_qt_version "${HyRemote_QPA_QT_VERSION}")
        if(_required_qt_version STREQUAL "")
            set(_required_qt_version "6.8.3")
        endif()
        set(_qualification "${HyRemote_QPA_QUALIFICATION_ONLY}")
        set(_fingerprint "${HyRemote_QPA_QUALIFICATION_FINGERPRINT}")
    endif()
    if(_required_qt_version STREQUAL "6.12.1" OR _qualification)
        if((NOT HYREMOTE_QPA_QUALIFY_6121 AND NOT HYREMOTE_QPA_QUALIFY_6121_WINDOWS) OR NOT _qualification
           OR NOT _required_qt_version STREQUAL "6.12.1" OR NOT _fingerprint)
            message(FATAL_ERROR "QPA deployment requires explicit internal qualification and exact Kit metadata")
        endif()
        if(HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
            _hyremote_a1_verify(_consumer_fingerprint _hyremote_a0_runtime_sources)
        else()
            _hyremote_qpa_a0_verify(_consumer_fingerprint _hyremote_a0_runtime_sources)
        endif()
        if(NOT _consumer_fingerprint STREQUAL _fingerprint)
            message(FATAL_ERROR "A0 deployment rejects mismatched same-version Qt Kit")
        endif()
    elseif(HYREMOTE_QPA_QUALIFY_6121 OR HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
        message(FATAL_ERROR "QPA qualification deployment rejects a nonqualified QPA payload")
    endif()

    if(DEFINED Qt6Core_VERSION)
        set(_consumer_qt_version "${Qt6Core_VERSION}")
    elseif(DEFINED Qt6_VERSION)
        set(_consumer_qt_version "${Qt6_VERSION}")
    else()
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} QPA) cannot determine the consumer Qt version; find Qt6 Core before deployment")
    endif()

    if(NOT _consumer_qt_version VERSION_EQUAL _required_qt_version)
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} QPA) requires exact Qt ${_required_qt_version}; consumer resolved Qt ${_consumer_qt_version}")
    endif()

    if(NOT DEFINED QT_DEPLOY_SUPPORT OR "${QT_DEPLOY_SUPPORT}" STREQUAL "")
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} QPA) requires Qt's deployment support script from Qt6 Core")
    endif()
    if(NOT TARGET HyRemote::RemoteAccess)
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} QPA) expected shared runtime target HyRemote::RemoteAccess in this SDK")
    endif()

    _hyremote_resolve_qpa_payload(_qpa_plugin_file _qpa_plugin_name)
    _hyremote_resolve_native_platform_payload(_native_qpa_plugin_file _native_qpa_plugin_name)
    _hyremote_runtime_deploy_dir(_runtime_deploy_dir)
    set(_a0_runtime_install "")
    if(_qualification)
        # Stage the verified QtQuick transitive closure and separate ICU
        # archive before the existing scanner can resolve a distro Qt.
        foreach(_runtime_source IN LISTS _hyremote_a0_runtime_sources)
            file(SHA256 "${_runtime_source}" _runtime_hash)
            get_filename_component(_runtime_name "${_runtime_source}" NAME)
            string(CONFIGURE [=[
file(SHA256 "@_runtime_source@" _hyremote_a0_hash)
if(NOT _hyremote_a0_hash STREQUAL "@_runtime_hash@")
    message(FATAL_ERROR "A0 Qt Kit changed after configure: @_runtime_name@")
endif()
set(_hyremote_a0_destination "${QT_DEPLOY_PREFIX}/@_runtime_deploy_dir@/@_runtime_name@")
if(EXISTS "${_hyremote_a0_destination}")
    file(REAL_PATH "${QT_DEPLOY_PREFIX}" _hyremote_a0_prefix)
    file(REAL_PATH "${_hyremote_a0_destination}" _hyremote_a0_existing)
    cmake_path(IS_PREFIX _hyremote_a0_prefix "${_hyremote_a0_existing}" NORMALIZE _hyremote_a0_inside)
    file(SHA256 "${_hyremote_a0_existing}" _hyremote_a0_existing_hash)
    if(NOT _hyremote_a0_inside OR NOT _hyremote_a0_existing_hash STREQUAL "@_runtime_hash@")
        message(FATAL_ERROR "A0 refuses stale or foreign staged Qt payload: @_runtime_name@")
    endif()
endif()
file(COPY "@_runtime_source@" DESTINATION "${QT_DEPLOY_PREFIX}/@_runtime_deploy_dir@" FOLLOW_SYMLINK_CHAIN)
]=] _a0_runtime_fragment @ONLY)
            string(APPEND _a0_runtime_install "${_a0_runtime_fragment}\n")
        endforeach()
    endif()
    _hyremote_security_runtime_deploy_fragment("${_runtime_deploy_dir}" _security_runtime_install)
    _hyremote_linux_private_runtime_bootstrap(
        "${_runtime_deploy_dir}" _linux_private_runtime_bootstrap "${_native_qpa_plugin_name}")

    set(_qml_backing_install "")
    set(_qml_additional_library "")
    set(_qml_module_restoration "")
    if(HYREMOTE_DEPLOY_QML)
        _hyremote_resolve_qml_backing_payload(_qml_backing_file _qml_backing_name)
        set(_qml_backing_install
"file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/${_runtime_deploy_dir}\" TYPE FILE FILES \"${_qml_backing_file}\")\n")
        set(_qml_additional_library
"\n    \"${_runtime_deploy_dir}/${_qml_backing_name}\"")
        _hyremote_qml_deployed_module_restoration(_qml_module_restoration)
    endif()

    # Both plugins this path stages are copies, and both are relocated by the one shared function: the delegate
    # replaces the platform integration, and the native platform plugin keeps the deployed application startable
    # against the deployed runtime rather than the SDK either payload was built with.
    _hyremote_linux_deployed_plugin_relocation(
        platforms "${_qpa_plugin_name}" _linux_plugin_rpath_rewrite)
    _hyremote_linux_deployed_plugin_relocation(
        platforms "${_native_qpa_plugin_name}" _linux_native_qpa_rpath_rewrite)

    # The delegate is staged the same way the Generic payload is: the copy the product installs carries the bounded
    # anchor the relocation rewrites, while the build-tree copy would carry the linker's own runtime paths. The local
    # target stays the fallback for a build whose payload has not been installed yet.
    set(_qpa_installed_payload_preference "")
    if(UNIX AND NOT APPLE AND NOT _qualification)
        # Same rule as the Generic payload: the copy the product installs is what a deployment stages, and the
        # build-tree payload is only the fallback when that copy is not there yet.
        set(_qpa_package_subdir "${HYREMOTE_PACKAGE_QPA_PLUGIN_SUBDIR}")
        if("${_qpa_package_subdir}" STREQUAL "")
            include(GNUInstallDirs)
            set(_qpa_package_subdir "${CMAKE_INSTALL_LIBDIR}/HyRemote/plugins/platforms")
        endif()
        set(_qpa_installed_payload_preference
"if(EXISTS \"\${QT_DEPLOY_PREFIX}/${_qpa_package_subdir}/${_qpa_plugin_name}\")
    set(_hyremote_qpa_payload \"\${QT_DEPLOY_PREFIX}/${_qpa_package_subdir}/${_qpa_plugin_name}\")
endif()
")
    endif()

    set(_a0_precheck "")
    set(_a0_copy_check "")
    set(_a0_post_relocation "")
    set(_a0_final_check "")
    if(_qualification)
        # Source identity is the actual chosen target/installed package, never
        # an arbitrary already-staged same-name plugin.
        if(HYREMOTE_QPA_QUALIFY_6121_WINDOWS)
            string(REGEX MATCH "QWindowsIntegrationPlugin=([0-9a-f]+)" _native_identity "${_fingerprint}")
        else()
            string(REGEX MATCH "QXcbIntegrationPlugin=([0-9a-f]+)" _native_identity "${_fingerprint}")
        endif()
        if(NOT _native_identity)
            message(FATAL_ERROR "QPA qualification missing exact native plugin fingerprint")
        endif()
        set(_native_hash "${CMAKE_MATCH_1}")
        set(_qpa_configure_hash "")
        if(NOT _hyremote_qpa_source_acquisition)
            file(SHA256 "${_qpa_plugin_file}" _qpa_configure_hash)
        endif()
        set(_qpa_internal_subdir "${HYREMOTE_PACKAGE_QPA_PLUGIN_SUBDIR}")
        if(_qpa_internal_subdir STREQUAL "")
            include(GNUInstallDirs)
            set(_qpa_internal_subdir "${CMAKE_INSTALL_LIBDIR}/HyRemote/plugins/platforms")
        endif()
        string(CONFIGURE [=[
file(SHA256 "${_hyremote_qpa_payload}" _a0_proxy_hash)
if(NOT "@_qpa_configure_hash@" STREQUAL "" AND NOT _a0_proxy_hash STREQUAL "@_qpa_configure_hash@")
    message(FATAL_ERROR "A0 installed qhyremote source changed after configure")
endif()
file(SHA256 "@_native_qpa_plugin_file@" _a0_native_hash)
if(NOT _a0_native_hash STREQUAL "@_native_hash@")
    message(FATAL_ERROR "A0 qxcb source changed after configure")
endif()
set(_a0_nested_proxy "${QT_DEPLOY_PREFIX}/@_qpa_internal_subdir@/@_qpa_plugin_name@")
if(EXISTS "${_a0_nested_proxy}" OR IS_SYMLINK "${_a0_nested_proxy}")
    file(REAL_PATH "${QT_DEPLOY_PREFIX}" _a0_prefix)
    file(REAL_PATH "${_a0_nested_proxy}" _a0_nested_real)
    cmake_path(IS_PREFIX _a0_prefix "${_a0_nested_real}" NORMALIZE _a0_nested_inside)
    file(SHA256 "${_a0_nested_real}" _a0_nested_hash)
    if(NOT _a0_nested_inside OR NOT _a0_nested_hash STREQUAL _a0_proxy_hash)
        message(FATAL_ERROR "A0 rejects stale or foreign nested qhyremote payload")
    endif()
endif()
set(_a0_qpa_destination "${QT_DEPLOY_PREFIX}/${QT_DEPLOY_PLUGINS_DIR}/platforms/@_qpa_plugin_name@")
set(_a0_native_destination "${QT_DEPLOY_PREFIX}/${QT_DEPLOY_PLUGINS_DIR}/platforms/@_native_qpa_plugin_name@")
foreach(_a0_payload IN ITEMS proxy native)
    if(_a0_payload STREQUAL "proxy")
        set(_a0_dest "${_a0_qpa_destination}")
        set(_a0_expected "${_a0_proxy_hash}")
    else()
        set(_a0_dest "${_a0_native_destination}")
        set(_a0_expected "${_a0_native_hash}")
    endif()
    if(EXISTS "${_a0_dest}" OR IS_SYMLINK "${_a0_dest}")
        file(REAL_PATH "${QT_DEPLOY_PREFIX}" _a0_prefix)
        file(REAL_PATH "${_a0_dest}" _a0_real)
        cmake_path(IS_PREFIX _a0_prefix "${_a0_real}" NORMALIZE _a0_inside)
        file(SHA256 "${_a0_real}" _a0_existing_hash)
        if(NOT _a0_inside OR NOT _a0_existing_hash STREQUAL _a0_expected)
            message(FATAL_ERROR "A0 rejects stale or foreign staged platform payload: ${_a0_payload}")
        endif()
    endif()
endforeach()
]=] _a0_precheck @ONLY)
        string(CONFIGURE [=[
file(SHA256 "${_a0_qpa_destination}" _a0_copied_proxy)
file(SHA256 "${_a0_native_destination}" _a0_copied_native)
if(NOT _a0_copied_proxy STREQUAL _a0_proxy_hash OR NOT _a0_copied_native STREQUAL _a0_native_hash)
    message(FATAL_ERROR "A0 platform copy differs from verified input before relocation")
endif()
]=] _a0_copy_check @ONLY)
        string(CONFIGURE [=[
file(SHA256 "${_a0_qpa_destination}" _a0_relocated_proxy)
file(SHA256 "${_a0_native_destination}" _a0_relocated_native)
]=] _a0_post_relocation @ONLY)
        string(CONFIGURE [=[
file(REAL_PATH "${QT_DEPLOY_PREFIX}" _a0_final_prefix)
foreach(_a0_payload IN ITEMS proxy native)
    if(_a0_payload STREQUAL "proxy")
        set(_a0_dest "${_a0_qpa_destination}")
        set(_a0_expected "${_a0_relocated_proxy}")
    else()
        set(_a0_dest "${_a0_native_destination}")
        set(_a0_expected "${_a0_relocated_native}")
    endif()
    file(REAL_PATH "${_a0_dest}" _a0_real)
    cmake_path(IS_PREFIX _a0_final_prefix "${_a0_real}" NORMALIZE _a0_inside)
    file(SHA256 "${_a0_real}" _a0_final_hash)
    if(NOT _a0_inside OR NOT _a0_final_hash STREQUAL _a0_expected)
        message(FATAL_ERROR "A0 final deployed platform identity changed after relocation: ${_a0_payload}")
    endif()
endforeach()
]=] _a0_final_check @ONLY)
        foreach(_runtime_source IN LISTS _hyremote_a0_runtime_sources)
            file(SHA256 "${_runtime_source}" _runtime_hash)
            get_filename_component(_runtime_name "${_runtime_source}" NAME)
            string(CONFIGURE [=[
set(_a0_final "${QT_DEPLOY_PREFIX}/@_runtime_deploy_dir@/@_runtime_name@")
if(NOT EXISTS "${_a0_final}")
    message(FATAL_ERROR "A0 final deployed Qt/ICU closure missing @_runtime_name@")
endif()
file(REAL_PATH "${QT_DEPLOY_PREFIX}" _a0_final_prefix)
file(REAL_PATH "${_a0_final}" _a0_final_real)
cmake_path(IS_PREFIX _a0_final_prefix "${_a0_final_real}" NORMALIZE _a0_final_inside)
file(SHA256 "${_a0_final_real}" _a0_final_hash)
if(NOT _a0_final_inside OR NOT _a0_final_hash STREQUAL "@_runtime_hash@")
    message(FATAL_ERROR "A0 final deployed Qt/ICU identity mismatch @_runtime_name@")
endif()
]=] _a0_final_fragment @ONLY)
            string(APPEND _a0_final_check "${_a0_final_fragment}\n")
        endforeach()
    endif()

    # Keep the same direct Qt 6 call here as in the ordinary/QML supplemental deploy script. QPA
    # consumers can also have executable output names containing spaces, and the Qt 6.8.3 versionless
    # forwarding wrapper does not preserve those arguments.
    set(_qpa_script "${CMAKE_CURRENT_BINARY_DIR}/hyremote-qpa-deploy-${target}-$<CONFIG>.cmake")
    file(GENERATE
        OUTPUT "${_qpa_script}"
        CONTENT
"include(\"${QT_DEPLOY_SUPPORT}\")
set(_hyremote_qpa_payload \"${_qpa_plugin_file}\")
${_qpa_installed_payload_preference}${_a0_precheck}file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/\${QT_DEPLOY_PLUGINS_DIR}/platforms\" TYPE FILE FILES
    \"\${_hyremote_qpa_payload}\"
    \"${_native_qpa_plugin_file}\")
${_a0_copy_check}${_linux_plugin_rpath_rewrite}${_linux_native_qpa_rpath_rewrite}${_a0_post_relocation}file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/${_runtime_deploy_dir}\" TYPE FILE FILES \"$<TARGET_FILE:HyRemote::RemoteAccess>\")
${_qml_backing_install}${_a0_runtime_install}${_linux_private_runtime_bootstrap}${_security_runtime_install}qt6_deploy_runtime_dependencies(
    EXECUTABLE \"\${QT_DEPLOY_BIN_DIR}/$<TARGET_FILE_NAME:${target}>\"
    ADDITIONAL_MODULES
    \"\${QT_DEPLOY_PLUGINS_DIR}/platforms/${_qpa_plugin_name}\"
    \"\${QT_DEPLOY_PLUGINS_DIR}/platforms/${_native_qpa_plugin_name}\"
    ADDITIONAL_LIBRARIES
    \"${_runtime_deploy_dir}/$<TARGET_FILE_NAME:HyRemote::RemoteAccess>\"${_qml_additional_library}
)
${_qml_module_restoration}${_a0_final_check}")

    set(${output_var} "${_qpa_script}" PARENT_SCOPE)
endfunction()

# The Generic Plugin is the other package payload and it is deliberately not a platform plugin: it is a
# QGenericPlugin built from public Qt APIs that leaves the application's native platform integration exactly as it
# was. Its identity therefore comes from the target (source acquisition) or from the installed package metadata
# (installed acquisition) - never from a toolchain-global prefix/suffix guess and never from a build-tree search,
# which is what would let a declared name and an installed artifact drift apart again.
function(_hyremote_resolve_generic_payload file_var name_var)
    if(TARGET hyremote-generic-plugin)
        set(${file_var} "$<TARGET_FILE:hyremote-generic-plugin>" PARENT_SCOPE)
        set(${name_var} "$<TARGET_FILE_NAME:hyremote-generic-plugin>" PARENT_SCOPE)
        return()
    endif()

    if(DEFINED HyRemote_GENERIC_AVAILABLE AND NOT HyRemote_GENERIC_AVAILABLE)
        message(FATAL_ERROR
            "hyremote_deploy(... GENERIC) requested a HyRemote SDK that was built without the Generic Plugin")
    endif()

    if(DEFINED HyRemote_GENERIC_PLUGIN_FILE AND NOT "${HyRemote_GENERIC_PLUGIN_FILE}" STREQUAL "")
        if(NOT IS_ABSOLUTE "${HyRemote_GENERIC_PLUGIN_FILE}")
            message(FATAL_ERROR "HyRemote_GENERIC_PLUGIN_FILE must be an absolute installed payload path")
        endif()
        if(NOT EXISTS "${HyRemote_GENERIC_PLUGIN_FILE}")
            message(FATAL_ERROR
                "installed HyRemote Generic Plugin payload is missing: ${HyRemote_GENERIC_PLUGIN_FILE}")
        endif()
        get_filename_component(_generic_name "${HyRemote_GENERIC_PLUGIN_FILE}" NAME)
        set(${file_var} "${HyRemote_GENERIC_PLUGIN_FILE}" PARENT_SCOPE)
        set(${name_var} "${_generic_name}" PARENT_SCOPE)
        return()
    endif()

    message(FATAL_ERROR
        "Generic Plugin payload is unavailable; install/build HyRemote with HYREMOTE_WITH_GENERIC_PLUGIN=ON")
endfunction()

function(_hyremote_generate_generic_deploy_script target output_var)
    if(APPLE OR (NOT WIN32 AND NOT UNIX))
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} GENERIC) is supported on the supported reference desktop platforms "
            "(Windows, Linux); the Generic Plugin uses public Qt APIs and carries no private-ABI coupling")
    endif()

    if(NOT DEFINED QT_DEPLOY_SUPPORT OR "${QT_DEPLOY_SUPPORT}" STREQUAL "")
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} GENERIC) requires Qt's deployment support script from Qt6 Core")
    endif()
    if(NOT TARGET HyRemote::RemoteAccess)
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${target} GENERIC) expected shared runtime target HyRemote::RemoteAccess in this SDK")
    endif()

    _hyremote_resolve_generic_payload(_generic_plugin_file _generic_plugin_name)
    # Generic preserves the application's platform integration, so the native Qt platform plugin has to be in the
    # deployed tree as well. Two different payloads, two different directories, and neither substitutes for the
    # other: the generic payload makes HyRemote reachable with no code, and the native platform plugin is what keeps
    # the application on its normal platform identity. Without the native plugin a deployed Generic application
    # cannot start outside the Qt SDK at all, which would make the deployment look complete while remaining
    # SDK-dependent. The plugin is resolved through the same neutral resolver the QPA path uses, and its identity
    # comes from the target rather than from a platform-conditional file name.
    _hyremote_resolve_native_platform_payload(
        _native_platform_plugin_file _native_platform_plugin_name)
    _hyremote_runtime_deploy_dir(_runtime_deploy_dir)
    # The native platform plugin carries its own private Qt runtime dependency - the Linux xcb delegate is the
    # concrete case - so the shared bootstrap is given that plugin and produces the same closure it produces for the
    # QPA delegate.
    _hyremote_linux_private_runtime_bootstrap(
        "${_runtime_deploy_dir}" _linux_private_runtime_bootstrap "${_native_platform_plugin_name}")

    # Two payloads are copied into this deployment and both are relocated by the one shared deployed-plugin
    # relocation: the native platform plugin that keeps the application on its own platform identity, and the
    # Generic payload the application actually loads. A generic payload that kept the runtime path it was built
    # with resolved its own Qt and runtime dependencies outside the deployment, so the deployment only looked
    # complete on the machine that had built it.
    _hyremote_linux_deployed_plugin_relocation(
        platforms "${_native_platform_plugin_name}" _linux_platform_rpath_rewrite)
    _hyremote_linux_deployed_plugin_relocation(
        generic "${_generic_plugin_name}" _linux_generic_rpath_rewrite)

    _hyremote_security_runtime_deploy_fragment("${_runtime_deploy_dir}" _security_runtime_install)

    # A deployment stages the payload the product installs, not whatever file the build tree happens to hold: the
    # installed copy carries the runtime path the package declares, which is exactly the bounded anchor the shared
    # relocation above rewrites. Staging the build-tree copy instead carried the linker's own entries - including the
    # SDK the payload was built against - into the deployment, so a tree that looked complete still resolved against
    # the machine that produced it. A build whose own payload is not installed yet keeps the local target as its
    # fallback rather than turning a missing install step into a deployment failure.
    set(_generic_installed_payload_preference "")
    if(UNIX AND NOT APPLE)
        # The package variable states this layout where the package defines it; the fallback mirrors the install
        # layout the plugin target installs to, so a build whose examples were configured before the install rules
        # still stages the payload the product installs instead of the one the build tree holds.
        set(_generic_package_subdir "${HYREMOTE_PACKAGE_GENERIC_PLUGIN_SUBDIR}")
        if("${_generic_package_subdir}" STREQUAL "")
            include(GNUInstallDirs)
            set(_generic_package_subdir "${CMAKE_INSTALL_LIBDIR}/HyRemote/plugins/generic")
        endif()
        set(_generic_installed_payload_preference
"if(EXISTS \"\${QT_DEPLOY_PREFIX}/${_generic_package_subdir}/${_generic_plugin_name}\")
    set(_hyremote_generic_payload \"\${QT_DEPLOY_PREFIX}/${_generic_package_subdir}/${_generic_plugin_name}\")
endif()
")
    endif()

    set(_generic_script "${CMAKE_CURRENT_BINARY_DIR}/hyremote-generic-deploy-${target}-$<CONFIG>.cmake")
    file(GENERATE
        OUTPUT "${_generic_script}"
        CONTENT
"include(\"${QT_DEPLOY_SUPPORT}\")
set(_hyremote_generic_payload \"${_generic_plugin_file}\")
${_generic_installed_payload_preference}file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/\${QT_DEPLOY_PLUGINS_DIR}/platforms\" TYPE FILE FILES
    \"${_native_platform_plugin_file}\")
${_linux_platform_rpath_rewrite}file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/\${QT_DEPLOY_PLUGINS_DIR}/generic\" TYPE FILE FILES
    \"\${_hyremote_generic_payload}\")
${_linux_generic_rpath_rewrite}file(INSTALL DESTINATION \"\${QT_DEPLOY_PREFIX}/${_runtime_deploy_dir}\" TYPE FILE FILES \"$<TARGET_FILE:HyRemote::RemoteAccess>\")
${_linux_private_runtime_bootstrap}${_security_runtime_install}qt6_deploy_runtime_dependencies(
    EXECUTABLE \"\${QT_DEPLOY_BIN_DIR}/$<TARGET_FILE_NAME:${target}>\"
    ADDITIONAL_MODULES
    \"\${QT_DEPLOY_PLUGINS_DIR}/platforms/${_native_platform_plugin_name}\"
    \"\${QT_DEPLOY_PLUGINS_DIR}/generic/${_generic_plugin_name}\"
    ADDITIONAL_LIBRARIES
    \"${_runtime_deploy_dir}/$<TARGET_FILE_NAME:HyRemote::RemoteAccess>\"
)
")

    set(${output_var} "${_generic_script}" PARENT_SCOPE)
endfunction()

function(hyremote_deploy)
    set(options QML QPA GENERIC)
    set(oneValueArgs TARGET)
    set(multiValueArgs)
    cmake_parse_arguments(HYREMOTE_DEPLOY "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if(HYREMOTE_DEPLOY_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR
            "hyremote_deploy: unknown arguments: ${HYREMOTE_DEPLOY_UNPARSED_ARGUMENTS}")
    endif()
    if(NOT HYREMOTE_DEPLOY_TARGET)
        message(FATAL_ERROR "hyremote_deploy(TARGET <application> [QML] [QPA]) requires TARGET")
    endif()
    if(NOT TARGET "${HYREMOTE_DEPLOY_TARGET}")
        message(FATAL_ERROR "hyremote_deploy: '${HYREMOTE_DEPLOY_TARGET}' is not a CMake target")
    endif()

    # A deployed Linux application has to find the runtime this deployment carries beside it, and it has to do
    # that without a loader-path repair - the same promise the deployed platform plugin already keeps through its
    # own relative relocation. CMake's install step rewrites the executable's runtime path to INSTALL_RPATH and
    # strips the build-tree rpath when that property is empty, so the deployed runtime path is stated here,
    # relative to the application itself. Nothing is guessed: the deployed runtime lives in the Qt deploy lib
    # directory, which is the same directory this helper already stages the shared runtime into.
    if(UNIX AND NOT APPLE)
        include(GNUInstallDirs)
        set_property(TARGET "${HYREMOTE_DEPLOY_TARGET}" APPEND PROPERTY INSTALL_RPATH
            "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
    endif()

    _hyremote_target_is_local(HyRemote::RemoteAccess _hyremote_source_acquisition)

    # Installed acquisition already has one canonical #264 manifest. Carry that exact file into
    # the deployed application's executable directory so Runtime can correlate the loaded candidate
    # without source/build-tree knowledge or directory scanning. Source/add_subdirectory acquisition
    # has no canonical installed manifest and deliberately keeps deployment identity unavailable.
    if(NOT _hyremote_source_acquisition)
        get_property(_hyremote_installed_prefix GLOBAL PROPERTY HYREMOTE_INSTALLED_PACKAGE_PREFIX)
        set(_hyremote_install_manifest "${_hyremote_installed_prefix}/HYREMOTE-MANIFEST.txt")
        if(_hyremote_installed_prefix AND EXISTS "${_hyremote_install_manifest}")
            include(GNUInstallDirs)
            install(FILES "${_hyremote_install_manifest}" DESTINATION "${CMAKE_INSTALL_BINDIR}")
        endif()
    endif()

    if(HYREMOTE_DEPLOY_QML)
        if(_hyremote_source_acquisition AND NOT TARGET hyremote-qml)
            message(FATAL_ERROR
                "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} QML) requires a HyRemote QML payload; "
                "install/build HyRemote with HYREMOTE_BUILD_QML_API=ON")
        endif()
        if(NOT DEFINED HyRemote_QML_IMPORT_PATH OR "${HyRemote_QML_IMPORT_PATH}" STREQUAL "")
            message(FATAL_ERROR
                "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} QML) requires a HyRemote QML payload; "
                "install/build HyRemote with HYREMOTE_BUILD_QML_API=ON")
        endif()
        if(NOT IS_ABSOLUTE "${HyRemote_QML_IMPORT_PATH}")
            message(FATAL_ERROR
                "hyremote_deploy: HyRemote_QML_IMPORT_PATH must be an absolute QML import root")
        endif()
        if(NOT IS_DIRECTORY "${HyRemote_QML_IMPORT_PATH}")
            message(FATAL_ERROR
                "hyremote_deploy: HyRemote QML import root does not exist: ${HyRemote_QML_IMPORT_PATH}")
        endif()
        if(NOT IS_DIRECTORY "${HyRemote_QML_IMPORT_PATH}/HyRemote")
            message(FATAL_ERROR
                "hyremote_deploy: HyRemote QML module directory does not exist under import root: "
                "${HyRemote_QML_IMPORT_PATH}/HyRemote")
        endif()

        # Fail closed on a damaged installed SDK before generating Qt deployment scripts. Source
        # acquisition is validated by the concrete local backing target; installed acquisition is
        # validated through absolute package payload metadata without adding a public QML link target.
        _hyremote_resolve_qml_backing_payload(_hyremote_qml_backing_probe _hyremote_qml_backing_name_probe)
    endif()

    if(HYREMOTE_DEPLOY_QPA AND _hyremote_source_acquisition AND NOT TARGET HyRemote::QpaPlatform)
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} QPA) requires the current HyRemote source build "
            "to enable HYREMOTE_WITH_QPA_PROXY=ON; installed QPA metadata cannot satisfy a source deployment")
    endif()

    if(HYREMOTE_DEPLOY_GENERIC AND _hyremote_source_acquisition AND NOT TARGET hyremote-generic-plugin)
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} GENERIC) requires the current HyRemote source build "
            "to enable HYREMOTE_WITH_GENERIC_PLUGIN=ON; installed Generic metadata cannot satisfy a source deployment")
    endif()

    _hyremote_add_local_build_dependency(
        "${HYREMOTE_DEPLOY_TARGET}" HyRemote::RemoteAccess)
    if(HYREMOTE_DEPLOY_QPA)
        _hyremote_add_local_build_dependency(
            "${HYREMOTE_DEPLOY_TARGET}" HyRemote::QpaPlatform)
    endif()
    if(HYREMOTE_DEPLOY_GENERIC)
        _hyremote_add_local_build_dependency(
            "${HYREMOTE_DEPLOY_TARGET}" hyremote-generic-plugin)
    endif()
    if(HYREMOTE_DEPLOY_QML)
        get_property(_hyremote_qml_source_targets GLOBAL PROPERTY HYREMOTE_QML_SOURCE_DEPLOY_TARGETS)
        foreach(_hyremote_qml_source_target IN LISTS _hyremote_qml_source_targets)
            _hyremote_add_local_build_dependency(
                "${HYREMOTE_DEPLOY_TARGET}" "${_hyremote_qml_source_target}")
        endforeach()
    endif()

    if(HYREMOTE_DEPLOY_GENERIC AND HYREMOTE_DEPLOY_QPA)
        message(FATAL_ERROR
            "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} GENERIC QPA) is not a supported combination: the "
            "Generic Plugin keeps the application's native platform integration, while Transparent QPA replaces it")
    endif()

    if(HYREMOTE_DEPLOY_GENERIC)
        if(NOT _hyremote_source_acquisition
           AND DEFINED HyRemote_GENERIC_AVAILABLE AND NOT HyRemote_GENERIC_AVAILABLE)
            message(FATAL_ERROR
                "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} GENERIC) requested an SDK that was built without the Generic Plugin")
        endif()
        _hyremote_generate_generic_deploy_script(
            "${HYREMOTE_DEPLOY_TARGET}" _hyremote_supplemental_deploy_script)
    elseif(HYREMOTE_DEPLOY_QPA)
        if(NOT _hyremote_source_acquisition
           AND DEFINED HyRemote_QPA_AVAILABLE AND NOT HyRemote_QPA_AVAILABLE)
            message(FATAL_ERROR
                "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} QPA) requested an SDK that was built without Transparent QPA")
        endif()
        _hyremote_generate_qpa_deploy_script(
            "${HYREMOTE_DEPLOY_TARGET}" _hyremote_supplemental_deploy_script)
    elseif(TARGET HyRemote::RemoteAccess)
        _hyremote_generate_remoteaccess_deploy_script(
            "${HYREMOTE_DEPLOY_TARGET}" _hyremote_supplemental_deploy_script)
    endif()

    if(HYREMOTE_DEPLOY_QML)
        if(NOT COMMAND qt_generate_deploy_qml_app_script)
            message(FATAL_ERROR
                "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET} QML) requires Qt's "
                "qt_generate_deploy_qml_app_script(). Find Qt6 Qml before calling the helper.")
        endif()

        set_property(TARGET "${HYREMOTE_DEPLOY_TARGET}" APPEND PROPERTY
            QT_QML_IMPORT_PATH "${HyRemote_QML_IMPORT_PATH}")

        qt_generate_deploy_qml_app_script(
            TARGET "${HYREMOTE_DEPLOY_TARGET}"
            OUTPUT_SCRIPT _hyremote_qt_deploy_script
            NO_UNSUPPORTED_PLATFORM_ERROR
            DEPLOY_USER_QML_MODULES_ON_UNSUPPORTED_PLATFORM
        )
        install(SCRIPT "${_hyremote_qt_deploy_script}")
    else()
        if(COMMAND qt_generate_deploy_app_script)
            qt_generate_deploy_app_script(
                TARGET "${HYREMOTE_DEPLOY_TARGET}"
                OUTPUT_SCRIPT _hyremote_qt_deploy_script
                NO_UNSUPPORTED_PLATFORM_ERROR
            )
            install(SCRIPT "${_hyremote_qt_deploy_script}")
        elseif(HYREMOTE_DEPLOY_QPA OR (DEFINED _hyremote_supplemental_deploy_script AND NOT "${_hyremote_supplemental_deploy_script}" STREQUAL ""))
            message(FATAL_ERROR
                "hyremote_deploy(TARGET ${HYREMOTE_DEPLOY_TARGET}) requires Qt's qt_generate_deploy_app_script()")
        endif()
    endif()

    if(DEFINED _hyremote_supplemental_deploy_script AND
       NOT "${_hyremote_supplemental_deploy_script}" STREQUAL "")
        install(SCRIPT "${_hyremote_supplemental_deploy_script}")
    endif()
endfunction()
