cmake_minimum_required(VERSION 3.21)

if(NOT DEFINED HYREMOTE_SOURCE_DIR)
    message(FATAL_ERROR "HYREMOTE_SOURCE_DIR is required")
endif()

function(read_repo_file relative_path output_var)
    set(path "${HYREMOTE_SOURCE_DIR}/${relative_path}")
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "repository-layout: missing required file: ${relative_path}")
    endif()
    file(READ "${path}" text)
    set(${output_var} "${text}" PARENT_SCOPE)
endfunction()

function(require_token text token description)
    string(FIND "${text}" "${token}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "repository-layout: ${description} missing: ${token}")
    endif()
endfunction()

function(forbid_token text token description)
    string(FIND "${text}" "${token}" found)
    if(NOT found EQUAL -1)
        message(FATAL_ERROR "repository-layout: ${description}: ${token}")
    endif()
endfunction()

function(require_link_target text target description)
    string(REGEX MATCH "target_link_libraries[ \t\r\n]*\\([^)]*${target}" match "${text}")
    if("${match}" STREQUAL "")
        message(FATAL_ERROR "repository-layout: ${description}: ${target}")
    endif()
endfunction()

function(forbid_link_target text target description)
    string(REGEX MATCH "target_link_libraries[ \t\r\n]*\\([^)]*${target}" match "${text}")
    if(NOT "${match}" STREQUAL "")
        message(FATAL_ERROR "repository-layout: ${description}: ${target}")
    endif()
endfunction()

set(required_directories
    "src/core"
    "src/runtime"
    "src/integrations"
    "src/integrations/cpp"
    "src/integrations/qml"
    "src/integrations/generic"
    "src/integrations/qpa"
    "tests"
    "examples"
    "logo"
    "cmake"
    "docs"
    ".github")
foreach(path IN LISTS required_directories)
    if(NOT IS_DIRECTORY "${HYREMOTE_SOURCE_DIR}/${path}")
        message(FATAL_ERROR "repository-layout: missing canonical directory: ${path}")
    endif()
endforeach()

set(forbidden_root_directories
    "core"
    "runtime"
    "remoteaccess"
    "qml"
    "qpa"
    "spikes"
    "integrations"
    "verification"
    "assets"
    "research")
foreach(path IN LISTS forbidden_root_directories)
    if(EXISTS "${HYREMOTE_SOURCE_DIR}/${path}")
        message(FATAL_ERROR "repository-layout: legacy root directory must not return: ${path}")
    endif()
endforeach()

if(NOT EXISTS "${HYREMOTE_SOURCE_DIR}/docs/internal/repository-layout.md")
    message(FATAL_ERROR "repository-layout: canonical layout documentation is missing")
endif()

foreach(stale_src IN ITEMS
        "src/cpp"
        "src/qml"
        "src/generic"
        "src/qpa"
        "src/remoteaccess"
        "src/embedded"
        "src/declarative"
        "src/transparent"
        "docs/assets")
    if(EXISTS "${HYREMOTE_SOURCE_DIR}/${stale_src}")
        message(FATAL_ERROR "repository-layout: stale directory must not return: ${stale_src}")
    endif()
endforeach()

file(GLOB_RECURSE _layout_drivers RELATIVE "${HYREMOTE_SOURCE_DIR}"
     "${HYREMOTE_SOURCE_DIR}/.github/workflows/*.yml"
     "${HYREMOTE_SOURCE_DIR}/.github/workflows/*.yaml"
     "${HYREMOTE_SOURCE_DIR}/.github/scripts/*.ps1"
     "${HYREMOTE_SOURCE_DIR}/.github/scripts/*.sh"
     "${HYREMOTE_SOURCE_DIR}/cmake/*.cmake"
     "${HYREMOTE_SOURCE_DIR}/src/*/CMakeLists.txt"
     "${HYREMOTE_SOURCE_DIR}/src/integrations/*/CMakeLists.txt"
     "${HYREMOTE_SOURCE_DIR}/examples/*/CMakeLists.txt")
list(APPEND _layout_drivers "CMakeLists.txt")
foreach(_driver IN LISTS _layout_drivers)
    file(READ "${HYREMOTE_SOURCE_DIR}/${_driver}" _driver_text)
    string(REPLACE "\\" "/" _driver_text "${_driver_text}")
    foreach(stale_src IN ITEMS
            "src/remoteaccess"
            "src/embedded"
            "src/declarative"
            "src/transparent"
            "docs/assets/logo")
        if(_driver_text MATCHES "${stale_src}")
            message(FATAL_ERROR
                "repository-layout: ${_driver} still refers to stale path ${stale_src}; canonical ownership is "
                "src/core + src/runtime + peer src/integrations/* frontends")
        endif()
    endforeach()
endforeach()

read_repo_file("CMakeLists.txt" root_cmake)
foreach(required_token
        [=[add_subdirectory(src/core core)]=]
        [=[add_subdirectory(src/runtime runtime)]=]
        [=[add_subdirectory(src/integrations/cpp integrations/cpp)]=]
        [=[add_subdirectory(src/integrations/qml qml/HyRemote)]=]
        [=[add_subdirectory(src/integrations/generic generic)]=]
        [=[add_subdirectory(src/integrations/qpa qpa)]=])
    require_token("${root_cmake}" "${required_token}"
                  "root build graph lost canonical ownership mapping")
endforeach()
forbid_token("${root_cmake}" "add_subdirectory(src/runtime remoteaccess)"
             "root build graph must not preserve the historical runtime binary-directory alias")
forbid_token("${root_cmake}" "add_subdirectory(src/cpp "
             "root build graph must not use the legacy flat C++ frontend path")
forbid_token("${root_cmake}" "add_subdirectory(src/qml "
             "root build graph must not use the legacy flat QML frontend path")
forbid_token("${root_cmake}" "add_subdirectory(src/qpa "
             "root build graph must not use the legacy flat QPA frontend path")

# Runtime is a first-class shared implementation layer. No integration frontend may create or enter it, and no
# frontend may take an implementation dependency on another frontend. A frontend owning its own tests directory is
# normal, so the edges below are named instead of forbidding every add_subdirectory().
read_repo_file("src/integrations/cpp/CMakeLists.txt" cpp_cmake)
foreach(forbidden_frontend_edge IN ITEMS
        "add_subdirectory(src/"
        "add_subdirectory(../"
        "add_subdirectory(../../"
        "add_library(hyremote-remoteaccess SHARED"
        "target_link_libraries(hyremote-qml"
        "target_link_libraries(hyremote-generic"
        "target_link_libraries(hyremote-qpa")
    forbid_token("${cpp_cmake}" "${forbidden_frontend_edge}"
                 "the C++ frontend must not enter the shared runtime or another frontend")
endforeach()
read_repo_file("src/hyremote-shared-sources.pri" shared_sources)
require_token("${shared_sources}" "HYREMOTE_CPP_SOURCES += src/integrations/cpp/src/hyremoteaccess.cpp"
              "the shared inventory lost its RemoteAccess facade")
require_token("${cpp_cmake}" "hyremote_shared_sources(CPP _hyremote_cpp_sources)"
              "the C++ frontend lost its shared facade inventory")
require_token("${cpp_cmake}" [=[target_sources(hyremote-remoteaccess PRIVATE ${_hyremote_cpp_sources})]=]
              "the C++ frontend lost its RemoteAccess facade")

read_repo_file("src/runtime/CMakeLists.txt" runtime_cmake)
require_token("${runtime_cmake}" "add_library(hyremote-remoteaccess SHARED"
              "common runtime no longer owns the shared RemoteAccess target")
require_link_target("${runtime_cmake}" "HyRemote::Core"
                    "common runtime stopped composing the shared Core implementation")
forbid_token("${runtime_cmake}" "hyremoteaccess.cpp"
             "common runtime must not own the Embedded C++ facade")

require_token("${root_cmake}" "NAME hyremote-release-readiness-product-claims"
              "grouped product-claims gate is not registered in CTest")
read_repo_file("tests/release-readiness/run_grouped_checks.cmake" grouped_readiness)
require_token("${grouped_readiness}" "check_package_acquisition_isolation.cmake"
              "grouped product-claims gate lost the package-acquisition isolation case")
forbid_token("${root_cmake}" "HYREMOTE_BUILD_SPIKES"
             "retired spike harness switch returned to the root build")
forbid_token("${root_cmake}" "add_subdirectory(research/"
             "root build graph includes non-product research again")

read_repo_file("src/integrations/qml/CMakeLists.txt" qml_cmake)
require_link_target("${qml_cmake}" "HyRemote::RemoteAccess"
                    "QML integration stopped linking the shared runtime payload")
forbid_link_target("${qml_cmake}" "HyRemote::Core"
                   "QML integration must not link Core directly")
forbid_token("${qml_cmake}" "hyremoteaccess.cpp"
             "QML integration must not compile a second RemoteAccess facade")

read_repo_file("src/integrations/generic/CMakeLists.txt" generic_cmake)
require_link_target("${generic_cmake}" "HyRemote::RemoteAccess"
                    "Generic Plugin stopped linking the shared runtime payload")
forbid_link_target("${generic_cmake}" "HyRemote::Core"
                   "Generic Plugin must not link Core directly")
forbid_token("${generic_cmake}" "GuiPrivate"
             "Generic Plugin must not depend on Qt private/QPA APIs")
forbid_token("${generic_cmake}" "hyremoteaccess.cpp"
             "Generic Plugin must not compile the Embedded C++ facade")

read_repo_file("src/integrations/qpa/CMakeLists.txt" qpa_cmake)
require_link_target("${qpa_cmake}" "HyRemote::RemoteAccess"
                    "QPA integration stopped linking the shared runtime payload")
forbid_link_target("${qpa_cmake}" "HyRemote::Core"
                   "QPA platform payload must not link Core directly")
forbid_token("${qpa_cmake}" "hyremoteaccess.cpp"
             "QPA platform payload must not compile a second RemoteAccess facade")

foreach(module_cmake IN ITEMS
        "src/core/CMakeLists.txt"
        "src/runtime/CMakeLists.txt"
        "src/integrations/cpp/CMakeLists.txt"
        "src/integrations/qml/CMakeLists.txt"
        "src/integrations/generic/CMakeLists.txt"
        "src/integrations/qpa/CMakeLists.txt")
    read_repo_file("${module_cmake}" module_text)
    if(NOT module_cmake STREQUAL "src/integrations/cpp/CMakeLists.txt")
        forbid_token("${module_text}" "hyremote_shared_sources(CPP "
                     "only the C++ frontend may consume the facade group")
    endif()
    forbid_token("${module_text}" "research/"
                 "product/integration module depends on non-product research (${module_cmake})")
    forbid_token("${module_text}" "logo/"
                 "product/integration module depends on branding assets (${module_cmake})")
endforeach()

# Consolidated PR CI must select the affected frontend union rather than hard-coding all four for
# every product edit. Common/runtime/build edits still resolve to all four in the classifier.
read_repo_file(".github/workflows/ci.yml" ci_workflow)
require_token("${ci_workflow}" "cancel-in-progress: true"
              "ci.yml stopped cancelling superseded ready-PR runs")
require_token("${ci_workflow}" [=[integrations: ${{ steps.scope.outputs.integrations }}]=]
              "ci.yml lost capability-scoped integration output")
require_token("${ci_workflow}" [=[--integrations="$INTEGRATIONS"]=]
              "consolidated CI stopped building the classifier-selected frontend union")

if(NOT EXISTS "${HYREMOTE_SOURCE_DIR}/.github/scripts/install-linux-qt-desktop-deps.sh")
    message(FATAL_ERROR "repository-layout: shared Linux Qt desktop dependency script is missing")
endif()

# #241: every runnable HyRemote-owned GUI program that compiles the canonical logo .qrc must also compile the Windows
# executable icon resource. `setWindowIcon()` only changes a running window, so it can never satisfy the file-icon
# requirement. One check covers every target, instead of a CTest per program.
if(NOT EXISTS "${HYREMOTE_SOURCE_DIR}/logo/hyremote-app-icon.rc"
   OR NOT EXISTS "${HYREMOTE_SOURCE_DIR}/logo/hyremote-app.ico")
    message(FATAL_ERROR "repository-layout: the Windows executable icon resource or its generated .ico is missing")
endif()
set(_hyremote_branded_gui_cmake_files
    "examples/learning/01-widgets-cpp/CMakeLists.txt"
    "examples/learning/02-quick-cpp/CMakeLists.txt"
    "examples/learning/03-generic/widgets-app/CMakeLists.txt"
    "examples/learning/03-generic/quick-app/CMakeLists.txt"
    "examples/learning/04-qml/CMakeLists.txt"
    "examples/learning/05-qpa/CMakeLists.txt"
    "tests/consumer-installed-qpa/CMakeLists.txt"
    "tools/hyremote-tool/CMakeLists.txt"
)
foreach(_hyremote_gui_file IN LISTS _hyremote_branded_gui_cmake_files)
    read_repo_file("${_hyremote_gui_file}" _hyremote_gui_text)
    require_token("${_hyremote_gui_text}" "hyremote-branding.qrc"
                  "${_hyremote_gui_file} must compile the canonical logo resource")
    require_token("${_hyremote_gui_text}" "hyremote-app-icon.rc"
                  "${_hyremote_gui_file} must compile the Windows executable icon resource")
endforeach()

message(STATUS
    "HyRemote repository layout gate: PASS "
    "(UI-neutral Core + root-owned Common Runtime + grouped peer integration frontends + retired legacy trees)")
