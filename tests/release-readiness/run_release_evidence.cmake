# HyRemote V1 release evidence runner.
#
# This is the executable half of the release evidence path: #210/#109 require that the release candidate's
# deployment and consumption evidence is *actually produced*, and that a check which never ran counts as
# non-evidence. The fixtures and product-fit harnesses already exist in the repository; this runner is the single
# entry point that executes them on a clean deployment and records what happened.
#
# One command, one semantics, both reference operating systems:
#
#   ctest --test-dir build -R hyremote-release-readiness-deployment-evidence --output-on-failure
#
# or directly:
#
#   cmake -DHYREMOTE_SOURCE_DIR=<src> -DHYREMOTE_BUILD_DIR=<build> -P tests/release-readiness/run_release_evidence.cmake
#
# What it does, per evidence cell: prepare a clean prefix, install the product, acquire HyRemote the way the cell
# declares (installed package or source tree - never both), build the consumer, run it (or the cell's product-fit
# harness) under an explicitly constructed runtime search environment, and record the command, exit code, identity
# and result. Evidence is written under <build>/evidence/<run>/ and is never committed.
#
# Evidence binding: every record carries SOURCE_SHA, the exact git HEAD the evidence was produced from. Evidence is
# therefore bound to that SHA and cannot be reused as acceptance evidence for a different frozen candidate.
#
# Runtime isolation (the part #223's CI consolidation removed): the executed consumer never inherits the developer
# shell. PRODUCT_RUNTIME_PATH is built from the operating system's own directories plus the deployed tree only, and
# the harness's own interpreter (HARNESS_EXECUTOR) is captured absolutely *before* that path is narrowed, so the
# harness can run without leaking its interpreter location or any build tree, Qt SDK bin or development tool into
# the product's runtime search path. LD_LIBRARY_PATH is deliberately not set on Linux: the deployed contract must
# hold through the install RPATH.

cmake_minimum_required(VERSION 3.21)

foreach(required_var HYREMOTE_SOURCE_DIR HYREMOTE_BUILD_DIR)
    if(NOT DEFINED ${required_var})
        message(FATAL_ERROR "release-evidence: ${required_var} is required")
    endif()
endforeach()

if(NOT DEFINED EVIDENCE_DIR)
    set(EVIDENCE_DIR "${HYREMOTE_BUILD_DIR}/evidence")
endif()

# Cells may be selected with -DEVIDENCE_CELLS=a;b;c (default: every cell).
set(all_cells
    clean-install
    installed-sdk
    installed-qml
    installed-qml-qpa
    installed-qpa-product-fit
    source-consumer
    source-qpa-product-fit
    deploy-helper)

# Generic is a primary V0.1 surface, so its installed consumption is part of the evidence set rather than an
# optional extra: the two consumers are Widgets and Qt Quick, and both must actually run after deployment.
list(APPEND all_cells
    installed-generic-widgets
    installed-generic-quick
    installed-cpp-widgets
    installed-cpp-quick)

if(NOT DEFINED EVIDENCE_CELLS OR EVIDENCE_CELLS STREQUAL "")
    set(EVIDENCE_CELLS "${all_cells}")
endif()
# P01a is an opt-in production (tests OFF) qualification, not another
# tests-ON release-readiness regression or default full-matrix cell.
list(APPEND all_cells installed-control-abi)

# Every consumer cell consumes the clean install, so selecting one without the install would only fail for a reason
# that is not the product's. The install cell is therefore always included when any consumer cell is selected.
if(NOT "clean-install" IN_LIST EVIDENCE_CELLS)
    foreach(_cell IN LISTS EVIDENCE_CELLS)
        if(NOT _cell STREQUAL "clean-install")
            list(PREPEND EVIDENCE_CELLS "clean-install")
            break()
        endif()
    endforeach()
endif()

get_filename_component(HYREMOTE_SOURCE_DIR "${HYREMOTE_SOURCE_DIR}" ABSOLUTE)
get_filename_component(HYREMOTE_BUILD_DIR "${HYREMOTE_BUILD_DIR}" ABSOLUTE)
get_filename_component(EVIDENCE_DIR "${EVIDENCE_DIR}" ABSOLUTE)

# ---------------------------------------------------------------- identity (recorded once, copied into each cell)

execute_process(COMMAND git -C "${HYREMOTE_SOURCE_DIR}" rev-parse HEAD
                OUTPUT_VARIABLE SOURCE_SHA OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git -C "${HYREMOTE_SOURCE_DIR}" status --porcelain
                OUTPUT_VARIABLE SOURCE_DIRTY OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(SOURCE_DIRTY STREQUAL "")
    set(SOURCE_TREE_STATE "clean")
else()
    set(SOURCE_TREE_STATE "dirty")
endif()

file(READ "${HYREMOTE_BUILD_DIR}/CMakeCache.txt" _cache)
set(_qpa_a0_qualification OFF)
file(STRINGS "${HYREMOTE_BUILD_DIR}/CMakeCache.txt" _a0_cache_entries REGEX "^HYREMOTE_QPA_QUALIFY_6121[:=]")
list(LENGTH _a0_cache_entries _a0_cache_count)
if(NOT _a0_cache_count EQUAL 1 OR NOT _a0_cache_entries MATCHES "^HYREMOTE_QPA_QUALIFY_6121:BOOL=(ON|OFF)$")
    message(FATAL_ERROR "Cannot establish A0 qualification state: missing/duplicate/noncanonical BOOL cache value")
endif()
set(_a0_cache_value "${CMAKE_MATCH_1}")
file(STRINGS "${HYREMOTE_BUILD_DIR}/CMakeCache.txt" _a1_cache_entries REGEX "^HYREMOTE_QPA_QUALIFY_6121_WINDOWS[:=]")
list(LENGTH _a1_cache_entries _a1_cache_count)
if(NOT _a1_cache_count EQUAL 1 OR NOT _a1_cache_entries MATCHES "^HYREMOTE_QPA_QUALIFY_6121_WINDOWS:BOOL=(ON|OFF)$")
    message(FATAL_ERROR "Cannot establish A1 qualification state: missing/duplicate/noncanonical BOOL cache value")
endif()
set(_a1_cache_value "${CMAKE_MATCH_1}")
if(_a1_cache_value STREQUAL "ON" AND _a0_cache_value STREQUAL "ON")
    message(FATAL_ERROR "A0 and A1 qualification cannot be combined")
endif()

if(_a0_cache_value STREQUAL "ON" OR _a1_cache_value STREQUAL "ON")
    set(_qpa_a0_qualification ON)
    foreach(_cell IN LISTS EVIDENCE_CELLS)
        if(NOT _cell MATCHES "^(clean-install|installed-qpa-product-fit|source-qpa-product-fit)$")
            message(FATAL_ERROR "A0 qualification-only evidence cannot admit production release cell ${_cell}")
        endif()
    endforeach()
    message(STATUS "A0 qualification-only evidence; not a production release admission")
endif()

string(REGEX MATCH "CMAKE_CXX_COMPILER:[^=]*=([^\n]*)" _m "${_cache}")
set(TOOLCHAIN "${CMAKE_MATCH_1}")
string(REGEX MATCH "CMAKE_C_COMPILER:[^=]*=([^\n]*)" _m "${_cache}")
set(TOOLCHAIN_C "${CMAKE_MATCH_1}")
string(REGEX MATCH "CMAKE_PREFIX_PATH:[^=]*=([^\n]*)" _m "${_cache}")
set(QT_PREFIX_CACHE "${CMAKE_MATCH_1}")

# Consumers must be built by the same toolchain as the product they consume, otherwise a mixed-compiler link
# failure would masquerade as a deployment defect. The compiler identity is taken from the product's own cache.
set(CONSUMER_TOOLCHAIN_ARGS "")
# A1 has an explicit single-config ABI contract. The consumer must not
# silently pick Windows' default Visual Studio multi-config generator.
# Read the actual source cache identity and propagate the same generator
# only for A1; ordinary and Linux A0 evidence retain their existing paths.
if(_a1_cache_value STREQUAL "ON")
    file(STRINGS "${HYREMOTE_BUILD_DIR}/CMakeCache.txt" _a1_generators REGEX "^CMAKE_GENERATOR:INTERNAL=")
    list(LENGTH _a1_generators _a1_generator_count)
    if(NOT _a1_generator_count EQUAL 1
       OR NOT _a1_generators MATCHES "^CMAKE_GENERATOR:INTERNAL=(Ninja|NMake Makefiles|NMake Makefiles JOM)$")
        message(FATAL_ERROR "A1 evidence requires a single actual native Windows single-config generator")
    endif()
    set(_a1_generator "${CMAKE_MATCH_1}")
    list(APPEND CONSUMER_TOOLCHAIN_ARGS "-G" "${_a1_generator}")
endif()

if(TOOLCHAIN_C)
    list(APPEND CONSUMER_TOOLCHAIN_ARGS "-DCMAKE_C_COMPILER=${TOOLCHAIN_C}")
endif()
if(TOOLCHAIN)
    list(APPEND CONSUMER_TOOLCHAIN_ARGS "-DCMAKE_CXX_COMPILER=${TOOLCHAIN}")
endif()

# Qt identity: prefer the exact version the product was configured against.
set(QT_IDENTITY "unknown")
foreach(_qt_hint IN LISTS QT_PREFIX_CACHE)
    if(EXISTS "${_qt_hint}/lib/cmake/Qt6/Qt6ConfigVersion.cmake" OR EXISTS "${_qt_hint}/lib/cmake/Qt6/Qt6Config.cmake")
        set(QT_IDENTITY "${_qt_hint} (configured prefix)")
        break()
    endif()
endforeach()

if(CMAKE_HOST_SYSTEM_PROCESSOR)
    set(HOST_ARCH "${CMAKE_HOST_SYSTEM_PROCESSOR}")
elseif(DEFINED ENV{PROCESSOR_ARCHITECTURE})
    set(HOST_ARCH "$ENV{PROCESSOR_ARCHITECTURE}")
else()
    set(HOST_ARCH "unknown")
endif()

string(TIMESTAMP RUN_STAMP "%Y%m%d-%H%M%S" UTC)
string(TIMESTAMP RUN_ISO "%Y-%m-%dT%H:%M:%SZ" UTC)
# The run directory has to be unique per invocation, not just per second: several evidence configurations run
# concurrently under one ctest invocation, and two of them starting within the same second would otherwise share a
# prefix and race inside cmake --install (file INSTALL cannot set modification time because the other process is
# still writing the same file). The stamp keeps the ordering readable; the random suffix keeps the directory private.
string(RANDOM LENGTH 6 ALPHABET 0123456789abcdef _evidence_run_suffix)
set(RUN_DIR "${EVIDENCE_DIR}/${RUN_STAMP}-${SOURCE_SHA}-${_evidence_run_suffix}")

# Harness executor: captured absolutely before any product runtime path is constructed. Its directory is never
# added to PRODUCT_RUNTIME_PATH.
find_program(HARNESS_EXECUTOR NAMES python python3)
if(NOT HARNESS_EXECUTOR)
    set(HARNESS_EXECUTOR "")
endif()

# Product runtime path: the operating system's own directories plus the deployed tree, nothing else.
if(WIN32)
    set(OS_RUNTIME_PATH "$ENV{SystemRoot}\\System32;$ENV{SystemRoot}")
    set(RUNTIME_PATH_SEP ";")
else()
    set(OS_RUNTIME_PATH "/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin")
    set(RUNTIME_PATH_SEP ":")
endif()

# ---------------------------------------------------------------- helpers

set(RESULTS "")          # "cell=RESULT" lines for the summary
set(FAILED_CELLS "")
set(SKIPPED_CELLS "")

function(evidence_dir_for cell)
    set(_dir "${RUN_DIR}/${cell}")
    file(MAKE_DIRECTORY "${_dir}")
    set(${cell}_EVIDENCE_DIR "${_dir}" PARENT_SCOPE)
endfunction()

# record(cell key value) -> appends "key=value" to <cell>/evidence.txt
function(record cell key value)
    file(APPEND "${RUN_DIR}/${cell}/evidence.txt" "${key}=${value}\n")
endfunction()

function(record_common cell acquisition_mode prefix consumer)
    record("${cell}" "SCHEMA" "hyremote-release-evidence/1")
    if(_qpa_a0_qualification)
        record("${cell}" "QPA_QUALIFICATION_ONLY" "ON")
    endif()
    record("${cell}" "CELL" "${cell}")
    record("${cell}" "SOURCE_SHA" "${SOURCE_SHA}")
    record("${cell}" "SOURCE_TREE_STATE" "${SOURCE_TREE_STATE}")
    record("${cell}" "REPOSITORY" "HyRemote")
    record("${cell}" "OS" "${CMAKE_HOST_SYSTEM_NAME}")
    record("${cell}" "ARCHITECTURE" "${HOST_ARCH}")
    record("${cell}" "TOOLCHAIN" "${TOOLCHAIN}")
    record("${cell}" "QT_IDENTITY" "${QT_IDENTITY}")
    record("${cell}" "BUILD_DIR" "${HYREMOTE_BUILD_DIR}")
    record("${cell}" "ACQUISITION_MODE" "${acquisition_mode}")
    record("${cell}" "INSTALL_PREFIX" "${prefix}")
    record("${cell}" "CONSUMER" "${consumer}")
    record("${cell}" "TIMESTAMP" "${RUN_ISO}")
endfunction()

# record_runtime_env(cell path_value) - the runtime search environment the executed process actually saw.
function(record_runtime_env cell path_value)
    record("${cell}" "PRODUCT_RUNTIME_PATH" "${path_value}")
    record("${cell}" "HARNESS_EXECUTOR" "${HARNESS_EXECUTOR}")
    if(WIN32)
        record("${cell}" "RUNTIME_ENV_NOTE" "PATH limited to OS directories plus the deployed tree; no build tree, no Qt SDK bin, no Python directory")
    else()
        record("${cell}" "RUNTIME_ENV_NOTE" "PATH limited to OS directories plus the deployed tree; LD_LIBRARY_PATH is not set, so the install RPATH must carry the product runtime")
    endif()
endfunction()

# execute the given command with an explicitly constructed PATH, capturing output and exit code.
function(run_capture cell label path_value)
    execute_process(
        COMMAND ${CMAKE_COMMAND} -E env
                --unset=LD_LIBRARY_PATH
                --unset=QT_PLUGIN_PATH
                --unset=QT_QPA_PLATFORM_PLUGIN_PATH
                --unset=QML_IMPORT_PATH
                --unset=QML2_IMPORT_PATH
                "PATH=${path_value}"
                ${ARGN}
        RESULT_VARIABLE _result
        OUTPUT_VARIABLE _out
        ERROR_VARIABLE _err
        WORKING_DIRECTORY "${RUN_DIR}/${cell}")
    string(REPLACE ";" " " _cmd_text "${ARGN}")
    set(_log "${RUN_DIR}/${cell}/${label}.log")
    file(WRITE "${_log}" "COMMAND=${_cmd_text}\nPATH=${path_value}\nEXIT_CODE=${_result}\n--- stdout ---\n${_out}\n--- stderr ---\n${_err}\n")
    record("${cell}" "${label}_COMMAND" "${_cmd_text}")
    record("${cell}" "${label}_EXIT_CODE" "${_result}")
    set(${cell}_result "${_result}" PARENT_SCOPE)
    if(NOT _result EQUAL 0)
        message(STATUS "release-evidence: ${cell}: ${label} failed (exit ${_result}); see ${_log}")
        # Echo this step's own log body - and only the failing step's, never the successful ones - so the chain is
        # readable end to end: the ctest log, the echo the build system performs on failure, the uploaded artifact
        # and the evidence summary all carry the real command, output and exit code instead of a pointer to a file
        # that nothing outside the runner can open.
        file(READ "${_log}" _failed_step_log)
        string(STRIP "${_failed_step_log}" _failed_step_log)
        message(STATUS "--- begin ${label}.log ---")
        message(STATUS "${_failed_step_log}")
        message(STATUS "--- end ${label}.log ---")
    endif()
endfunction()

# configure/build/install steps legitimately need the developer toolchain (compiler, CMake, generator), so they
# run with the inherited environment. The isolation requirement applies to the *executed product*: only the run and
# product-fit steps below use PRODUCT_RUNTIME_PATH, and only those are recorded with the runtime search environment.
# deployed_elf_paths(cell deployed_root) - the shared deployed-ELF truth check for every payload a deployment
# stages: each shipped artifact must carry a relocatable runtime path rather than one that names the build tree,
# the source tree or the SDK it was built against. Linux states that contract through DT_RPATH/DT_RUNPATH, and the
# check reads the artifact's own entries instead of what this host happens to resolve, so a payload cannot pass
# merely because the machine that produced it still has the directories it named. Windows resolves a deployed
# plugin from the application's own directory, so there is no runtime path to inspect there.
function(deployed_elf_paths cell deployed_root)
    if(NOT UNIX OR APPLE OR NOT EXISTS "${deployed_root}")
        return()
    endif()
    run_capture("${cell}" "deployed_elf_paths" "${OS_RUNTIME_PATH}"
        "${HARNESS_EXECUTOR}" "${HYREMOTE_SOURCE_DIR}/tests/release-readiness/verify_linux_deployed_elf_paths.py"
        --prefix "${deployed_root}" --scan)
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "a deployed payload carries an absolute build/source/SDK runtime path")
        message(FATAL_ERROR
            "release-evidence: ${cell}: a deployed payload carries an absolute build/source/SDK runtime path; "
            "see ${RUN_DIR}/${cell}/deployed_elf_paths.log")
    endif()
endfunction()

function(run_toolchain cell label)
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE _result
        OUTPUT_VARIABLE _out
        ERROR_VARIABLE _err
        WORKING_DIRECTORY "${RUN_DIR}/${cell}")
    string(REPLACE ";" " " _cmd_text "${ARGN}")
    set(_log "${RUN_DIR}/${cell}/${label}.log")
    file(WRITE "${_log}" "COMMAND=${_cmd_text}\nENVIRONMENT=toolchain (inherited)\nEXIT_CODE=${_result}\n--- stdout ---\n${_out}\n--- stderr ---\n${_err}\n")
    record("${cell}" "${label}_COMMAND" "${_cmd_text}")
    record("${cell}" "${label}_EXIT_CODE" "${_result}")
    set(${cell}_result "${_result}" PARENT_SCOPE)
    if(NOT _result EQUAL 0)
        message(STATUS "release-evidence: ${cell}: ${label} failed (exit ${_result}); see ${_log}")
        # Echo this step's own log body - and only the failing step's, never the successful ones - so the chain is
        # readable end to end: the ctest log, the echo the build system performs on failure, the uploaded artifact
        # and the evidence summary all carry the real command, output and exit code instead of a pointer to a file
        # that nothing outside the runner can open.
        file(READ "${_log}" _failed_step_log)
        string(STRIP "${_failed_step_log}" _failed_step_log)
        message(STATUS "--- begin ${label}.log ---")
        message(STATUS "${_failed_step_log}")
        message(STATUS "--- end ${label}.log ---")
    endif()
endfunction()

function(fail_cell cell reason)
    record("${cell}" "RESULT" "FAIL")
    record("${cell}" "FAILURE" "${reason}")
    file(APPEND "${RUN_DIR}/summary.txt" "${cell}=FAIL (${reason})\n")
    set(FAILED_CELLS "${FAILED_CELLS};${cell}" PARENT_SCOPE)
endfunction()

function(pass_cell cell)
    record("${cell}" "RESULT" "PASS")
    file(APPEND "${RUN_DIR}/summary.txt" "${cell}=PASS\n")
endfunction()

function(skip_cell cell reason)
    evidence_dir_for("${cell}")
    record("${cell}" "SCHEMA" "hyremote-release-evidence/1")
    record("${cell}" "SOURCE_SHA" "${SOURCE_SHA}")
    record("${cell}" "RESULT" "SKIPPED")
    record("${cell}" "REASON" "${reason}")
    file(APPEND "${RUN_DIR}/summary.txt" "${cell}=SKIPPED (${reason})\n")
endfunction()

message(STATUS "release-evidence: run ${RUN_STAMP} for ${SOURCE_SHA} (${SOURCE_TREE_STATE})")
message(STATUS "release-evidence: evidence output ${RUN_DIR}")
file(MAKE_DIRECTORY "${RUN_DIR}")
file(WRITE "${RUN_DIR}/run.txt"
    "SCHEMA=hyremote-release-evidence/1\nSOURCE_SHA=${SOURCE_SHA}\nSOURCE_TREE_STATE=${SOURCE_TREE_STATE}\nTIMESTAMP=${RUN_ISO}\nOS=${CMAKE_HOST_SYSTEM_NAME}\nARCHITECTURE=${CMAKE_HOST_SYSTEM_PROCESSOR}\nTOOLCHAIN=${TOOLCHAIN}\nQT_IDENTITY=${QT_IDENTITY}\nSOURCE_TREE=${HYREMOTE_SOURCE_DIR}\nBUILD_TREE=${HYREMOTE_BUILD_DIR}\nHARNESS_EXECUTOR=${HARNESS_EXECUTOR}\n")
file(WRITE "${RUN_DIR}/summary.txt" "")

set(INSTALL_PREFIX "${RUN_DIR}/prefix")

# CMAKE_PREFIX_PATH is a CMake **list**, so its entries are separated by the CMake list separator and never by the
# operating system's runtime search-path separator. The two differ on Linux (':' versus ';'), and reusing the
# runtime separator here produced a single bogus entry such as "<install-prefix>:<qt-prefix>": the consumer's
# find_package(HyRemote) and find_package(Qt6) then failed before it could configure at all, while the identical
# code passed on Windows only because there both separators happen to be ';'. The value crosses two expansions -
# the runner's ARGN command list and the -D argument itself - so the list separator is escaped here and unescaped
# once more on the way to the child process.
set(_consumer_prefix_list "${INSTALL_PREFIX};${QT_PREFIX_CACHE}")
string(REPLACE ";" "\\;" _consumer_prefix_list "${_consumer_prefix_list}")

# The consumer projects are built in one named configuration, and whether that is a CMake *build type* (single
# configuration generator) or a *configuration* (multi-configuration generator) depends on the generator the
# consumer ends up with, which the harness does not choose. A multi-config generator writes artifacts into a
# per-configuration directory and then needs --config on build and install alike: passing it to neither, as this
# harness did, makes the install step look for build/Release/<consumer> when the build put the binary somewhere
# else, which is what the hosted Windows lane reported. Single-configuration generators accept --config as well and
# ignore it, so the argument is declared once and passed to both steps rather than to one of them: configure, build
# and install therefore cannot disagree about which configuration is being exercised.
set(CONSUMER_CONFIGURATION "Release")
set(CONSUMER_CONFIG_ARGS --config "${CONSUMER_CONFIGURATION}")

# ---------------------------------------------------------------- acquisition auditing

# Path normalisation, the single cache-field reader and the per-entry acquisition audit live in
# acquisition_audit.cmake, so the same decision logic can be exercised without configuring or building a product. The
# runner includes it instead of carrying a second copy that would be free to disagree with the copy under test.
include("${CMAKE_CURRENT_LIST_DIR}/acquisition_audit.cmake")

# stage_consumer_source(<cell> <fixture> <out_dir_var>) - the executed consumer must not be built from the repository.
#
# The checked-in directory is the test definition and stays in the repository; what is configured, built, deployed and
# run is a copy staged under this run's own scratch space. Without that step, configuring "-S <repository>/tests/..."
# means the consumer's own source is acquired from the product source tree, and counting how many cache lines mention
# that tree cannot make the claim true.
function(stage_consumer_source cell fixture out_var)
    set(_staged "${RUN_DIR}/${cell}/source")
    file(REMOVE_RECURSE "${_staged}")
    file(MAKE_DIRECTORY "${_staged}")
    file(COPY "${HYREMOTE_SOURCE_DIR}/${fixture}/" DESTINATION "${_staged}")
    file(GLOB _staged_entries "${_staged}/*")
    if(NOT _staged_entries)
        fail_cell("${cell}" "staging ${fixture} produced no consumer source under ${_staged}")
        set(${out_var} "" PARENT_SCOPE)
        return()
    endif()
    record("${cell}" "CONSUMER_FIXTURE" "${fixture}")
    record("${cell}" "CONSUMER_SOURCE_DIR" "${_staged}")
    set(${out_var} "${_staged}" PARENT_SCOPE)
endfunction()

# audit_consumer_acquisition(<cell> <build_dir>) - what the consumer acquired, and from where.
#
# This is the acquisition half of the evidence, and it is deliberately separate from the runtime half: proving the
# deployed tree runs in isolation does not prove anything about which CMake package the consumer resolved against.
# Two positive facts are required and recorded - HyRemote resolved from this run's clean install prefix, and Qt
# resolved from the Qt prefix the product itself was configured against - and the source/build-tree counters then
# count acquisition-relevant cache fields only, not every line that happens to mention a path.
function(audit_consumer_acquisition cell build_dir)
    set(_cache "${build_dir}/CMakeCache.txt")
    if(NOT EXISTS "${_cache}")
        fail_cell("${cell}" "consumer configure produced no CMakeCache.txt at ${_cache}")
        return()
    endif()

    cache_field("${_cache}" "HyRemote_DIR" _hyremote_dir_raw)
    cache_field("${_cache}" "Qt6_DIR" _qt6_dir_raw)
    cache_field("${_cache}" "Qt5_DIR" _qt5_dir_raw)
    cache_field("${_cache}" "CMAKE_PREFIX_PATH" _consumer_prefix_raw)
    if(_qt6_dir_raw STREQUAL "")
        set(_qt6_dir_raw "${_qt5_dir_raw}")
    endif()
    if(_hyremote_dir_raw STREQUAL "" OR _qt6_dir_raw STREQUAL "")
        fail_cell("${cell}" "consumer cache records no resolved HyRemote_DIR or Qt directory acquisition")
        return()
    endif()

    normalize_path("${_hyremote_dir_raw}" _hyremote_dir)
    normalize_path("${_qt6_dir_raw}" _qt6_dir)
    normalize_path("${INSTALL_PREFIX}" _install_root)
    record("${cell}" "HYREMOTE_DIR" "${_hyremote_dir}")
    record("${cell}" "QT6_DIR" "${_qt6_dir}")
    record("${cell}" "CONSUMER_CMAKE_PREFIX_PATH" "${_consumer_prefix_raw}")

    path_is_under("${_hyremote_dir}" "${_install_root}" _hyremote_in_install)
    if(NOT _hyremote_in_install)
        fail_cell("${cell}"
            "consumer resolved HyRemote_DIR ${_hyremote_dir} outside the clean install prefix ${_install_root}")
        return()
    endif()

    # Qt must come from the prefix this lane selected, which is the prefix the product itself was configured against.
    set(_qt_in_selected_prefix FALSE)
    foreach(_qt_root IN LISTS QT_PREFIX_CACHE)
        path_is_under("${_qt6_dir}" "${_qt_root}" _qt_under_root)
        if(_qt_under_root)
            set(_qt_in_selected_prefix TRUE)
            break()
        endif()
    endforeach()
    record("${cell}" "QT_SELECTED_PREFIX" "${QT_PREFIX_CACHE}")
    if(NOT _qt_in_selected_prefix)
        fail_cell("${cell}"
            "consumer resolved Qt6_DIR ${_qt6_dir} outside the selected Qt prefix ${QT_PREFIX_CACHE}")
        return()
    endif()

    # Acquisition fields only: a CMake package, include, library or plugin path that points into the product source
    # tree or the product build tree is acquisition from there. The judgement is per cache-value element rather than
    # per cache line: a mixed value such as "<run-prefix>;<forbidden-path>" contains this run's own path, so a
    # line-level skip reads it as a clean acquisition while the forbidden element sits behind it. The run's own tree is
    # allowed, because the run lives inside the build tree by construction and the staged consumer source is its own
    # input.
    audit_acquisition_entries("${_cache}" "${RUN_DIR}" "${HYREMOTE_SOURCE_DIR}" "${HYREMOTE_BUILD_DIR}"
        _source_tree_hits _build_tree_hits)
    record("${cell}" "SOURCE_TREE_DEPENDENCY_COUNT" "${_source_tree_hits}")
    record("${cell}" "BUILD_TREE_DEPENDENCY_COUNT" "${_build_tree_hits}")
    record("${cell}" "SOURCE_TREE_DEP_COUNT" "${_source_tree_hits}")
    record("${cell}" "BUILD_TREE_DEP_COUNT" "${_build_tree_hits}")
    if(NOT _source_tree_hits EQUAL 0 OR NOT _build_tree_hits EQUAL 0)
        fail_cell("${cell}"
            "consumer acquired HyRemote from the product source tree (${_source_tree_hits}) or build tree "
            "(${_build_tree_hits})")
        return()
    endif()
    set(${cell}_acquisition_ok TRUE PARENT_SCOPE)
endfunction()

# record_runtime_isolation(<cell> <deployed_root>) - the runtime half, stated separately from acquisition.
function(record_runtime_isolation cell deployed_root)
    record("${cell}" "RUNTIME_DEPLOYED_TREE" "${deployed_root}")
    file(GLOB _shared_runtime "${deployed_root}/bin/*RemoteAccess*" "${deployed_root}/lib/*RemoteAccess*")
    list(LENGTH _shared_runtime _shared_runtime_count)
    record("${cell}" "RUNTIME_SHARED_RUNTIME_COUNT" "${_shared_runtime_count}")
    if(NOT _shared_runtime_count EQUAL 1)
        fail_cell("${cell}" "deployed tree must carry exactly one shared RemoteAccess runtime, found ${_shared_runtime_count}")
        return()
    endif()
    set(${cell}_runtime_ok TRUE PARENT_SCOPE)
endfunction()

foreach(cell IN LISTS EVIDENCE_CELLS)
    if(NOT cell IN_LIST all_cells)
        message(FATAL_ERROR "release-evidence: unknown evidence cell '${cell}'")
    endif()
    evidence_dir_for("${cell}")
endforeach()

# ---------------------------------------------------------------- clean-install

if("clean-install" IN_LIST EVIDENCE_CELLS)
    set(cell "clean-install")
    file(REMOVE_RECURSE "${INSTALL_PREFIX}")
    record_common("${cell}" "N/A (product install)" "${INSTALL_PREFIX}" "HyRemote product payload")
    run_toolchain("${cell}" "install"
        "${CMAKE_COMMAND}" --install "${HYREMOTE_BUILD_DIR}" --prefix "${INSTALL_PREFIX}")
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "product install into a clean prefix failed")
    else()
        set(_qualification_manifest "${INSTALL_PREFIX}/HYREMOTE-MANIFEST.txt")
        if(NOT EXISTS "${_qualification_manifest}")
            message(FATAL_ERROR "Clean install has no canonical manifest to verify qualification state")
        endif()
        file(STRINGS "${_qualification_manifest}" _qualification_markers REGEX "^QPA_QUALIFICATION_ONLY=")
        if(_qpa_a0_qualification)
            if(NOT _qualification_markers STREQUAL "QPA_QUALIFICATION_ONLY=ON")
                message(FATAL_ERROR "A0 qualification manifest is missing or inconsistent with build cache")
            endif()
        elseif(_qualification_markers AND NOT _qualification_markers STREQUAL "QPA_QUALIFICATION_ONLY=OFF")
            message(FATAL_ERROR "Non-A0 evidence refuses qualification-marked or inconsistent install")
        endif()
        file(GLOB_RECURSE _installed RELATIVE "${INSTALL_PREFIX}" "${INSTALL_PREFIX}/*")
        list(LENGTH _installed _installed_count)
        record("${cell}" "INSTALLED_ENTRIES" "${_installed_count}")
        record("${cell}" "ARTIFACT_IDENTITY" "prefix=${INSTALL_PREFIX}; entries=${_installed_count}")
        if(_installed_count EQUAL 0)
            fail_cell("${cell}" "clean install produced no artifacts")
        else()
            pass_cell("${cell}")
        endif()
    endif()
endif()

# ---------------------------------------------------------------- installed consumers

# configure + build + install + run one installed consumer cell.
# acquire_installed(cell fixture_dir extra_configure_args...)
function(acquire_installed cell fixture)
    set(_build "${RUN_DIR}/${cell}/build")
    file(MAKE_DIRECTORY "${_build}")
    run_toolchain("${cell}" "configure"
        "${CMAKE_COMMAND}" -S "${HYREMOTE_SOURCE_DIR}/${fixture}" -B "${_build}"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DCMAKE_PREFIX_PATH=${_consumer_prefix_list}"
            ${CONSUMER_TOOLCHAIN_ARGS}
            ${ARGN})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "installed consumer configure failed")
        set(FAILED_CELLS "${FAILED_CELLS}" PARENT_SCOPE)
        return()
    endif()
    run_toolchain("${cell}" "build" "${CMAKE_COMMAND}" --build "${_build}" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "installed consumer build failed")
        set(FAILED_CELLS "${FAILED_CELLS}" PARENT_SCOPE)
        return()
    endif()
    run_toolchain("${cell}" "install"
        "${CMAKE_COMMAND}" --install "${_build}" --prefix "${RUN_DIR}/${cell}/deployed" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "installed consumer deployment failed")
        set(FAILED_CELLS "${FAILED_CELLS}" PARENT_SCOPE)
        return()
    endif()
    set(${cell}_deployed "${RUN_DIR}/${cell}/deployed" PARENT_SCOPE)
    pass_cell("${cell}")
endfunction()

if("installed-control-abi" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-control-abi")
    set(_fixture "tests/consumer-installed-control-abi")
    record_common("${cell}" "INSTALLED_C11_DECLARATIONS_ONLY" "${INSTALL_PREFIX}" "${_fixture}")
    if(NOT _cache MATCHES "(^|\n)HYREMOTE_BUILD_TESTS:BOOL=OFF(\n|$)" OR
       NOT SOURCE_TREE_STATE STREQUAL "clean" OR SOURCE_SHA STREQUAL "")
        fail_cell("${cell}" "P01a requires an exact clean production build with tests OFF")
    elseif("clean-install" IN_LIST FAILED_CELLS)
        fail_cell("${cell}" "clean production install failed")
    else()
        set(_manifest "${INSTALL_PREFIX}/HYREMOTE-MANIFEST.txt")
        string(REGEX MATCH "(^|\n)CMAKE_INSTALL_INCLUDEDIR:PATH=([^\n]*)" _match "${_cache}")
        set(_includedir "${CMAKE_MATCH_2}")
        set(_include "${INSTALL_PREFIX}/${_includedir}")
        set(_header "${_include}/HyRemote/hycontrolabi_v1.h")
        file(GLOB_RECURSE _private_validator "${INSTALL_PREFIX}/*hycontrolabivalidation_p.h")
        if(NOT EXISTS "${_manifest}" OR NOT EXISTS "${_header}" OR _private_validator OR
           _includedir STREQUAL "" OR IS_ABSOLUTE "${_includedir}")
            fail_cell("${cell}" "production manifest/public header missing or private validator installed")
        else()
            file(READ "${_manifest}" _manifest_text)
            if(NOT _manifest_text MATCHES "(^|\n)SOURCE_SHA=${SOURCE_SHA}(\n|$)")
                fail_cell("${cell}" "production manifest is not bound to the current source SHA")
            else()
                file(SHA256 "${_manifest}" _manifest_sha)
                file(SHA256 "${_header}" _header_sha)
                file(SHA256 "${HYREMOTE_SOURCE_DIR}/src/runtime/include/HyRemote/hycontrolabi_v1.h" _source_header_sha)
                record("${cell}" "MANIFEST_SHA256" "${_manifest_sha}")
                record("${cell}" "INSTALLED_HEADER_SHA256" "${_header_sha}")
                record("${cell}" "PRODUCTION_TESTS" "OFF")
                if(NOT _header_sha STREQUAL _source_header_sha)
                    fail_cell("${cell}" "installed declaration differs from approved source header")
                elseif(NOT TOOLCHAIN_C)
                    fail_cell("${cell}" "production C compiler identity unavailable")
                else()
                    stage_consumer_source("${cell}" "${_fixture}" _staged)
                    set(_build "${RUN_DIR}/${cell}/build")
                    set(_deployed "${RUN_DIR}/${cell}/deployed")
                    run_toolchain("${cell}" "configure" "${CMAKE_COMMAND}" -S "${_staged}" -B "${_build}"
                        "-DCMAKE_BUILD_TYPE=Release" "-DCMAKE_C_COMPILER=${TOOLCHAIN_C}"
                        "-DHYREMOTE_CONTROL_ABI_INCLUDE=${_include}")
                    if(${cell}_result EQUAL 0)
                        run_toolchain("${cell}" "build" "${CMAKE_COMMAND}" --build "${_build}" ${CONSUMER_CONFIG_ARGS})
                    endif()
                    if(${cell}_result EQUAL 0)
                        run_toolchain("${cell}" "deploy" "${CMAKE_COMMAND}" --install "${_build}"
                            --prefix "${_deployed}" ${CONSUMER_CONFIG_ARGS})
                    endif()
                    if(${cell}_result EQUAL 0)
                        set(_path "${_deployed}/bin${RUNTIME_PATH_SEP}${OS_RUNTIME_PATH}")
                        record_runtime_env("${cell}" "${_path}")
                        run_capture("${cell}" "run" "${_path}" "${_deployed}/bin/hyremote-installed-control-abi-consumer")
                    endif()
                    if(${cell}_result EQUAL 0)
                        # Inspect actual production binaries: declarations introduce no
                        # provider/query/validator export or proprietary dependency.
                        if(WIN32)
                            file(GLOB_RECURSE _runtimes "${INSTALL_PREFIX}/*HyRemoteRemoteAccess.dll")
                            find_program(_abi_inspector dumpbin)
                            set(_export_args /EXPORTS)
                            set(_dependency_args /DEPENDENTS)
                        else()
                            file(GLOB_RECURSE _runtimes "${INSTALL_PREFIX}/*HyRemoteRemoteAccess.so")
                            find_program(_abi_inspector nm)
                            find_program(_dependency_inspector readelf)
                            set(_export_args -D --defined-only)
                            set(_dependency_args -d)
                        endif()
                        list(LENGTH _runtimes _runtime_count)
                        if(NOT _runtime_count EQUAL 1 OR NOT _abi_inspector OR
                           (NOT WIN32 AND NOT _dependency_inspector))
                            fail_cell("${cell}" "production runtime binary or platform inspector missing")
                        else()
                            list(GET _runtimes 0 _runtime)
                            if(WIN32)
                                set(_dependency_inspector "${_abi_inspector}")
                            endif()
                            run_toolchain("${cell}" "exports" "${_abi_inspector}" ${_export_args} "${_runtime}")
                            if(${cell}_result EQUAL 0)
                                run_toolchain("${cell}" "dependencies" "${_dependency_inspector}" ${_dependency_args} "${_runtime}")
                            endif()
                            if(${cell}_result EQUAL 0)
                                file(READ "${RUN_DIR}/${cell}/exports.log" _exports)
                                file(READ "${RUN_DIR}/${cell}/dependencies.log" _dependencies)
                                if(_exports MATCHES "hy_validate_control_(table|caps)_v1|[Hh]y[Qq]uery" OR
                                   _dependencies MATCHES "[Hh]y[Rr]emote[Vv]iew|[Hh]y[Rr]emote[Gg]ateway")
                                    fail_cell("${cell}" "production runtime exposes a private Control ABI symbol or commercial dependency")
                                else()
                                    file(SHA256 "${_runtime}" _runtime_sha)
                                    record("${cell}" "PRODUCTION_RUNTIME_SHA256" "${_runtime_sha}")
                                    record("${cell}" "RESULT_DETAIL" "installed C11 layout/signatures and declarations; private validator/query exports and commercial dependencies absent; no provider or transport invoked")
                                    pass_cell("${cell}")
                                endif()
                            else()
                                fail_cell("${cell}" "production runtime binary inspection failed")
                            endif()
                        endif()
                    else()
                        fail_cell("${cell}" "independent installed C11 configure/build/deploy/run failed")
                    endif()
                endif()
            endif()
        endif()
    endif()
endif()

if("installed-sdk" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-sdk")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-sdk")
    acquire_installed("${cell}" "tests/consumer-installed-sdk")
    if(NOT "${FAILED_CELLS}" MATCHES "${cell}")
        set(_path "${RUN_DIR}/${cell}/deployed/bin${RUNTIME_PATH_SEP}${OS_RUNTIME_PATH}")
        record_runtime_env("${cell}" "${_path}")
        run_capture("${cell}" "run" "${_path}"
            "${RUN_DIR}/${cell}/deployed/bin/hyremote-installed-consumer")
        if(${cell}_result EQUAL 0)
            record("${cell}" "EXECUTABLE" "${RUN_DIR}/${cell}/deployed/bin/hyremote-installed-consumer")
            record("${cell}" "RESULT_DETAIL" "installed consumer executed against the deployed tree")
            record("${cell}" "RESULT" "PASS")
        else()
            record("${cell}" "EXECUTABLE" "${RUN_DIR}/${cell}/deployed/bin/hyremote-installed-consumer")
            fail_cell("${cell}" "deployed installed consumer did not run")
        endif()
    endif()
endif()

function(run_deployed_qml_consumer cell)
    # QML deploys a module payload of its own. Validate relocation, then execute Main.qml's
    # contractOk from the detached tree so module/load/diagnostic truth is observed, not inferred.
    if("${FAILED_CELLS}" MATCHES "${cell}")
        return()
    endif()
    deployed_elf_paths("${cell}" "${RUN_DIR}/${cell}/deployed")
    if("${FAILED_CELLS}" MATCHES "${cell}")
        return()
    endif()

    set(_qml_exe "${RUN_DIR}/${cell}/deployed/bin/hyremote-installed-qml-consumer")
    if(WIN32)
        set(_qml_exe "${_qml_exe}.exe")
    endif()
    set(_path "${RUN_DIR}/${cell}/deployed/bin${RUNTIME_PATH_SEP}${OS_RUNTIME_PATH}")
    record_runtime_env("${cell}" "${_path}")
    record("${cell}" "EXECUTABLE" "${_qml_exe}")
    run_capture("${cell}" "deployed_qml_diagnostics" "${_path}" "${_qml_exe}")
    if(${cell}_result EQUAL 0)
        record("${cell}" "RESULT_DETAIL"
            "deployed QML consumer executed Main.qml diagnostics and exited successfully")
        record("${cell}" "RESULT" "PASS")
    else()
        fail_cell("${cell}" "deployed QML consumer diagnostic contract did not run successfully")
    endif()
endfunction()

if("installed-qml" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-qml")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-qml (QML only)")
    acquire_installed("${cell}" "tests/consumer-installed-qml")
    run_deployed_qml_consumer("${cell}")
endif()

if("installed-qml-qpa" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-qml-qpa")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-qml (combined QML + QPA)")
    acquire_installed("${cell}" "tests/consumer-installed-qml" "-DHYREMOTE_CONSUMER_WITH_QPA=ON")
    run_deployed_qml_consumer("${cell}")
endif()

if("source-consumer" IN_LIST EVIDENCE_CELLS)
    set(cell "source-consumer")
    record_common("${cell}" "SOURCE" "${HYREMOTE_SOURCE_DIR}" "tests/consumer-source (add_subdirectory)")
    set(_build "${RUN_DIR}/${cell}/build")
    file(MAKE_DIRECTORY "${_build}")
    run_toolchain("${cell}" "configure"
        "${CMAKE_COMMAND}" -S "${HYREMOTE_SOURCE_DIR}/tests/consumer-source" -B "${_build}"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DCMAKE_PREFIX_PATH=${QT_PREFIX_CACHE}"
            ${CONSUMER_TOOLCHAIN_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "source consumer configure failed")
    else()
        run_toolchain("${cell}" "build" "${CMAKE_COMMAND}" --build "${_build}" ${CONSUMER_CONFIG_ARGS})
        if(NOT ${cell}_result EQUAL 0)
            fail_cell("${cell}" "source consumer build failed")
        else()
            record("${cell}" "RESULT" "PASS")
        endif()
    endif()
endif()

# ---------------------------------------------------------------- QPA product-fit (installed and source)

# product_fit(cell fixture) - build the QPA consumer with the declared acquisition, then actually run
# tests/consumer-installed-qpa/product_fit.py against the deployed executable.
function(qpa_product_fit cell fixture)
    set(_a0_consumer_args "")
    if(_a1_cache_value STREQUAL "ON")
        list(APPEND _a0_consumer_args "-DHYREMOTE_QPA_QUALIFY_6121_WINDOWS=ON")
    elseif(_qpa_a0_qualification)
        list(APPEND _a0_consumer_args "-DHYREMOTE_QPA_QUALIFY_6121=ON")
    endif()
    if(NOT HARNESS_EXECUTOR)
        skip_cell("${cell}" "no Python interpreter available to execute the product-fit harness")
        return()
    endif()
    set(_build "${RUN_DIR}/${cell}/build")
    file(MAKE_DIRECTORY "${_build}")
    run_toolchain("${cell}" "configure"
        "${CMAKE_COMMAND}" -S "${HYREMOTE_SOURCE_DIR}/${fixture}" -B "${_build}"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DCMAKE_PREFIX_PATH=${_consumer_prefix_list}"
            ${CONSUMER_TOOLCHAIN_ARGS}
            ${_a0_consumer_args}
            ${ARGN})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "QPA consumer configure failed")
        return()
    endif()
    run_toolchain("${cell}" "build" "${CMAKE_COMMAND}" --build "${_build}" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "QPA consumer build failed")
        return()
    endif()
    run_toolchain("${cell}" "install"
        "${CMAKE_COMMAND}" --install "${_build}" --prefix "${RUN_DIR}/${cell}/deployed" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "QPA consumer deployment failed")
        return()
    endif()
    set(_exe "${RUN_DIR}/${cell}/deployed/bin/hyremote-installed-qpa-consumer")
    if(WIN32)
        set(_exe "${_exe}.exe")
    endif()
    if(NOT EXISTS "${_exe}")
        fail_cell("${cell}" "deployed QPA consumer executable is missing: ${_exe}")
        return()
    endif()
    # The product-fit harness runs the deployed consumer with the product runtime path only; the harness's own
    # interpreter is invoked by absolute path, so its directory never enters that path.
    set(_path "${RUN_DIR}/${cell}/deployed/bin${RUNTIME_PATH_SEP}${OS_RUNTIME_PATH}")
    record_runtime_env("${cell}" "${_path}")
    record("${cell}" "EXECUTABLE" "${_exe}")
    if(cell STREQUAL "installed-qpa-product-fit")
        set(_qpa_identity_expectation "correlated")
        set(_qpa_port 5991)
    else()
        set(_qpa_identity_expectation "unknown")
        set(_qpa_port 5992)
    endif()
    set(_qpa_diagnostic_args
        --port "${_qpa_port}"
        --expect-deployment-identity "${_qpa_identity_expectation}")
    record("${cell}" "HARNESS_COMMAND"
        "${HARNESS_EXECUTOR} ${HYREMOTE_SOURCE_DIR}/tests/consumer-installed-qpa/product_fit.py --app ${_exe} ${_qpa_diagnostic_args}")
    run_capture("${cell}" "product_fit" "${_path}"
        "${HARNESS_EXECUTOR}" "${HYREMOTE_SOURCE_DIR}/tests/consumer-installed-qpa/product_fit.py"
        --app "${_exe}" ${_qpa_diagnostic_args})
    if(${cell}_result EQUAL 0)
        record("${cell}" "RESULT_DETAIL" "product-fit ran the deployed consumer to a live RFB listener")
        record("${cell}" "RESULT" "PASS")
    else()
        fail_cell("${cell}" "deployed product-fit did not pass")
    endif()
endfunction()

if("installed-qpa-product-fit" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-qpa-product-fit")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-qpa + product_fit.py")
    qpa_product_fit("${cell}" "tests/consumer-installed-qpa")
endif()

if("source-qpa-product-fit" IN_LIST EVIDENCE_CELLS)
    set(cell "source-qpa-product-fit")
    record_common("${cell}" "SOURCE" "${HYREMOTE_SOURCE_DIR}" "tests/consumer-installed-qpa + product_fit.py")
    qpa_product_fit("${cell}" "tests/consumer-installed-qpa"
        "-DHYREMOTE_CONSUMER_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}")
endif()

# ---------------------------------------------------------------- deploy-helper validation (existing harness)

# ---------------------------------------------------------------- Generic installed consumption

# generic_product_fit(cell consumer_target) - build the Generic consumers against the clean install, deploy them with
# the same helper every other payload uses, and run the deployed executable with only the deployed runtime on its
# search path. Two facts are asserted, and they stay separate: the deployed tree carries the Generic payload in Qt's
# generic plugin directory and no HyRemote platform plugin, and the application itself reports both that it is still
# on a Qt-provided platform and that the plugin is discoverable.
function(generic_product_fit cell consumer_target)
    set(_build "${RUN_DIR}/${cell}/build")
    file(MAKE_DIRECTORY "${_build}")
    stage_consumer_source("${cell}" "tests/consumer-installed-generic" _consumer_source)
    run_toolchain("${cell}" "configure"
        "${CMAKE_COMMAND}" -S "${_consumer_source}" -B "${_build}"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DCMAKE_PREFIX_PATH=${_consumer_prefix_list}"
            ${CONSUMER_TOOLCHAIN_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "Generic consumer configure failed")
        return()
    endif()
    run_toolchain("${cell}" "build" "${CMAKE_COMMAND}" --build "${_build}" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "Generic consumer build failed")
        return()
    endif()
    run_toolchain("${cell}" "install"
        "${CMAKE_COMMAND}" --install "${_build}" --prefix "${RUN_DIR}/${cell}/deployed" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "Generic consumer deployment failed")
        return()
    endif()

    set(_deployed "${RUN_DIR}/${cell}/deployed")
    set(_exe "${_deployed}/bin/${consumer_target}")
    if(WIN32)
        set(_exe "${_exe}.exe")
    endif()
    if(NOT EXISTS "${_exe}")
        fail_cell("${cell}" "deployed Generic consumer executable is missing: ${_exe}")
        return()
    endif()

    # Generic is a plugin payload, never a platform plugin: the payload must be present below the generic plugin
    # directory, and a HyRemote platform plugin in the deployed tree would mean the native platform identity was
    # replaced rather than preserved.
    file(GLOB _generic_payloads "${_deployed}/plugins/generic/*")
    list(LENGTH _generic_payloads _generic_payload_count)
    if(_generic_payload_count EQUAL 0)
        fail_cell("${cell}" "deployed tree carries no Generic Plugin payload under plugins/generic")
        return()
    endif()
    file(GLOB _platform_payloads "${_deployed}/plugins/platforms/*hyremote*")
    list(LENGTH _platform_payloads _platform_payload_count)
    if(NOT _platform_payload_count EQUAL 0)
        fail_cell("${cell}" "Generic deployment installed a HyRemote platform plugin: ${_platform_payloads}")
        return()
    endif()
    record("${cell}" "GENERIC_PAYLOAD" "${_generic_payloads}")

    # Generic deployment has to ship both kinds of plugin, and neither stands in for the other: exactly one HyRemote
    # generic payload, and the native Qt platform plugin that keeps the application on its normal platform identity.
    # Without the native plugin the application cannot start outside the Qt SDK, so a tree that has the generic
    # payload but not the native one is not a clean deployment.
    file(GLOB _generic_hyremote_payloads "${_deployed}/plugins/generic/*hyremote*")
    list(LENGTH _generic_hyremote_payloads _generic_hyremote_count)
    if(NOT _generic_hyremote_count EQUAL 1)
        fail_cell("${cell}" "deployed tree must carry exactly one HyRemote generic plugin payload, found ${_generic_hyremote_count}")
        return()
    endif()
    file(GLOB _native_platform_payloads "${_deployed}/plugins/platforms/*")
    list(LENGTH _native_platform_payloads _native_platform_count)
    if(_native_platform_count EQUAL 0)
        fail_cell("${cell}" "deployed tree carries no native Qt platform plugin, so the application cannot start without the Qt SDK")
        return()
    endif()
    record("${cell}" "NATIVE_PLATFORM_PAYLOAD" "${_native_platform_payloads}")

    # The staged payload is inspected as an ELF, not read as source: a deployed plugin that kept the runtime path it
    # was built with resolves its own Qt and HyRemote dependencies against the build host's tree or SDK, which is how
    # a deployment looks complete while still depending on the machine that produced it. The verifier the product-fit
    # cells already use requires every HyRemote/Qt dependency of the payload to resolve inside the deployment. This is
    # a Linux deployment contract: Windows resolves a deployed plugin's dependencies from the application's own
    # directory, so there is no runtime path to inspect and nothing to relax by skipping it there.
    if(UNIX AND NOT APPLE)
        record("${cell}" "GENERIC_PAYLOAD_ORIGIN_ARTIFACT" "${_generic_hyremote_payloads}")
        run_capture("${cell}" "generic_payload_origin" "${OS_RUNTIME_PATH}"
            "${HARNESS_EXECUTOR}" "${HYREMOTE_SOURCE_DIR}/tests/release-readiness/verify_linux_dependency_origin.py"
            --prefix "${_deployed}" --artifact "${_generic_hyremote_payloads}")
        if(NOT ${cell}_result EQUAL 0)
            fail_cell("${cell}" "deployed Generic payload resolves HyRemote/Qt dependencies outside the deployment")
            return()
        endif()
    endif()

    # The same shared deployed-ELF truth check covers every payload in this deployment, not only the Generic one: the
    # runtime, the platform plugins and any QML module the deployment carries are held to one contract.
    deployed_elf_paths("${cell}" "${_deployed}")

    # Acquisition and runtime isolation are proved separately, because neither implies the other: a self-contained
    # deployed tree says nothing about which CMake package the consumer resolved, and a cache audit says nothing
    # about whether the deployed application can start without the SDKs.
    audit_consumer_acquisition("${cell}" "${_build}")
    if(NOT ${cell}_acquisition_ok)
        return()
    endif()
    record_runtime_isolation("${cell}" "${_deployed}")
    if(NOT ${cell}_runtime_ok)
        return()
    endif()

    # The deployed application runs with the deployed runtime on its search path only - no build tree, no source
    # tree, no SDK prefix - which is the same isolation the other consumer cells use.
    set(_path "${_deployed}/bin${RUNTIME_PATH_SEP}${OS_RUNTIME_PATH}")
    record_runtime_env("${cell}" "${_path}")
    record("${cell}" "EXECUTABLE" "${_exe}")
    # Qt GUI logging is routed to the debugger on Windows by default. Force Qt log output onto
    # stderr so the same zero-code Runtime diagnostic block is observable by this evidence harness.
    run_capture("${cell}" "deployed_smoke" "${_path}"
        "QT_FORCE_STDERR_LOGGING=1" "${_exe}")
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "deployed Generic consumer did not exit successfully")
        return()
    endif()

    file(READ "${RUN_DIR}/${cell}/deployed_smoke.log" _generic_smoke_log)
    if(consumer_target STREQUAL "generic-widgets-consumer")
        set(_expected_ui_family "widgets")
    else()
        set(_expected_ui_family "quick")
    endif()
    foreach(_required_diagnostic IN ITEMS
            "INTEGRATION_ROUTE=generic"
            "UI_FAMILY=${_expected_ui_family}"
            "STATE=Running")
        string(FIND "${_generic_smoke_log}" "${_required_diagnostic}" _diagnostic_hit)
        if(_diagnostic_hit EQUAL -1)
            fail_cell("${cell}"
                "deployed Generic diagnostic report is missing ${_required_diagnostic}")
            return()
        endif()
    endforeach()

    string(REGEX MATCHALL "BUILD_IDENTITY=[^\r\n]+" _generic_build_lines "${_generic_smoke_log}")
    string(REGEX MATCHALL "DEPLOYMENT_IDENTITY=[^\r\n]+" _generic_deploy_lines "${_generic_smoke_log}")
    list(REMOVE_DUPLICATES _generic_build_lines)
    list(REMOVE_DUPLICATES _generic_deploy_lines)
    list(LENGTH _generic_build_lines _generic_build_count)
    list(LENGTH _generic_deploy_lines _generic_deploy_count)
    if(NOT _generic_build_count EQUAL 1 OR NOT _generic_deploy_count EQUAL 1)
        fail_cell("${cell}" "deployed Generic diagnostic identity values are missing or inconsistent")
        return()
    endif()
    list(GET _generic_build_lines 0 _generic_build_identity)
    list(GET _generic_deploy_lines 0 _generic_deploy_identity)
    string(REGEX REPLACE "^BUILD_IDENTITY=" "" _generic_build_identity "${_generic_build_identity}")
    string(REGEX REPLACE "^DEPLOYMENT_IDENTITY=" "" _generic_deploy_identity "${_generic_deploy_identity}")
    if(_generic_build_identity STREQUAL "unknown"
       OR _generic_deploy_identity STREQUAL "unknown"
       OR NOT _generic_build_identity STREQUAL _generic_deploy_identity)
        fail_cell("${cell}"
            "deployed Generic build/deployment identities do not correlate: build=${_generic_build_identity}; deployment=${_generic_deploy_identity}")
        return()
    endif()

    record("${cell}" "RESULT_DETAIL"
        "deployed Generic consumer preserved native platform identity and emitted a correlated shared Runtime diagnostic report")
    record("${cell}" "RESULT" "PASS")
    # One auditable line per required consumer in the runner's own output, so a passing run still states which
    # consumers actually executed rather than leaving that to be inferred from a cell count.
    if(consumer_target STREQUAL "generic-widgets-consumer")
        message(STATUS "release-evidence: GENERIC_WIDGETS_INSTALLED=PASS (${_exe})")
    else()
        message(STATUS "release-evidence: GENERIC_QUICK_INSTALLED=PASS (${_exe})")
    endif()
endfunction()

if("installed-generic-widgets" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-generic-widgets")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-generic (Widgets, Qt-only)")
    generic_product_fit("${cell}" "generic-widgets-consumer")
endif()

if("installed-generic-quick" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-generic-quick")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-generic (Quick, Qt-only)")
    generic_product_fit("${cell}" "generic-quick-consumer")
endif()

# ---------------------------------------------------------------- C++ installed consumption

# free_evidence_port(<out_var>) - a port the operating system says is currently unused. The clean consumer is an
# external application and is given the port through its environment, so it only ever calls the public setter and
# never has to know about this repository's own test fixtures.
function(free_evidence_port out_var)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -c
            "import socket;s=socket.socket();s.bind(('127.0.0.1',0));print(s.getsockname()[1]);s.close()"
        OUTPUT_VARIABLE _free_port
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE _free_port_result)
    if(NOT _free_port_result EQUAL 0 OR "${_free_port}" STREQUAL "")
        message(FATAL_ERROR "release-evidence: could not allocate a free port for the clean C++ consumer")
    endif()
    set(${out_var} "${_free_port}" PARENT_SCOPE)
endfunction()

# cpp_product_fit(cell consumer_target) - build the C++ consumer against the clean install, deploy it with the one
# deployment family, and run the deployed executable with only the deployed tree and the OS on its search path. The
# consumer proves the public lifecycle itself (start -> Running through a pumped event loop -> stop -> Stopped), and
# this cell proves the surrounding product facts: acquisition from the clean install, a self-contained deployed tree
# carrying the shared runtime and a native platform plugin, and no source or build tree dependency.
function(cpp_product_fit cell consumer_target)
    set(_build "${RUN_DIR}/${cell}/build")
    file(MAKE_DIRECTORY "${_build}")
    string(TOUPPER "${consumer_target}" _excluded_probe)
    if(consumer_target STREQUAL "hyremote-cpp-widgets-consumer")
        set(_kind "widgets")
        set(_probe "widgets")
    else()
        set(_kind "quick")
        set(_probe "quick")
    endif()
    stage_consumer_source("${cell}" "tests/consumer-installed-cpp" _consumer_source)
    run_toolchain("${cell}" "configure"
        "${CMAKE_COMMAND}" -S "${_consumer_source}" -B "${_build}"
            "-DCMAKE_BUILD_TYPE=Release"
            "-DHYREMOTE_CPP_CONSUMER_KIND=${_kind}"
            "-DCMAKE_PREFIX_PATH=${_consumer_prefix_list}"
            ${CONSUMER_TOOLCHAIN_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "clean C++ consumer configure failed")
        return()
    endif()
    run_toolchain("${cell}" "build" "${CMAKE_COMMAND}" --build "${_build}" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "clean C++ consumer build failed")
        return()
    endif()
    run_toolchain("${cell}" "install"
        "${CMAKE_COMMAND}" --install "${_build}" --prefix "${RUN_DIR}/${cell}/deployed" ${CONSUMER_CONFIG_ARGS})
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "clean C++ consumer deployment failed")
        return()
    endif()

    set(_deployed "${RUN_DIR}/${cell}/deployed")
    set(_exe "${_deployed}/bin/${consumer_target}")
    if(WIN32)
        set(_exe "${_exe}.exe")
    endif()
    if(NOT EXISTS "${_exe}")
        fail_cell("${cell}" "deployed C++ consumer executable is missing: ${_exe}")
        return()
    endif()
    # A deployment location is not package acquisition: the acquisition facts are read from the consumer's own cache
    # by audit_consumer_acquisition() below, and HYREMOTE_DIR therefore means the resolved HyRemote package
    # directory. Naming a runtime bin directory after it is the mislabeling this cell used to carry.
    record("${cell}" "RUNTIME_DEPLOYED_BIN" "${_deployed}/bin")

    # The deployed tree must be self-contained: the shared runtime and a native Qt platform plugin both have to be
    # present, and no HyRemote platform plugin may exist, because the C++ product path never replaces the native
    # platform integration.
    file(GLOB _shared_runtime_payloads "${_deployed}/bin/*RemoteAccess*" "${_deployed}/lib/*RemoteAccess*")
    list(LENGTH _shared_runtime_payloads _shared_runtime_count)
    if(_shared_runtime_count EQUAL 0)
        fail_cell("${cell}" "deployed C++ consumer tree carries no shared HyRemote runtime payload")
        return()
    endif()
    record("${cell}" "REMOTEACCESS_PAYLOAD" "${_shared_runtime_payloads}")
    file(GLOB _platform_payloads "${_deployed}/plugins/platforms/*")
    list(LENGTH _platform_payloads _platform_count)
    if(_platform_count EQUAL 0)
        fail_cell("${cell}" "deployed C++ consumer tree carries no native Qt platform plugin")
        return()
    endif()
    file(GLOB _hyremote_platform_payloads "${_deployed}/plugins/platforms/*hyremote*")
    list(LENGTH _hyremote_platform_payloads _hyremote_platform_count)
    if(NOT _hyremote_platform_count EQUAL 0)
        fail_cell("${cell}" "deployed C++ consumer tree carries a HyRemote platform plugin: ${_hyremote_platform_payloads}")
        return()
    endif()
    record("${cell}" "QT_PLATFORM_PAYLOAD" "${_platform_payloads}")
    record_runtime_isolation("${cell}" "${_deployed}")
    if(NOT ${cell}_runtime_ok)
        return()
    endif()

    audit_consumer_acquisition("${cell}" "${_build}")
    if(NOT ${cell}_acquisition_ok)
        return()
    endif()

    free_evidence_port(_consumer_port)
    set(_path "${_deployed}/bin${RUNTIME_PATH_SEP}${OS_RUNTIME_PATH}")
    record_runtime_env("${cell}" "${_path}")
    record("${cell}" "EXECUTABLE" "${_exe}")
    record("${cell}" "CONSUMER_PORT" "${_consumer_port}")
    run_capture("${cell}" "deployed_smoke" "${_path}"
        "HYREMOTE_CPP_CONSUMER_PORT=${_consumer_port}" "${_exe}")
    if(NOT ${cell}_result EQUAL 0)
        fail_cell("${cell}" "deployed C++ consumer did not exit successfully")
        return()
    endif()

    file(READ "${RUN_DIR}/${cell}/deployed_smoke.log" _smoke_log)
    string(TOUPPER "${_probe}" _probe_upper)
    string(FIND "${_smoke_log}" "HYREMOTE_CPP_${_probe_upper}_START=Running" _start_hit)
    string(FIND "${_smoke_log}" "HYREMOTE_CPP_${_probe_upper}_STOP=Stopped" _stop_hit)
    if(_start_hit EQUAL -1 OR _stop_hit EQUAL -1)
        fail_cell("${cell}" "deployed C++ consumer did not prove Running then Stopped: ${_smoke_log}")
        return()
    endif()
    string(REGEX MATCH "HYREMOTE_CPP_${_probe_upper}_PLATFORM=([^\n]*)" _ignored "${_smoke_log}")
    set(_consumer_platform "${CMAKE_MATCH_1}")
    if("${_consumer_platform}" STREQUAL "" OR "${_consumer_platform}" STREQUAL "hyremote")
        fail_cell("${cell}" "deployed C++ consumer ran on an unexpected platform: '${_consumer_platform}'")
        return()
    endif()
    record("${cell}" "PLATFORM" "${_consumer_platform}")
    record("${cell}" "RESULT_DETAIL"
        "clean installed SDK, real ${_probe} target adapter, start->Running, stop->Stopped, platform ${_consumer_platform}")
    record("${cell}" "RESULT" "PASS")
    message(STATUS "release-evidence: CPP_${_probe_upper}_INSTALLED=PASS (${_exe})")
endfunction()

if("installed-cpp-widgets" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-cpp-widgets")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-cpp (Widgets + C++ API)")
    cpp_product_fit("${cell}" "hyremote-cpp-widgets-consumer")
endif()

if("installed-cpp-quick" IN_LIST EVIDENCE_CELLS)
    set(cell "installed-cpp-quick")
    record_common("${cell}" "INSTALLED" "${INSTALL_PREFIX}" "tests/consumer-installed-cpp (Quick + C++ API)")
    cpp_product_fit("${cell}" "hyremote-cpp-quick-consumer")
endif()

if("deploy-helper" IN_LIST EVIDENCE_CELLS)
    set(cell "deploy-helper")
    record_common("${cell}" "INSTALLED" "${RUN_DIR}/${cell}/fixture" "src/integrations/qpa/tests/deploy_helper_fixture")
    run_toolchain("${cell}" "fixture"
        "${CMAKE_COMMAND}"
            "-DFIXTURE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}/src/integrations/qpa/tests/deploy_helper_fixture"
            "-DFIXTURE_BINARY_DIR=${RUN_DIR}/${cell}/fixture"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DTEST_INSTALLED_PAYLOAD=ON"
            -P "${HYREMOTE_SOURCE_DIR}/src/integrations/qpa/tests/run_deploy_helper_fixture.cmake")
    if(${cell}_result EQUAL 0)
        record("${cell}" "RESULT_DETAIL" "clean deployment fixture executed through the repository's existing harness")
        record("${cell}" "RESULT" "PASS")
    else()
        fail_cell("${cell}" "deploy-helper fixture failed")
    endif()
endif()


# ---------------------------------------------------------------- summary

set(passed 0)
set(failed 0)
set(skipped 0)
foreach(cell IN LISTS EVIDENCE_CELLS)
    if(NOT EXISTS "${RUN_DIR}/${cell}/evidence.txt")
        continue()
    endif()
    file(READ "${RUN_DIR}/${cell}/evidence.txt" _cell_text)
    # An acquisition/setup PASS must never mask a later runtime/deployment FAIL.
    if(_cell_text MATCHES "RESULT=FAIL")
        math(EXPR failed "${failed} + 1")
    elseif(_cell_text MATCHES "RESULT=PASS")
        math(EXPR passed "${passed} + 1")
    elseif(_cell_text MATCHES "RESULT=SKIPPED")
        math(EXPR skipped "${skipped} + 1")
    endif()
endforeach()

file(APPEND "${RUN_DIR}/summary.txt"
    "\nSOURCE_SHA=${SOURCE_SHA}\nSOURCE_TREE_STATE=${SOURCE_TREE_STATE}\nTIMESTAMP=${RUN_ISO}\nCELLS=${passed} passed, ${failed} failed, ${skipped} skipped\nEVIDENCE_BINDING=SHA-bound: this evidence is valid for ${SOURCE_SHA} only\n")

message(STATUS "release-evidence: ${passed} passed, ${failed} failed, ${skipped} skipped")
message(STATUS "release-evidence: evidence: ${RUN_DIR}")

if(failed GREATER 0)
    message(FATAL_ERROR "release-evidence: ${failed} evidence cell(s) failed; see ${RUN_DIR}/summary.txt")
endif()
if(skipped GREATER 0)
    message(FATAL_ERROR
        "release-evidence: ${skipped} evidence cell(s) were skipped. A skipped cell is not evidence - the "
        "release candidate needs every cell to actually run. See ${RUN_DIR}/summary.txt")
endif()

message(STATUS
    "HyRemote release evidence: PASS (${passed} cells; source ${SOURCE_SHA}; ${SOURCE_TREE_STATE})")
