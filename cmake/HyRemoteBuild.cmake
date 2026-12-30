cmake_minimum_required(VERSION 3.21)

get_filename_component(HYREMOTE_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

# Built-in defaults describe a neutral Common Runtime build. The repository-root build.yml is the
# normal developer profile and explicitly selects the desired peer frontends. CLI values always win.
set(HYB_CONFIG_PATH "${HYREMOTE_SOURCE_DIR}/build.yml")
set(HYB_CONFIG_REQUIRED OFF)
set(HYB_BUILD_TYPE "Release")
set(HYB_BUILD_DIR "build")
set(HYB_GENERATOR "Ninja")
set(HYB_JOBS "")
set(HYB_QT_PREFIX "")
set(HYB_TOOLCHAIN "")
set(HYB_C_COMPILER "")
set(HYB_CXX_COMPILER "")
set(HYB_CPP OFF)
set(HYB_QML OFF)
set(HYB_GENERIC OFF)
set(HYB_QPA OFF)
set(HYB_SECURITY OFF)
set(HYB_TESTS_BUILD OFF)
set(HYB_TESTS_RUN OFF)
set(HYB_TESTS_PARALLEL "")
set(HYB_TESTS_EXCLUDE "")
set(HYB_TESTS_FILTER "")
set(HYB_TESTS_XVFB OFF)
set(HYB_EXAMPLES OFF)
set(HYB_CLEAN OFF)
set(HYB_VERBOSE OFF)
set(HYB_SHOW_CONFIG OFF)
set(HYB_NO_PROMPT OFF)
# build.cmd's subcommand. Absent means build, so every historical invocation keeps its meaning.
set(HYB_SUBCOMMAND "build")
set(HYB_INSTALL OFF)
set(HYB_CMAKE_CACHE_ENTRIES "")
set(HYB_ENV_ENTRIES "")

function(hyb_trim_quotes input output)
    string(STRIP "${input}" value)
    if(value MATCHES "^\"(.*)\"$")
        set(value "${CMAKE_MATCH_1}")
    elseif(value MATCHES "^'(.*)'$")
        set(value "${CMAKE_MATCH_1}")
    endif()
    set(${output} "${value}" PARENT_SCOPE)
endfunction()

function(hyb_bool input output context)
    string(TOLOWER "${input}" value)
    if(value STREQUAL "true" OR value STREQUAL "yes" OR value STREQUAL "on" OR value STREQUAL "1")
        set(${output} ON PARENT_SCOPE)
    elseif(value STREQUAL "false" OR value STREQUAL "no" OR value STREQUAL "off" OR value STREQUAL "0")
        set(${output} OFF PARENT_SCOPE)
    else()
        message(FATAL_ERROR "${context}: expected boolean, got '${input}'")
    endif()
endfunction()

function(hyb_append_pair variable key value)
    # Both consumers expand these entries unquoted into a command line (`cmake -E env` for the environment and `-D`
    # arguments for the cache), where an unescaped semicolon inside a value - a Windows PATH, for example - is read
    # as a list separator: the pair would become several arguments, and `cmake -E env` would try to execute a value
    # fragment as the command. Escaping keeps the value inside its own argument; CMake unescapes it on expansion.
    string(REPLACE ";" "\\;" value "${value}")
    set(items "${${variable}}")
    list(APPEND items "${key}=${value}")
    set(${variable} "${items}" PARENT_SCOPE)
endfunction()

function(hyb_set_all_frontends value)
    set(HYB_CPP "${value}" PARENT_SCOPE)
    set(HYB_QML "${value}" PARENT_SCOPE)
    set(HYB_GENERIC "${value}" PARENT_SCOPE)
    set(HYB_QPA "${value}" PARENT_SCOPE)
endfunction()

function(hyb_select_mode mode)
    string(TOLOWER "${mode}" mode_l)
    set(cpp OFF)
    set(qml OFF)
    set(generic OFF)
    set(qpa OFF)
    if(mode_l STREQUAL "cpp")
        set(cpp ON)
    elseif(mode_l STREQUAL "qml")
        set(qml ON)
    elseif(mode_l STREQUAL "generic")
        set(generic ON)
    elseif(mode_l STREQUAL "qpa")
        set(qpa ON)
    elseif(mode_l STREQUAL "all")
        set(cpp ON)
        set(qml ON)
        set(generic ON)
        set(qpa ON)
    elseif(mode_l STREQUAL "runtime" OR mode_l STREQUAL "minimal")
        # Common Runtime only: no application-facing integration frontend.
    else()
        message(FATAL_ERROR "Unknown mode '${mode}'; expected cpp, qml, generic, qpa, all, runtime or minimal")
    endif()
    set(HYB_CPP "${cpp}" PARENT_SCOPE)
    set(HYB_QML "${qml}" PARENT_SCOPE)
    set(HYB_GENERIC "${generic}" PARENT_SCOPE)
    set(HYB_QPA "${qpa}" PARENT_SCOPE)
endfunction()

function(hyb_select_integrations csv)
    set(cpp OFF)
    set(qml OFF)
    set(generic OFF)
    set(qpa OFF)
    string(REPLACE "," ";" items "${csv}")
    foreach(item IN LISTS items)
        string(STRIP "${item}" item)
        string(TOLOWER "${item}" item)
        if(item STREQUAL "")
            continue()
        elseif(item STREQUAL "cpp")
            set(cpp ON)
        elseif(item STREQUAL "qml")
            set(qml ON)
        elseif(item STREQUAL "generic")
            set(generic ON)
        elseif(item STREQUAL "qpa")
            set(qpa ON)
        else()
            message(FATAL_ERROR "Unknown integration '${item}'; expected cpp, qml, generic or qpa")
        endif()
    endforeach()
    set(HYB_CPP "${cpp}" PARENT_SCOPE)
    set(HYB_QML "${qml}" PARENT_SCOPE)
    set(HYB_GENERIC "${generic}" PARENT_SCOPE)
    set(HYB_QPA "${qpa}" PARENT_SCOPE)
endfunction()

function(hyb_set_entry section key raw_value origin)
    hyb_trim_quotes("${raw_value}" value)
    string(TOLOWER "${section}" section_l)
    string(TOLOWER "${key}" key_l)

    if(section_l STREQUAL "")
        if(key_l STREQUAL "version")
            if(NOT value STREQUAL "1")
                message(FATAL_ERROR "${origin}: unsupported build.yml version '${value}', expected 1")
            endif()
        else()
            message(FATAL_ERROR "${origin}: unsupported top-level key '${key}'")
        endif()
    elseif(section_l STREQUAL "build")
        if(key_l STREQUAL "type")
            set(HYB_BUILD_TYPE "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "directory")
            set(HYB_BUILD_DIR "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "generator")
            set(HYB_GENERATOR "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "jobs")
            if(value STREQUAL "auto" OR value STREQUAL "")
                set(value "")
            elseif(NOT value MATCHES "^[1-9][0-9]*$")
                message(FATAL_ERROR "${origin}: build.jobs must be a positive integer or 'auto'")
            endif()
            set(HYB_JOBS "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "examples")
            hyb_bool("${value}" parsed "${origin}: build.examples")
            set(HYB_EXAMPLES "${parsed}" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "${origin}: unsupported build key '${key}'")
        endif()
    elseif(section_l STREQUAL "qt")
        if(key_l STREQUAL "prefix")
            set(HYB_QT_PREFIX "${value}" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "${origin}: unsupported qt key '${key}'")
        endif()
    elseif(section_l STREQUAL "compiler")
        if(key_l STREQUAL "c")
            set(HYB_C_COMPILER "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "cxx")
            set(HYB_CXX_COMPILER "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "toolchain")
            set(HYB_TOOLCHAIN "${value}" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "${origin}: unsupported compiler key '${key}'")
        endif()
    elseif(section_l STREQUAL "integrations")
        hyb_bool("${value}" parsed "${origin}: integrations.${key_l}")
        if(key_l STREQUAL "cpp")
            set(HYB_CPP "${parsed}" PARENT_SCOPE)
        elseif(key_l STREQUAL "qml")
            set(HYB_QML "${parsed}" PARENT_SCOPE)
        elseif(key_l STREQUAL "generic")
            set(HYB_GENERIC "${parsed}" PARENT_SCOPE)
        elseif(key_l STREQUAL "qpa")
            set(HYB_QPA "${parsed}" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "${origin}: unsupported integration '${key}'")
        endif()
    elseif(section_l STREQUAL "transport")
        if(key_l STREQUAL "security")
            hyb_bool("${value}" parsed "${origin}: transport.security")
            set(HYB_SECURITY "${parsed}" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "${origin}: unsupported transport key '${key}'")
        endif()
    elseif(section_l STREQUAL "tests")
        if(key_l STREQUAL "build")
            hyb_bool("${value}" parsed "${origin}: tests.build")
            set(HYB_TESTS_BUILD "${parsed}" PARENT_SCOPE)
        elseif(key_l STREQUAL "run")
            hyb_bool("${value}" parsed "${origin}: tests.run")
            set(HYB_TESTS_RUN "${parsed}" PARENT_SCOPE)
        elseif(key_l STREQUAL "parallel")
            if(value STREQUAL "auto" OR value STREQUAL "")
                set(value "")
            elseif(NOT value MATCHES "^[1-9][0-9]*$")
                message(FATAL_ERROR "${origin}: tests.parallel must be a positive integer or 'auto'")
            endif()
            set(HYB_TESTS_PARALLEL "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "exclude")
            set(HYB_TESTS_EXCLUDE "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "filter")
            set(HYB_TESTS_FILTER "${value}" PARENT_SCOPE)
        elseif(key_l STREQUAL "xvfb")
            hyb_bool("${value}" parsed "${origin}: tests.xvfb")
            set(HYB_TESTS_XVFB "${parsed}" PARENT_SCOPE)
        else()
            message(FATAL_ERROR "${origin}: unsupported tests key '${key}'")
        endif()
    elseif(section_l STREQUAL "cmake")
        if(key MATCHES "^(HYREMOTE_BUILD_CPP_API|HYREMOTE_BUILD_QML_API|HYREMOTE_WITH_GENERIC_PLUGIN|HYREMOTE_WITH_QPA_PROXY|HYREMOTE_WITH_TRANSPORT_SECURITY|HYREMOTE_BUILD_TESTS|HYREMOTE_BUILD_EXAMPLES|CMAKE_PREFIX_PATH|CMAKE_TOOLCHAIN_FILE|CMAKE_C_COMPILER|CMAKE_CXX_COMPILER)$")
            message(FATAL_ERROR
                "${origin}: '${key}' has a dedicated build.yml field and may not be duplicated under cmake")
        endif()
        hyb_append_pair(HYB_CMAKE_CACHE_ENTRIES "${key}" "${value}")
        set(HYB_CMAKE_CACHE_ENTRIES "${HYB_CMAKE_CACHE_ENTRIES}" PARENT_SCOPE)
    elseif(section_l STREQUAL "env")
        hyb_append_pair(HYB_ENV_ENTRIES "${key}" "${value}")
        set(HYB_ENV_ENTRIES "${HYB_ENV_ENTRIES}" PARENT_SCOPE)
    else()
        message(FATAL_ERROR "${origin}: unsupported section '${section}'")
    endif()
endfunction()

# Deterministic YAML subset: scalar top-level version plus one-level mappings. This keeps the build
# bootstrap self-contained; unsupported nesting/list syntax fails closed instead of being guessed.
macro(hyb_load_config path)
    if(NOT EXISTS "${path}")
        if(HYB_CONFIG_REQUIRED)
            message(FATAL_ERROR "Build configuration not found: ${path}")
        endif()
        return()
    endif()

    file(STRINGS "${path}" lines ENCODING UTF-8)
    set(section "")
    set(line_number 0)
    foreach(raw_line IN LISTS lines)
        math(EXPR line_number "${line_number}+1")
        set(line "${raw_line}")
        string(REGEX REPLACE "[ \t]+#.*$" "" line "${line}")
        string(STRIP "${line}" stripped)
        if(stripped STREQUAL "" OR stripped MATCHES "^#")
            continue()
        endif()

        string(REGEX MATCH "^[ \t]+" indent_match "${line}")
        if(indent_match STREQUAL "")
            set(indent 0)
        else()
            string(LENGTH "${indent_match}" indent)
        endif()
        set(origin "${path}:${line_number}")

        if(indent EQUAL 0)
            set(section "")
            if(NOT stripped MATCHES "^([A-Za-z0-9_.-]+):[ \t]*(.*)$")
                message(FATAL_ERROR "${origin}: expected 'key: value' or a supported section")
            endif()
            set(key "${CMAKE_MATCH_1}")
            set(value "${CMAKE_MATCH_2}")
            if(value STREQUAL "")
                string(TOLOWER "${key}" section)
                if(NOT section MATCHES "^(build|qt|compiler|integrations|transport|tests|cmake|env)$")
                    message(FATAL_ERROR "${origin}: unsupported section '${key}'")
                endif()
            else()
                hyb_set_entry("" "${key}" "${value}" "${origin}")
            endif()
        else()
            if(section STREQUAL "")
                message(FATAL_ERROR "${origin}: nested value without a parent section")
            endif()
            if(NOT stripped MATCHES "^([A-Za-z0-9_.-]+):[ \t]*(.*)$")
                message(FATAL_ERROR "${origin}: expected 'key: value'; lists and deeper nesting are unsupported")
            endif()
            hyb_set_entry("${section}" "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}" "${origin}")
        endif()
    endforeach()
endmacro()

function(hyb_collect_args output)
    set(args "")
    set(after_separator OFF)
    math(EXPR last "${CMAKE_ARGC}-1")
    foreach(i RANGE 0 ${last})
        set(value "${CMAKE_ARGV${i}}")
        if(after_separator)
            list(APPEND args "${value}")
        elseif(value STREQUAL "--")
            set(after_separator ON)
        endif()
    endforeach()
    set(${output} "${args}" PARENT_SCOPE)
endfunction()

hyb_collect_args(HYB_ARGS)
list(LENGTH HYB_ARGS argc)

# Pass 1 selects/omits the project configuration file. Loading it before normal CLI parsing gives
# the canonical precedence: built-in defaults < build.yml < command-line overrides.
set(i 0)
while(i LESS argc)
    list(GET HYB_ARGS ${i} arg)
    if(arg MATCHES "^--config=(.+)$")
        set(HYB_CONFIG_PATH "${CMAKE_MATCH_1}")
        set(HYB_CONFIG_REQUIRED ON)
    elseif(arg STREQUAL "--config")
        math(EXPR i "${i}+1")
        if(i GREATER_EQUAL argc)
            message(FATAL_ERROR "--config requires a path")
        endif()
        list(GET HYB_ARGS ${i} HYB_CONFIG_PATH)
        set(HYB_CONFIG_REQUIRED ON)
    elseif(arg STREQUAL "--no-config")
        set(HYB_CONFIG_PATH "")
        set(HYB_NO_CONFIG TRUE)
    elseif(arg STREQUAL "--print-build-dir")
        set(HYB_PRINT_BUILD_DIR TRUE)
    elseif(arg STREQUAL "--build-dir")
        math(EXPR i "${i}+1")
        if(i GREATER_EQUAL argc)
            message(FATAL_ERROR "--build-dir requires a path")
        endif()
        list(GET HYB_ARGS ${i} HYB_CLI_BUILD_DIR)
        set(HYB_BUILD_DIR "${HYB_CLI_BUILD_DIR}")
    elseif(arg MATCHES "^--build-dir=(.+)$")
        set(HYB_CLI_BUILD_DIR "${CMAKE_MATCH_1}")
        set(HYB_BUILD_DIR "${HYB_CLI_BUILD_DIR}")
    endif()
    math(EXPR i "${i}+1")
endwhile()

if(NOT HYB_CONFIG_PATH STREQUAL "")
    if(NOT IS_ABSOLUTE "${HYB_CONFIG_PATH}")
        set(HYB_CONFIG_PATH "${HYREMOTE_SOURCE_DIR}/${HYB_CONFIG_PATH}")
    endif()
    cmake_path(NORMAL_PATH HYB_CONFIG_PATH)
    hyb_load_config("${HYB_CONFIG_PATH}")
endif()

# A command-line --build-dir is an explicit override of build.yml's directory.
if(NOT "${HYB_CLI_BUILD_DIR}" STREQUAL "")
    set(HYB_BUILD_DIR "${HYB_CLI_BUILD_DIR}")
endif()

if(HYB_NO_CONFIG)
    message(WARNING
        "DIAGNOSTIC MODE: --no-config ignores build.yml. Integrations, examples and tests "
        "may be a smaller product surface than canonical build.cmd test; do not use this "
        "run as all-integration acceptance evidence.")
endif()

# Internal dry-run used by build.cmd to locate the handoff files. It must not
# discover Qt or prompt; it only resolves the configured build directory.
if(HYB_PRINT_BUILD_DIR)
    if(NOT IS_ABSOLUTE "${HYB_BUILD_DIR}")
        set(HYB_BUILD_DIR "${HYREMOTE_SOURCE_DIR}/${HYB_BUILD_DIR}")
    endif()
    cmake_path(NORMAL_PATH HYB_BUILD_DIR)
    message("HYREMOTE_BUILD_DIR=${HYB_BUILD_DIR}")
    return()
endif()

# The first bare word is the subcommand. It is read before the option loop so that loop keeps sole ownership of
# every option, and `help` is folded into --help here so the usage text exists in exactly one place.
set(i 0)
while(i LESS argc)
    list(GET HYB_ARGS ${i} arg)
    if(NOT arg MATCHES "^-")
        set(HYB_SUBCOMMAND "${arg}")
        break()
    endif()
    math(EXPR i "${i}+1")
endwhile()
if(HYB_SUBCOMMAND STREQUAL "help")
    list(APPEND HYB_ARGS "--help")
    # argc was measured before this fold, so it has to be measured again or the option loop would never see the word
    # that was just added to the list it iterates.
    list(LENGTH HYB_ARGS argc)
endif()

# Pass 2 applies explicit one-off overrides.
set(i 0)
while(i LESS argc)
    list(GET HYB_ARGS ${i} arg)
    if(arg STREQUAL "--help")
        message(STATUS "HyRemote build entry point\n\nUsage: build.cmd [command] [options]\n\nCommands: build (default) | install | test | clean | rebuild | help\n\nConfiguration precedence: defaults < build.yml < command line\n\n  --config=FILE\n  --mode=cpp|qml|generic|qpa|all|runtime|minimal\n  --integrations=cpp,qml,generic,qpa\n  --cpp|--no-cpp --qml|--no-qml --generic|--no-generic --qpa|--no-qpa\n  --security | --no-security\n  --build-type=Release|Debug --build-dir=DIR --generator=NAME\n  --qt-prefix=PATH (advanced; normal users select a Kit or profile)\n  --toolchain=FILE.cmake\n  --c-compiler=PATH --cxx-compiler=PATH\n  --tests|--no-tests --run-tests|--no-run-tests\n  --examples|--no-examples --test-filter=REGEX --test-exclude=REGEX --xvfb|--no-xvfb\n  --cmake=KEY=VALUE --env=KEY=VALUE (repeatable)\n  --clean -v -jN --jobs=N --show-config --no-prompt")
        return()
    elseif(arg MATCHES "^--config=" OR arg STREQUAL "--no-config")
        # Already consumed in pass 1.
    elseif(arg STREQUAL "--config")
        math(EXPR i "${i}+1")
    elseif(arg STREQUAL "--mode" OR arg STREQUAL "--integrations" OR arg STREQUAL "--build-type"
           OR arg STREQUAL "--build-dir" OR arg STREQUAL "--generator" OR arg STREQUAL "--qt-prefix"
           OR arg STREQUAL "--toolchain" OR arg STREQUAL "--c-compiler" OR arg STREQUAL "--cxx-compiler"
           OR arg STREQUAL "--test-exclude" OR arg STREQUAL "--test-filter" OR arg STREQUAL "--cmake" OR arg STREQUAL "--env"
           OR arg STREQUAL "--jobs")
        set(option_name "${arg}")
        math(EXPR i "${i}+1")
        if(i GREATER_EQUAL argc)
            message(FATAL_ERROR "${option_name} requires a value")
        endif()
        list(GET HYB_ARGS ${i} option_value)
        if(option_name STREQUAL "--mode")
            hyb_select_mode("${option_value}")
            if(option_value STREQUAL "minimal")
                set(HYB_TESTS_BUILD OFF)
                set(HYB_TESTS_RUN OFF)
                set(HYB_EXAMPLES OFF)
            endif()
        elseif(option_name STREQUAL "--integrations")
            hyb_select_integrations("${option_value}")
        elseif(option_name STREQUAL "--build-type")
            set(HYB_BUILD_TYPE "${option_value}")
        elseif(option_name STREQUAL "--build-dir")
            set(HYB_BUILD_DIR "${option_value}")
        elseif(option_name STREQUAL "--generator")
            set(HYB_GENERATOR "${option_value}")
        elseif(option_name STREQUAL "--qt-prefix")
            set(HYB_QT_PREFIX "${option_value}")
        elseif(option_name STREQUAL "--toolchain")
            set(HYB_TOOLCHAIN "${option_value}")
        elseif(option_name STREQUAL "--c-compiler")
            set(HYB_C_COMPILER "${option_value}")
        elseif(option_name STREQUAL "--cxx-compiler")
            set(HYB_CXX_COMPILER "${option_value}")
        elseif(option_name STREQUAL "--test-exclude")
            set(HYB_TESTS_EXCLUDE "${option_value}")
        elseif(option_name STREQUAL "--test-filter")
            if(option_value STREQUAL "")
                message(FATAL_ERROR "--test-filter requires a nonempty CTest regex")
            endif()
            set(HYB_TESTS_FILTER "${option_value}")
        elseif(option_name STREQUAL "--cmake")
            if(NOT option_value MATCHES "^([^=]+)=(.*)$")
                message(FATAL_ERROR "--cmake expects KEY=VALUE")
            endif()
            hyb_append_pair(HYB_CMAKE_CACHE_ENTRIES "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
        elseif(option_name STREQUAL "--env")
            if(NOT option_value MATCHES "^([^=]+)=(.*)$")
                message(FATAL_ERROR "--env expects KEY=VALUE")
            endif()
            hyb_append_pair(HYB_ENV_ENTRIES "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
        elseif(option_name STREQUAL "--jobs")
            if(NOT option_value MATCHES "^[1-9][0-9]*$")
                message(FATAL_ERROR "--jobs expects a positive integer")
            endif()
            set(HYB_JOBS "${option_value}")
        endif()
    elseif(arg MATCHES "^--mode=(.+)$")
        hyb_select_mode("${CMAKE_MATCH_1}")
        if(CMAKE_MATCH_1 STREQUAL "minimal")
            set(HYB_TESTS_BUILD OFF)
            set(HYB_TESTS_RUN OFF)
            set(HYB_EXAMPLES OFF)
        endif()
    elseif(arg MATCHES "^--integrations=(.*)$")
        hyb_select_integrations("${CMAKE_MATCH_1}")
    elseif(arg STREQUAL "--cpp")
        set(HYB_CPP ON)
    elseif(arg STREQUAL "--no-cpp")
        set(HYB_CPP OFF)
    elseif(arg STREQUAL "--qml")
        set(HYB_QML ON)
    elseif(arg STREQUAL "--no-qml")
        set(HYB_QML OFF)
    elseif(arg STREQUAL "--generic")
        set(HYB_GENERIC ON)
    elseif(arg STREQUAL "--no-generic")
        set(HYB_GENERIC OFF)
    elseif(arg STREQUAL "--qpa")
        set(HYB_QPA ON)
    elseif(arg STREQUAL "--no-qpa")
        set(HYB_QPA OFF)
    elseif(arg STREQUAL "--security")
        set(HYB_SECURITY ON)
    elseif(arg STREQUAL "--no-security")
        set(HYB_SECURITY OFF)
    elseif(arg MATCHES "^--build-type=(.+)$")
        set(HYB_BUILD_TYPE "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--build-dir=(.+)$")
        set(HYB_BUILD_DIR "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--generator=(.+)$")
        set(HYB_GENERATOR "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--qt-prefix=(.+)$")
        set(HYB_QT_PREFIX "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--toolchain=(.+)$")
        set(HYB_TOOLCHAIN "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--c-compiler=(.+)$")
        set(HYB_C_COMPILER "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--cxx-compiler=(.+)$")
        set(HYB_CXX_COMPILER "${CMAKE_MATCH_1}")
    elseif(arg STREQUAL "--tests")
        set(HYB_TESTS_BUILD ON)
    elseif(arg STREQUAL "--no-tests")
        set(HYB_TESTS_BUILD OFF)
        set(HYB_TESTS_RUN OFF)
    elseif(arg STREQUAL "--run-tests")
        set(HYB_TESTS_BUILD ON)
        set(HYB_TESTS_RUN ON)
    elseif(arg STREQUAL "--no-run-tests")
        set(HYB_TESTS_RUN OFF)
    elseif(arg STREQUAL "--examples")
        set(HYB_EXAMPLES ON)
    elseif(arg STREQUAL "--no-examples")
        set(HYB_EXAMPLES OFF)
    elseif(arg MATCHES "^--test-exclude=(.*)$")
        set(HYB_TESTS_EXCLUDE "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--test-filter=(.*)$")
        if("${CMAKE_MATCH_1}" STREQUAL "")
            message(FATAL_ERROR "--test-filter requires a nonempty CTest regex")
        endif()
        set(HYB_TESTS_FILTER "${CMAKE_MATCH_1}")
    elseif(arg STREQUAL "--xvfb")
        set(HYB_TESTS_XVFB ON)
    elseif(arg STREQUAL "--no-xvfb")
        set(HYB_TESTS_XVFB OFF)
    elseif(arg MATCHES "^--cmake=(.+)$")
        if(NOT CMAKE_MATCH_1 MATCHES "^([^=]+)=(.*)$")
            message(FATAL_ERROR "--cmake expects KEY=VALUE")
        endif()
        hyb_append_pair(HYB_CMAKE_CACHE_ENTRIES "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
    elseif(arg MATCHES "^--env=(.+)$")
        if(NOT CMAKE_MATCH_1 MATCHES "^([^=]+)=(.*)$")
            message(FATAL_ERROR "--env expects KEY=VALUE")
        endif()
        hyb_append_pair(HYB_ENV_ENTRIES "${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
    elseif(arg STREQUAL "--clean")
        set(HYB_CLEAN ON)
    elseif(arg STREQUAL "-v" OR arg STREQUAL "--verbose")
        set(HYB_VERBOSE ON)
    elseif(arg STREQUAL "--show-config")
        set(HYB_SHOW_CONFIG ON)
    elseif(arg STREQUAL "--no-prompt")
        set(HYB_NO_PROMPT ON)
    elseif(arg MATCHES "^-j([1-9][0-9]*)$")
        set(HYB_JOBS "${CMAKE_MATCH_1}")
    elseif(arg MATCHES "^--jobs=([1-9][0-9]*)$")
        set(HYB_JOBS "${CMAKE_MATCH_1}")
    elseif(NOT arg MATCHES "^-")
        # Already consumed as the subcommand.
    else()
        message(FATAL_ERROR "Unknown build option '${arg}'. Use --help.")
    endif()
    math(EXPR i "${i}+1")
endwhile()

# What the invocation does. Options keep working beside the command, so "build.cmd install --security" configures
# the tree it installs; nothing here is a second configuration system.
if(HYB_SUBCOMMAND STREQUAL "build")
    # configure if required, then compile
elseif(HYB_SUBCOMMAND STREQUAL "install")
    # build if required, then install
    set(HYB_INSTALL ON)
elseif(HYB_SUBCOMMAND STREQUAL "test")
    # the test command owns both switches, so tests are built and run even when build.yml leaves them off
    set(HYB_TESTS_BUILD ON)
    set(HYB_TESTS_RUN ON)
elseif(HYB_SUBCOMMAND STREQUAL "clean")
    set(HYB_CLEAN ON)
elseif(HYB_SUBCOMMAND STREQUAL "rebuild")
    set(HYB_CLEAN ON)
else()
    message(FATAL_ERROR
        "Unknown command '${HYB_SUBCOMMAND}'. Use one of: build, install, test, clean, rebuild, help.")
endif()

if(HYB_TESTS_RUN AND NOT HYB_TESTS_BUILD)
    set(HYB_TESTS_BUILD ON)
endif()

function(hyb_resolve_path variable must_exist description)
    set(value "${${variable}}")
    if(value STREQUAL "")
        return()
    endif()
    if(NOT IS_ABSOLUTE "${value}" AND value MATCHES "[/\\\\]")
        set(value "${HYREMOTE_SOURCE_DIR}/${value}")
    endif()
    if(IS_ABSOLUTE "${value}")
        cmake_path(NORMAL_PATH value)
    endif()
    if(must_exist AND value MATCHES "[/\\\\]" AND NOT EXISTS "${value}")
        message(FATAL_ERROR "${description} does not exist: ${value}")
    endif()
    set(${variable} "${value}" PARENT_SCOPE)
endfunction()

set(_hyb_a2 OFF)
set(_hyb_a2_seen FALSE)
set(_hyb_qpa_a0 OFF)
set(_hyb_qpa_a0_seen FALSE)
set(_hyb_qpa_a1 OFF)
set(_hyb_qpa_a1_seen FALSE)
foreach(_entry IN LISTS HYB_CMAKE_CACHE_ENTRIES)
    if(_entry MATCHES "^HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX(:[^=]+)?=(.*)$")
        set(_a2_type "${CMAKE_MATCH_1}")
        set(_a2_value "${CMAKE_MATCH_2}")
        if(_hyb_a2_seen OR (NOT _a2_type STREQUAL "" AND NOT _a2_type STREQUAL ":BOOL")
           OR NOT _a2_value MATCHES "^(ON|OFF)$")
            message(FATAL_ERROR "A2a profile accepts one BOOL cache key, ON or OFF only")
        endif()
        set(_hyb_a2_seen TRUE)
        set(_hyb_a2 "${_a2_value}")
    elseif(_entry MATCHES "^HYREMOTE_QPA_QUALIFY_6121(:[^=]+)?=(.*)$")
        set(_a0_type "${CMAKE_MATCH_1}")
        set(_a0_value "${CMAKE_MATCH_2}")
        if(_hyb_qpa_a0_seen OR (NOT _a0_type STREQUAL "" AND NOT _a0_type STREQUAL ":BOOL")
           OR NOT _a0_value MATCHES "^(ON|OFF)$")
            message(FATAL_ERROR "A0 profile accepts one BOOL cache key, ON or OFF only")
        endif()
        set(_hyb_qpa_a0_seen TRUE)
        set(_hyb_qpa_a0 "${_a0_value}")
    elseif(_entry MATCHES "^HYREMOTE_QPA_QUALIFY_6121_WINDOWS(:[^=]+)?=(.*)$")
        set(_a1_type "${CMAKE_MATCH_1}")
        set(_a1_value "${CMAKE_MATCH_2}")
        if(_hyb_qpa_a1_seen OR (NOT _a1_type STREQUAL "" AND NOT _a1_type STREQUAL ":BOOL")
           OR NOT _a1_value MATCHES "^(ON|OFF)$")
            message(FATAL_ERROR "A1 profile accepts one BOOL cache key, ON or OFF only")
        endif()
        set(_hyb_qpa_a1_seen TRUE)
        set(_hyb_qpa_a1 "${_a1_value}")
    endif()
endforeach()
if(_hyb_a2 AND (HYB_QT_PREFIX STREQUAL "" OR HYB_QPA OR _hyb_qpa_a0 OR _hyb_qpa_a1 OR NOT HYB_BUILD_TYPE STREQUAL "Release"))
    message(FATAL_ERROR "A2a qualification requires explicit --qt-prefix, Release and no QPA profile")
endif()
if(_hyb_qpa_a0 AND _hyb_qpa_a1)
    message(FATAL_ERROR "A0 and A1 are mutually exclusive")
endif()
if((_hyb_qpa_a0 OR _hyb_qpa_a1) AND (HYB_QT_PREFIX STREQUAL "" OR NOT HYB_QPA OR NOT HYB_BUILD_TYPE STREQUAL "Release"))
    message(FATAL_ERROR "QPA qualification requires explicit --qt-prefix, QPA and Release")
endif()

# Internal handoff from build.cmd's numbered selection. The user never types
# this; it keeps the public --qt-prefix option out of the prompt implementation.
if(HYB_QT_PREFIX STREQUAL "" AND NOT "$ENV{HYREMOTE_QT_SELECTION}" STREQUAL "")
    set(HYB_QT_PREFIX "$ENV{HYREMOTE_QT_SELECTION}")
endif()

hyb_resolve_path(HYB_QT_PREFIX TRUE "Qt prefix")
hyb_resolve_path(HYB_TOOLCHAIN TRUE "Toolchain file")
hyb_resolve_path(HYB_C_COMPILER TRUE "C compiler")
hyb_resolve_path(HYB_CXX_COMPILER TRUE "C++ compiler")

# --------------------------------------------------------------------------- Qt discovery
#
# Precedence is deliberate and absolute: a --qt-prefix on the command line, or a value in build.yml, is used exactly as
# given and is never second-guessed. Only an empty prefix is resolved here, first from the environment, then from the
# platform's standard installer layout. Discovery adopts a kit only when exactly one candidate is both real and usable;
# a previous managed build identity is reused only when the current environment supplies no Qt roots.
# Anything else fails closed for an execution that actually needs Qt, while report-only runs state the unresolved tier
# without guessing. A deliberately Core-only build may continue without Qt when the runtime/frontends/examples/tests
# are all disabled explicitly.
#
# Nothing here writes an absolute Qt path into the repository: the resolved value lives in memory and in the build
# tree's own identity marker, both of which are untracked.

# A kit's directory name is the layout's own contract: <Qt>/<version>/<kit>, and every platform's installer names
# the kit by the target arch and the compiler family it was built for - msvc2022_64, msvc2022_arm64, mingw_64,
# llvm-mingw_64 on Windows; gcc_64, linux_gcc_64, clang_64, linux_clang_64 on a desktop POSIX. One model reads that
# name on every platform, because the markers are the same markers: a kit is classified by the compiler family its
# name states, and a name that states none - android_*, wasm_*, ios_* - is classified as unknown and rejected by the
# compiler-family check instead of being guessed at. The kit is still validated by requiring the real Qt6Config.cmake
# below, so the name can only reject, never invent, a candidate.
# A Kit prefix does not have to follow the Online Installer's `<version>/<kit>` layout. Vendor/CI prefixes such as
# `/opt/vendor/qt-gcc_64` are valid when they carry the Qt CMake package. Read the package's own version instead of
# inferring it from a parent directory name, then fall back to the layout only for older/synthetic fixtures.
function(hyb_qt_version_from_prefix prefix out_version)
    set(_version "")
    foreach(_config_version IN ITEMS
            "lib/cmake/Qt6/Qt6ConfigVersion.cmake"
            "lib/cmake/Qt5/Qt5ConfigVersion.cmake")
        set(_path "${prefix}/${_config_version}")
        if(EXISTS "${_path}")
            file(READ "${_path}" _config_text)
            if(_config_text MATCHES "PACKAGE_VERSION[ \t]+\"([0-9]+\\.[0-9]+\\.[0-9]+)\"")
                set(_version "${CMAKE_MATCH_1}")
                break()
            endif()
        endif()
    endforeach()
    if(_version STREQUAL "")
        get_filename_component(_version_parent "${prefix}" DIRECTORY)
        get_filename_component(_version "${_version_parent}" NAME)
    endif()
    set(${out_version} "${_version}" PARENT_SCOPE)
endfunction()

function(hyb_qt_kit_class kit_dir out_class)
    get_filename_component(_kit "${kit_dir}" NAME)
    if(_kit MATCHES "arm64|aarch64")
        set(_arch "arm64")
    else()
        set(_arch "x64")
    endif()
    if(_kit MATCHES "llvm|clang")
        # llvm-mingw_64 and clang_64 are the same family: the kit is clang-based.
        set(_family "clang")
        set(_needs "clang++")
    elseif(_kit MATCHES "mingw|gcc")
        set(_family "gcc")
        set(_needs "g++")
    elseif(_kit MATCHES "msvc")
        set(_family "msvc")
        set(_needs "cl.exe")
    else()
        set(_family "unknown")
        set(_needs "a compiler family this kit's name does not state")
    endif()
    set(${out_class} "${_arch}:${_family}:${_needs}" PARENT_SCOPE)
endfunction()

# Where a Qt kit may be installed. This is the only platform-specific part of Qt discovery, and it is an objective
# fact about the platform rather than a policy: the environment tier is shared precedence, and the platform tier is
# one install root per platform whose version directories hold one kit per compiler family. Everything else about
# discovery - the Qt6Config.cmake validation, the classification, the unique-candidate rule, the ambiguity refusal
# and the diagnostics - is the same on every platform.
# The environment tier: the roots this shell was explicitly told about. A value here is a choice the caller made, so
# the tier is resolved on its own - a kit the platform layout happens to add must never turn an explicit choice into an
# ambiguity, and a broken explicit choice must not be silently replaced by one the caller did not name.
function(hyb_qt_environment_roots out_roots)
    set(_roots "")

    foreach(_env IN ITEMS QTDIR CMAKE_PREFIX_PATH)
        # $ENV{} takes a literal name: CMake does not expand a variable inside it, and doing so is the bad variable
        # reference the repository's own parsing gate reports.
        set(_env_value "")
        if(_env STREQUAL "QTDIR")
            set(_env_value "$ENV{QTDIR}")
        elseif(_env STREQUAL "CMAKE_PREFIX_PATH")
            set(_env_value "$ENV{CMAKE_PREFIX_PATH}")
        endif()

        if(NOT _env_value STREQUAL "")
            set(_paths "${_env_value}")
            string(REPLACE "\\" "/" _paths "${_paths}")
            foreach(_entry IN LISTS _paths)
                if(NOT _entry STREQUAL "")
                    string(REGEX REPLACE "[/]+$" "" _entry "${_entry}")
                    list(APPEND _roots "${_entry}")
                endif()
            endforeach()
        endif()
    endforeach()

    set(${out_roots} "${_roots}" PARENT_SCOPE)
endfunction()

# The platform tier: this platform's own standard install layout, so that a developer who installed a qualified kit the
# normal way does not have to export an environment variable first.
#
# This is the only platform-specific part of discovery and it contributes roots only: the validation, the
# classification, the unique-candidate rule, the ambiguity refusal and the diagnostics are shared by both tiers.
#
# HYREMOTE_QT_DISCOVERY_ROOTS replaces those install roots for a caller that has to place the kits somewhere else - the
# repository's own regression does exactly that, so it exercises this rule instead of a copy of it. The version
# directory globbing and the validation are the same either way, and nothing here writes an absolute path into the
# repository.
function(hyb_qt_platform_roots out_roots)
    set(_roots "")

    if(WIN32)
        set(_install_roots "C:/Qt")
    else()
        set(_install_roots "/opt/Qt" "$ENV{HOME}/Qt")
    endif()
    # The override is platform-independent: a caller/test that places kits outside the
    # platform's default install root must be able to exercise the same discovery rule on
    # Windows as on POSIX. Without this, Windows always scanned C:/Qt and the Qt5 regression
    # could not be tested hermetically.
    if(NOT "$ENV{HYREMOTE_QT_DISCOVERY_ROOTS}" STREQUAL "")
        set(_install_roots "$ENV{HYREMOTE_QT_DISCOVERY_ROOTS}")
    endif()
    foreach(_install_root IN LISTS _install_roots)
        if(_install_root STREQUAL "" OR NOT IS_DIRECTORY "${_install_root}")
            continue()
        endif()
        file(GLOB _version_dirs "${_install_root}/5.*" "${_install_root}/6.*")
        foreach(_version_dir IN LISTS _version_dirs)
            file(GLOB _kit_dirs "${_version_dir}/*")
            foreach(_kit_dir IN LISTS _kit_dirs)
                list(APPEND _roots "${_kit_dir}")
            endforeach()
        endforeach()
    endforeach()

    set(${out_roots} "${_roots}" PARENT_SCOPE)
endfunction()

# The candidates of one tier, with the one rule that decides what "the same kit" means.
#
# Two roots are one kit only when they resolve to the same physical directory. A symlink, a second spelling of the same
# path or one kit reachable through two environment variables is therefore not a false ambiguity, while two genuinely
# different prefixes stay two candidates even when the Qt version, the kit class and the bytes of their Qt6Config.cmake
# are identical: Qt ships byte-identical configuration files across the kits of a release, so file content cannot
# decide identity, and neither can a version number or a directory name.
function(hyb_qt_tier_candidates roots out_list)
    set(_candidates "")
    set(_seen_prefixes "")

    foreach(_root IN LISTS roots)
        if(NOT EXISTS "${_root}/lib/cmake/Qt6/Qt6Config.cmake"
           AND NOT EXISTS "${_root}/lib/cmake/Qt5/Qt5Config.cmake")
            continue()
        endif()
        file(REAL_PATH "${_root}" _canonical)
        string(REGEX REPLACE "[/]+$" "" _canonical "${_canonical}")
        if(_canonical IN_LIST _seen_prefixes)
            continue()
        endif()
        list(APPEND _seen_prefixes "${_canonical}")
        hyb_qt_kit_class("${_root}" _class)
        list(APPEND _candidates "${_root}|${_class}")
    endforeach()

    set(${out_list} "${_candidates}" PARENT_SCOPE)
endfunction()

# Qt is a precondition of configuring a Qt-dependent product, not of running the entry point: `clean` and `help`
# report without ever looking for Qt. `--show-config` resolves and reports the tier too, but remains report-only.
set(HYB_QT_DISCOVERY_REQUIRED FALSE)
if(HYB_SUBCOMMAND STREQUAL "build"
   OR HYB_SUBCOMMAND STREQUAL "install"
   OR HYB_SUBCOMMAND STREQUAL "test"
   OR HYB_SUBCOMMAND STREQUAL "rebuild"
   OR HYB_SHOW_CONFIG)
    set(HYB_QT_DISCOVERY_REQUIRED TRUE)
endif()

# Common Runtime is ON by product default, but it is a cache-level product option rather than a frontend field in
# build.yml. Read the final repeated --cmake value the same way CMake will: last value wins. This lets the intentionally
# Core-only escape hatch remain Qt-free while every runtime/frontend/example/test execution fails discovery closed.
set(_qt_runtime_requested TRUE)
foreach(_qt_cache_entry IN LISTS HYB_CMAKE_CACHE_ENTRIES)
    if(_qt_cache_entry MATCHES "^HYREMOTE_BUILD_REMOTE_ACCESS=(.*)$")
        string(TOUPPER "${CMAKE_MATCH_1}" _qt_runtime_value)
        if(_qt_runtime_value STREQUAL "" OR _qt_runtime_value MATCHES "^(OFF|FALSE|NO|0)$")
            set(_qt_runtime_requested FALSE)
        elseif(_qt_runtime_value MATCHES "^(ON|TRUE|YES|1)$")
            set(_qt_runtime_requested TRUE)
        endif()
    endif()
endforeach()
set(_qt_execution_needs_qt FALSE)
if(_qt_runtime_requested OR HYB_EXAMPLES OR HYB_TESTS_BUILD
   OR HYB_CPP OR HYB_QML OR HYB_GENERIC OR HYB_QPA)
    set(_qt_execution_needs_qt TRUE)
endif()

# A managed build tree records its previous Qt identity, but it is not the
# authority for the current Kit. A caller's current environment (including
# an invalid or ambiguous choice) must be resolved before reusing that
# identity; otherwise switching the Kit can silently build against old Qt.
# Explicit CLI/profile prefixes still take precedence over both.
set(_qt_environment_roots "")
if(HYB_QT_PREFIX STREQUAL "" AND HYB_QT_DISCOVERY_REQUIRED)
    hyb_qt_environment_roots(_qt_environment_roots)
endif()
if(HYB_QT_PREFIX STREQUAL "" AND NOT _qt_environment_roots
   AND NOT HYB_BUILD_DIR STREQUAL ""
   AND NOT "$ENV{HYREMOTE_QT_IGNORE_IDENTITY}" STREQUAL "1")
    # Resolve the build directory against the repository before reading its
    # identity; the wrapper may be invoked from outside the checkout.
    if(NOT IS_ABSOLUTE "${HYB_BUILD_DIR}")
        set(HYB_BUILD_DIR "${HYREMOTE_SOURCE_DIR}/${HYB_BUILD_DIR}")
    endif()
    cmake_path(NORMAL_PATH HYB_BUILD_DIR)
    set(_qt_identity_file "${HYB_BUILD_DIR}/.hyremote-build-identity")
    if(EXISTS "${_qt_identity_file}" AND NOT IS_SYMLINK "${_qt_identity_file}")
        file(STRINGS "${_qt_identity_file}" _qt_identity_qt REGEX "^qt=")
        if(_qt_identity_qt)
            string(SUBSTRING "${_qt_identity_qt}" 3 -1 _qt_identity_prefix)
            if(NOT _qt_identity_prefix STREQUAL "" AND IS_DIRECTORY "${_qt_identity_prefix}")
                hyb_qt_version_from_prefix("${_qt_identity_prefix}" _qt_identity_version)
                set(_qt_identity_eligible TRUE)
                if(HYB_QPA AND NOT _qt_identity_version STREQUAL "6.8.3")
                    set(_qt_identity_eligible FALSE)
                elseif((HYB_GENERIC OR HYB_QML)
                       AND NOT (_qt_identity_version MATCHES "^6\\.[0-9]+\\.[0-9]+$"
                                AND NOT _qt_identity_version VERSION_LESS "6.8"))
                    set(_qt_identity_eligible FALSE)
                elseif(NOT HYB_QPA
                       AND NOT ((WIN32 AND _qt_identity_version VERSION_EQUAL "5.15.2")
                                OR (_qt_identity_version MATCHES "^6\\.[0-9]+\\.[0-9]+$"
                                    AND NOT _qt_identity_version VERSION_LESS "6.8")))
                    set(_qt_identity_eligible FALSE)
                endif()
                if(_qt_identity_eligible)
                    set(HYB_QT_PREFIX "${_qt_identity_prefix}")
                    set(HYB_QT_DISCOVERY_NOTE
                        "Qt prefix : ${HYB_QT_PREFIX} (from existing build identity)")
                endif()
            endif()
        endif()
    endif()
endif()

if(HYB_QT_PREFIX STREQUAL "" AND HYB_QT_DISCOVERY_REQUIRED)
    # Tiers are resolved in the frozen order, one at a time, and never merged into a single pool. The environment tier
    # is selected by the caller naming roots, not by those roots already containing a usable Qt. Otherwise a typo or a
    # stale QTDIR would silently fall through to /opt/Qt, $HOME/Qt or C:/Qt and replace an explicit choice.
    if(_qt_environment_roots)
        hyb_qt_tier_candidates("${_qt_environment_roots}" _qt_candidates)
        set(_qt_tier_name "environment (QTDIR / CMAKE_PREFIX_PATH)")
    else()
        hyb_qt_platform_roots(_qt_platform_roots)
        hyb_qt_tier_candidates("${_qt_platform_roots}" _qt_candidates)
        set(_qt_tier_name "this platform's installed Qt layout")
    endif()

    if(CMAKE_HOST_SYSTEM_PROCESSOR MATCHES "ARM64|AARCH64")
        set(_qt_host_arch "arm64")
    else()
        set(_qt_host_arch "x64")
    endif()

    # The compiler family the shell can actually use. Mixing an MSVC kit with a MinGW compiler (or the reverse) links
    # nothing, so a kit whose compiler this environment does not provide is not a candidate.
    find_program(_qt_cl cl.exe)
    find_program(_qt_gxx g++)
    find_program(_qt_clangxx clang++)
    set(_qt_have_msvc FALSE)
    set(_qt_have_gcc FALSE)
    set(_qt_have_clang FALSE)
    if(_qt_cl)
        set(_qt_have_msvc TRUE)
    endif()
    if(_qt_gxx)
        set(_qt_have_gcc TRUE)
    endif()
    if(_qt_clangxx)
        set(_qt_have_clang TRUE)
    endif()

    set(_qt_usable "")
    set(_qt_rejected "")
    foreach(_candidate IN LISTS _qt_candidates)
        string(REPLACE "|" ";" _parts "${_candidate}")
        list(GET _parts 0 _prefix)
        list(GET _parts 1 _class)
        hyb_qt_version_from_prefix("${_prefix}" _qt_version)
        string(REPLACE ":" ";" _fields "${_class}")
        list(GET _fields 0 _arch)
        list(GET _fields 1 _family)
        list(GET _fields 2 _needs)
        if(HYB_QPA AND NOT _qt_version STREQUAL "6.8.3")
            list(APPEND _qt_rejected "${_prefix} (QPA needs exact Qt 6.8.3 private ABI)")
        elseif((HYB_GENERIC OR HYB_QML)
               AND NOT (_qt_version MATCHES "^6\\.[0-9]+\\.[0-9]+$"
                        AND NOT _qt_version VERSION_LESS "6.8"))
            list(APPEND _qt_rejected "${_prefix} (Generic/QML need Qt6 >= 6.8)")
        elseif(NOT HYB_QPA
               AND NOT ((WIN32 AND _qt_version VERSION_EQUAL "5.15.2")
                        OR (_qt_version MATCHES "^6\\.[0-9]+\\.[0-9]+$"
                            AND NOT _qt_version VERSION_LESS "6.8")))
            list(APPEND _qt_rejected "${_prefix} (not buildable: needs Qt6 >= 6.8, or Windows Qt 5.15.2 for bounded C++/Widgets)")
        elseif(HYB_QPA AND NOT _qt_version STREQUAL "6.8.3")
            list(APPEND _qt_rejected "${_prefix} (QPA needs exact Qt 6.8.3 private ABI)")
        elseif(NOT _arch STREQUAL _qt_host_arch)
            list(APPEND _qt_rejected "${_prefix}  (targets ${_arch}; this host is ${_qt_host_arch})")
        elseif(_family STREQUAL "unknown")
            list(APPEND _qt_rejected "${_prefix}  (its directory name states no compiler family)")
        elseif(NOT _qt_have_${_family})
            list(APPEND _qt_rejected "${_prefix}  (needs ${_needs}, which this shell does not provide)")
        else()
            list(APPEND _qt_usable "${_prefix}")
        endif()
    endforeach()

    # The command a reader has to be able to paste is the one for the shell they are in, so every message below is
    # written for the platform it is printed on instead of naming another platform's layout and toolchain.
    if(WIN32)
        set(_qt_choose_command ".\\build.cmd ${HYB_SUBCOMMAND} --qt-prefix=<one-of-these>")
        set(_qt_kit_example ".\\build.cmd ${HYB_SUBCOMMAND} --qt-prefix=<path-to-Qt/6.8.3/mingw_64>")
    else()
        set(_qt_choose_command "sh ./build.cmd ${HYB_SUBCOMMAND} --qt-prefix=<one-of-these>")
        set(_qt_kit_example "sh ./build.cmd ${HYB_SUBCOMMAND} --qt-prefix=<path-to-Qt/6.8.3/gcc_64>")
    endif()
    if(_qt_tier_name STREQUAL "environment (QTDIR / CMAKE_PREFIX_PATH)")
        set(_qt_searched "QTDIR and CMAKE_PREFIX_PATH (environment tier; platform discovery was not consulted)")
    elseif(WIN32)
        set(_qt_searched "C:/Qt/<version>/<kit> (Qt 5/6 inventoried)")
    else()
        set(_qt_searched "/opt/Qt/<version>/<kit> and \$HOME/Qt/<version>/<kit>")
    endif()

    # A report-only run is not an execution. `--show-config` returns before any phase runs, so a discovery problem is
    # reported and the run still finishes. A Core-only execution also remains valid without Qt when the runtime and all
    # Qt-facing product surfaces were explicitly disabled. Every other execution must stop here instead of letting a
    # later find_package() discover a kit outside the authority that just failed to resolve one.
    set(_qt_discovery_fatal FALSE)
    if(NOT HYB_SHOW_CONFIG
       AND _qt_execution_needs_qt
       AND (HYB_SUBCOMMAND STREQUAL "build"
            OR HYB_SUBCOMMAND STREQUAL "install"
            OR HYB_SUBCOMMAND STREQUAL "test"
            OR HYB_SUBCOMMAND STREQUAL "rebuild"))
        set(_qt_discovery_fatal TRUE)
    endif()

    if(_qt_usable)
        list(LENGTH _qt_usable _qt_usable_count)
        if(_qt_usable_count EQUAL 1)
            list(GET _qt_usable 0 HYB_QT_PREFIX)
            cmake_path(NORMAL_PATH HYB_QT_PREFIX)
            set(HYB_QT_DISCOVERY_NOTE "Qt prefix : ${HYB_QT_PREFIX} (discovered)")
            # Exactly one usable kit is not a problem to report: it is the resolution. A kit this shell cannot
            # use is a diagnostic detail, so it is printed where diagnostics are printed and never next to a
            # successful selection, which is what made a correct resolution read as a failure.
            if(HYB_VERBOSE AND _qt_rejected)
                message(STATUS "  Qt kits found but not usable: ${_qt_rejected}")
            endif()
        else()
            # Multiple usable Qt versions/Kits are a product choice, not a heuristic.
            # A typed number is required on a real console; CI and reports never prompt.
            set(_qt_menu "")
            set(_qt_num 0)
            foreach(_prefix IN LISTS _qt_usable)
                math(EXPR _qt_num "${_qt_num}+1")
                hyb_qt_version_from_prefix("${_prefix}" _version)
                get_filename_component(_kit "${_prefix}" NAME)
                string(APPEND _qt_menu "\n  [${_qt_num}] Qt ${_version} / ${_kit}: ${_prefix}")
                if(NOT _version STREQUAL "6.8.3")
                    string(APPEND _qt_menu " (not a qualified reference Kit)")
                endif()
            endforeach()
            string(CONCAT _qt_choice_help
                "Several Qt 6.8+ kits on this machine could build HyRemote; none is a default.\n"
                "Resolved tier: ${_qt_tier_name}\n"
                "Candidates:${_qt_menu}\n"
                "Specify build.yml qt.prefix or ${_qt_choose_command} to skip selection.")
            if(_qt_rejected)
                string(APPEND _qt_choice_help "\nNot selectable with this build configuration: ${_qt_rejected}")
            endif()
            set(_qt_no_console FALSE)
            if(HYB_NO_PROMPT OR HYB_SHOW_CONFIG OR NOT _qt_discovery_fatal
               OR "$ENV{CI}" STREQUAL "true" OR "$ENV{CI}" STREQUAL "1"
               OR "$ENV{GITHUB_ACTIONS}" STREQUAL "true"
               OR "$ENV{HYREMOTE_NO_PROMPT}" STREQUAL "1")
                set(_qt_no_console TRUE)
            endif()
            if(_qt_no_console)
                if(_qt_discovery_fatal)
                    message(FATAL_ERROR "${_qt_choice_help}\nNo interactive selection in CI/--no-prompt. No Kit chosen.")
                else()
                    message(WARNING "${_qt_choice_help}\nRead-only report: no Kit chosen.")
                endif()
            else()
                message(STATUS "${_qt_choice_help}")
                if(WIN32)
                    # CMake execute_process stdin is a pipe even when the parent
                    # is an interactive terminal, so CON/CONIN$ cannot be read
                    # reliably (notably under Windows Terminal/ConPTY). Leave the
                    # actual prompt to build.cmd, which owns the terminal, and
                    # hand it a stable candidate list plus a sentinel.
                    set(_qt_handoff_dir "$ENV{HYREMOTE_QT_HANDOFF_DIR}")
                    if(_qt_handoff_dir STREQUAL "")
                        set(_qt_handoff_dir "${HYREMOTE_SOURCE_DIR}/build")
                    endif()
                    cmake_path(NORMAL_PATH _qt_handoff_dir)
                    file(MAKE_DIRECTORY "${_qt_handoff_dir}")
                    set(_qt_candidate_file
                        "${_qt_handoff_dir}/.hyremote-qt-candidates")
                    file(WRITE "${_qt_candidate_file}" "")
                    math(EXPR _qt_candidate_index "0")
                    foreach(_prefix IN LISTS _qt_usable)
                        math(EXPR _qt_candidate_index "${_qt_candidate_index}+1")
                        file(APPEND "${_qt_candidate_file}"
                             "${_qt_candidate_index}|${_prefix}\n")
                    endforeach()
                    file(WRITE
                        "${_qt_handoff_dir}/.hyremote-qt-choice-required"
                        "required\n")
                    message(FATAL_ERROR
                        "${_qt_choice_help}\nHYREMOTE_QT_KIT_CHOICE_REQUIRED")
                else()
                    execute_process(
                        COMMAND sh "${CMAKE_CURRENT_LIST_DIR}/HyRemoteQtKitPrompt.sh" "${_qt_usable_count}"
                        RESULT_VARIABLE _qt_prompt_code OUTPUT_VARIABLE _qt_prompt_answer)
                endif()
                string(STRIP "${_qt_prompt_answer}" _qt_prompt_answer)
                if(_qt_prompt_code EQUAL 0
                   AND _qt_prompt_answer MATCHES "^HYREMOTE_QT_KIT_CHOICE=([1-9][0-9]*)$")
                    set(_qt_choice "${CMAKE_MATCH_1}")
                    if(_qt_choice GREATER _qt_usable_count)
                        message(FATAL_ERROR "Qt Kit choice ${_qt_choice} is outside 1-${_qt_usable_count}; no Kit selected.")
                    endif()
                    math(EXPR _qt_index "${_qt_choice}-1")
                    list(GET _qt_usable ${_qt_index} HYB_QT_PREFIX)
                    cmake_path(NORMAL_PATH HYB_QT_PREFIX)
                    message(STATUS "Qt Kit selected by user: ${HYB_QT_PREFIX}")
                elseif(_qt_prompt_code EQUAL 0)
                    message(FATAL_ERROR "Qt Kit choice cancelled or invalid. Rerun and choose a number, or set qt.prefix.")
                else()
                    message(FATAL_ERROR "Qt Kit selection requires a real interactive console. No Kit selected.\n${_qt_choice_help}")
                endif()
            endif()
        endif()
    elseif(_qt_candidates)
        # No usable kit is an actionable failure, not a note to read past: the reasons are listed and the way out
        # is given. A reporting run still finishes, because inspecting a machine with no usable kit is exactly when
        # the report is wanted.
        set(_qt_none_message
            "Qt installations were found on this machine, but none of them can be used from this shell as it stands. "
            "Choose one explicitly and, if it needs a compiler this shell does not have, start the matching "
            "developer environment first:\n"
            "Resolved tier: ${_qt_tier_name}\n"
            "\n"
            "  ${_qt_choose_command}\n"
            "\n"
            "Found but not usable:\n    ${_qt_rejected}")
        if(_qt_discovery_fatal)
            message(FATAL_ERROR "${_qt_none_message}")
        else()
            message(WARNING "${_qt_none_message}")
        endif()
    else()
        set(_qt_missing_message
            "No Qt 6.8+ installation was found in the selected discovery tier.\n"
            "Resolved tier: ${_qt_tier_name}\n"
            "\n"
            "A Qt-dependent HyRemote build needs a Qt 6.8.3 desktop kit, which is the only qualified line today "
            "(Qt 5.15 is tracked by issue #57 and cannot configure this product):\n"
            "\n"
            "  ${_qt_kit_example}\n"
            "\n"
            "Searched: ${_qt_searched} (a kit is recognised by its lib/cmake/Qt6/Qt6Config.cmake). To build the Core "
            "library alone on purpose instead, pass -DHYREMOTE_BUILD_REMOTE_ACCESS=OFF "
            "-DHYREMOTE_BUILD_EXAMPLES=OFF -DHYREMOTE_BUILD_TESTS=OFF.")
        if(_qt_discovery_fatal)
            message(FATAL_ERROR "${_qt_missing_message}")
        else()
            message(WARNING "${_qt_missing_message}")
        endif()
    endif()
endif()

if(NOT IS_ABSOLUTE "${HYB_BUILD_DIR}")
    set(HYB_BUILD_DIR "${HYREMOTE_SOURCE_DIR}/${HYB_BUILD_DIR}")
endif()
cmake_path(NORMAL_PATH HYB_BUILD_DIR)
# NORMAL_PATH keeps a user-supplied trailing separator.  IS_SYMLINK and
# REMOVE_RECURSE treat "link/" as a directory, which would let a symlinked
# build root bypass the guard and delete the target's contents.  Strip the
# separator once, before every identity/symlink/delete decision.
string(REGEX REPLACE "[/\\\\]+$" "" HYB_BUILD_DIR "${HYB_BUILD_DIR}")
if(HYB_BUILD_DIR STREQUAL "")
    set(HYB_BUILD_DIR "/")
elseif(HYB_BUILD_DIR MATCHES "^[A-Za-z]:$")
    string(APPEND HYB_BUILD_DIR "/")
endif()

set(HYB_INTEGRATIONS "")
if(HYB_CPP)
    list(APPEND HYB_INTEGRATIONS cpp)
endif()
if(HYB_QML)
    list(APPEND HYB_INTEGRATIONS qml)
endif()
if(HYB_GENERIC)
    list(APPEND HYB_INTEGRATIONS generic)
endif()
if(HYB_QPA)
    list(APPEND HYB_INTEGRATIONS qpa)
endif()
if(HYB_INTEGRATIONS)
    string(JOIN "," HYB_INTEGRATIONS_TEXT ${HYB_INTEGRATIONS})
else()
    set(HYB_INTEGRATIONS_TEXT "runtime-only")
endif()

# Normal output is deliberately short about configuration and never short about work. Where the configuration came
# from, where the tree goes and what kind of build this is are the facts a normal run needs, and each phase then
# prints its own live progress; the full cpp/qml/generic/qpa/compiler/toolchain/env/cache dump is diagnostic and is
# printed when it is asked for. Verbose is therefore additive: it never turns a silent run into a usable one.
message(STATUS "HyRemote build")
message(STATUS "  config    : ${HYB_CONFIG_PATH}")
message(STATUS "  build dir : ${HYB_BUILD_DIR}")
message(STATUS "  build type: ${HYB_BUILD_TYPE}")
if(HYB_QT_DISCOVERY_NOTE)
    message(STATUS "  ${HYB_QT_DISCOVERY_NOTE}")
endif()

if(HYB_SHOW_CONFIG OR HYB_VERBOSE)
    message(STATUS "HyRemote build configuration")
    message(STATUS "  command           : ${HYB_SUBCOMMAND}")
    message(STATUS "  integrations.cpp  : ${HYB_CPP}")
    message(STATUS "  integrations.qml  : ${HYB_QML}")
    message(STATUS "  integrations.generic: ${HYB_GENERIC}")
    message(STATUS "  integrations.qpa  : ${HYB_QPA}")
    message(STATUS "  integrations      : ${HYB_INTEGRATIONS_TEXT}")
    message(STATUS "  transport.security: ${HYB_SECURITY}")
    message(STATUS "  build type        : ${HYB_BUILD_TYPE}")
    message(STATUS "  build dir         : ${HYB_BUILD_DIR}")
    message(STATUS "  generator         : ${HYB_GENERATOR}")
    message(STATUS "  jobs              : ${HYB_JOBS}")
    message(STATUS "  Qt prefix         : ${HYB_QT_PREFIX}")
    message(STATUS "  toolchain         : ${HYB_TOOLCHAIN}")
    message(STATUS "  C compiler        : ${HYB_C_COMPILER}")
    message(STATUS "  C++ compiler      : ${HYB_CXX_COMPILER}")
    message(STATUS "  tests             : build=${HYB_TESTS_BUILD}, run=${HYB_TESTS_RUN}, xvfb=${HYB_TESTS_XVFB}")
    message(STATUS "  tests.filter      : ${HYB_TESTS_FILTER}")
    message(STATUS "  tests.exclude     : ${HYB_TESTS_EXCLUDE}")
    message(STATUS "  examples          : ${HYB_EXAMPLES}")
    message(STATUS "  cmake cache       : ${HYB_CMAKE_CACHE_ENTRIES}")
    message(STATUS "  env               : ${HYB_ENV_ENTRIES}")
endif()

if(HYB_SHOW_CONFIG)
    return()
endif()

# A build directory is not an arbitrary delete target.  Before any clean or
# implicit rebuild, verify the effective on-disk path is a managed descendant of
# the checkout.  This is intentionally stricter than mere text prefix matching:
# path traversal and symlink/junction escapes must not redirect a cleanup outside
# the workspace or onto the workspace root itself.
function(hyb_guard_cleanup target)
    file(REAL_PATH "${HYREMOTE_SOURCE_DIR}" workspace_root)
    file(REAL_PATH "${target}" resolved_target)
    cmake_path(IS_PREFIX workspace_root "${resolved_target}" NORMALIZE _under_workspace)
    if(NOT _under_workspace OR "${workspace_root}" STREQUAL "${resolved_target}")
        message(FATAL_ERROR
            "UNSAFE_BUILD_DIRECTORY: refusing cleanup of '${target}' (resolves to '${resolved_target}'); "
            "must be a managed build tree strictly inside the repository workspace '${workspace_root}'.")
    endif()
    if(IS_SYMLINK "${target}")
        message(FATAL_ERROR
            "UNSAFE_BUILD_DIRECTORY: refusing cleanup of symlinked build directory '${target}'.")
    endif()
    set(marker "${target}/.hyremote-build-identity")
    if(NOT EXISTS "${marker}" OR IS_DIRECTORY "${marker}" OR IS_SYMLINK "${marker}")
        message(FATAL_ERROR
            "UNSAFE_BUILD_DIRECTORY: refusing cleanup of unowned directory '${target}'; "
            "missing or invalid .hyremote-build-identity marker. No files were deleted.")
    endif()
endfunction()

include("${CMAKE_CURRENT_LIST_DIR}/HyRemoteInstallTransaction.cmake")
# All mutating commands use the same stable sibling lock before reading or
# writing identities, cleanup, configuration or promotion.
hyb_build_lock("${HYB_BUILD_DIR}" build_lock)
hyb_install_guard_pending("${HYB_BUILD_DIR}")
if(HYB_INSTALL AND (IS_SYMLINK "${HYB_BUILD_DIR}" OR IS_SYMLINK "${HYB_BUILD_DIR}/.hyremote-build-identity"
       OR IS_SYMLINK "${HYB_BUILD_DIR}/install"))
    message(FATAL_ERROR "UNSAFE_INSTALL_ROOT: build directory, identity, installation or lock is a symbolic link")
endif()
if(HYB_CLEAN AND HYB_INSTALL AND EXISTS "${HYB_BUILD_DIR}")
    message(FATAL_ERROR "INSTALL_IDENTITY_MISMATCH: install with clean would remove an existing build directory; use a separate --build-dir")
endif()
if(HYB_CLEAN AND EXISTS "${HYB_BUILD_DIR}")
    hyb_guard_cleanup("${HYB_BUILD_DIR}")
    file(REMOVE_RECURSE "${HYB_BUILD_DIR}")
endif()
if(HYB_SUBCOMMAND STREQUAL "clean")
    # The install root is inside the build tree, so removing the tree removes the deployed product with it.
    message(STATUS "HYREMOTE_BUILD_DIR=${HYB_BUILD_DIR}")
    message(STATUS "HyRemote clean complete")
    return()
endif()
file(MAKE_DIRECTORY "${HYB_BUILD_DIR}")

# One build tree must not silently mix compiler/Qt/frontend/security identities, but a configuration change the tool
# can handle itself must not become the user's problem: a tree that carries HyRemote's own marker is recreated here, so
# changing build.yml or a command-line option is enough and rebuild is no longer a prerequisite.
#
# The marker is also the safety boundary. A directory that does not carry it was not created by this entry point, so it
# is never removed automatically - it fails closed and names the two ways forward. `rebuild` stays the explicit
# force-clean path must still pass hyb_guard_cleanup before deleting an existing owned tree.
set(identity
    "generator=${HYB_GENERATOR}\nqt=${HYB_QT_PREFIX}\ntoolchain=${HYB_TOOLCHAIN}\nc=${HYB_C_COMPILER}\ncxx=${HYB_CXX_COMPILER}\ncpp=${HYB_CPP}\nqml=${HYB_QML}\ngeneric=${HYB_GENERIC}\nqpa=${HYB_QPA}\nsecurity=${HYB_SECURITY}\n")
if(_hyb_a2)
    string(APPEND identity "quick_gl_a2=ON\n")
elseif(_hyb_qpa_a0)
    string(APPEND identity "qpa_a0=ON\n")
elseif(_hyb_qpa_a1)
    string(APPEND identity "qpa_a1=ON\n")
endif()
set(identity_file "${HYB_BUILD_DIR}/.hyremote-build-identity")
set(hyb_recreate_build_tree FALSE)
if(EXISTS "${identity_file}")
    file(READ "${identity_file}" previous_identity)
    if(NOT previous_identity STREQUAL identity)
        if(_hyb_a2 OR _hyb_qpa_a0 OR _hyb_qpa_a1 OR previous_identity MATCHES "(qpa_a[01]|quick_gl_a2)=ON")
            message(FATAL_ERROR "Qualification requires an independent build directory; refusing cross-Kit/profile reuse")
        endif()
        set(hyb_recreate_build_tree TRUE)
    endif()
elseif(EXISTS "${HYB_BUILD_DIR}/CMakeCache.txt")
    message(FATAL_ERROR
        "${HYB_BUILD_DIR} holds a CMake build tree that HyRemote did not create: it carries no "
        ".hyremote-build-identity marker, so HyRemote will not delete it automatically. Remove that directory "
        "yourself, or point --build-dir at another directory.")
else()
    file(GLOB hyb_build_dir_entries "${HYB_BUILD_DIR}/*")
    list(LENGTH hyb_build_dir_entries hyb_build_dir_entry_count)
    if(hyb_build_dir_entry_count GREATER 0)
        message(FATAL_ERROR
            "${HYB_BUILD_DIR} is not empty and carries no .hyremote-build-identity marker, so HyRemote did not create "
            "it and will not delete it automatically. Remove that directory yourself, or point --build-dir at another "
            "directory.")
    endif()
endif()

if(hyb_recreate_build_tree)
    if(HYB_INSTALL)
        message(FATAL_ERROR "INSTALL_IDENTITY_MISMATCH: refusing to recreate a build directory during install; use a separate --build-dir")
    endif()
    hyb_guard_cleanup("${HYB_BUILD_DIR}")
    message(STATUS "HyRemote: build configuration changed; recreating ${HYB_BUILD_DIR}")
    file(REMOVE_RECURSE "${HYB_BUILD_DIR}")
    file(MAKE_DIRECTORY "${HYB_BUILD_DIR}")
endif()
file(WRITE "${identity_file}" "${identity}")
if(HYB_INSTALL)
    if(IS_SYMLINK "${HYB_BUILD_DIR}" OR IS_SYMLINK "${identity_file}")
        message(FATAL_ERROR "UNSAFE_INSTALL_ROOT: build directory, identity or lock is a symbolic link")
    endif()
    string(SHA256 install_identity "${identity}")
    hyb_install_require_owned("${HYB_BUILD_DIR}/install" "${install_identity}")
endif()


# Every phase of a run goes through this one runner: it states which phase is starting, lets the phase's own output
# reach the console as it is produced, and keeps the same log file the callers that read it always read. The
# duplication is CMake's own (ECHO_OUTPUT_VARIABLE / ECHO_ERROR_VARIABLE), so both platforms share this single
# implementation and neither needs a shell `tee` or a platform-specific equivalent.
#
# The phase output is echoed in the *normal* path on purpose. A run that prints nothing while it configures, builds,
# installs or tests is indistinguishable from a run that has died, and "wait, then read build.log" is not a build
# interface. Verbose output is additive on top of this: it adds the exact command, never the fact that the run is
# still working.
function(hyb_require_test_results test_report test_log)
    # Use the report produced by this invocation, not a count extracted from test output.
    if(NOT EXISTS "${test_report}")
        message(FATAL_ERROR "CTest did not produce ${test_report}")
    endif()
    file(READ "${test_report}" test_xml)
    string(REGEX MATCH "<testsuite[ \t\r\n][^>]*>" test_suite "${test_xml}")
    foreach(attribute IN ITEMS tests failures disabled skipped)
        if(NOT test_suite MATCHES "[ \t\r\n]${attribute}=\"([0-9]+)\"")
            message(FATAL_ERROR "Missing CTest result attribute '${attribute}' in ${test_report}")
        endif()
        set(result_${attribute} "${CMAKE_MATCH_1}")
    endforeach()
    math(EXPR passed_tests "${result_tests}-${result_failures}-${result_disabled}-${result_skipped}")
    math(EXPR executed_tests "${passed_tests}+${result_failures}")
    message(STATUS "EXECUTED_TEST_COUNT=${executed_tests}")
    message(STATUS "PASSED_TEST_COUNT=${passed_tests}")
    message(STATUS "SKIPPED_TEST_COUNT=${result_skipped}")
    message(STATUS "DISABLED_TEST_COUNT=${result_disabled}")
    if(passed_tests LESS 1 OR result_failures GREATER 0)
        message(FATAL_ERROR "CTest has no valid passing result or reports failures. See ${test_report} and ${test_log}.")
    endif()
endfunction()

function(hyb_run_phase phase_name phase_log)
    message(STATUS "phase: ${phase_name}")
    if(HYB_VERBOSE)
        message(STATUS "  command  : ${ARGN}")
    endif()
    execute_process(
        COMMAND ${ARGN}
        RESULT_VARIABLE hyb_phase_status
        OUTPUT_VARIABLE hyb_phase_stdout
        ERROR_VARIABLE hyb_phase_stderr
        ECHO_OUTPUT_VARIABLE
        ECHO_ERROR_VARIABLE)
    file(WRITE "${phase_log}" "${hyb_phase_stdout}")
    file(APPEND "${phase_log}" "${hyb_phase_stderr}")
    if(NOT hyb_phase_status EQUAL 0)
        message(STATUS "PHASE=${phase_name}")
        message(STATUS "PHASE_EXIT_STATUS=${hyb_phase_status}")
        message(STATUS "PHASE_LOG=${phase_log}")
    endif()
    set(HYB_PHASE_STATUS "${hyb_phase_status}" PARENT_SCOPE)
endfunction()

# Applies KEY=VALUE entries to this process's environment, which the phases then inherit.
#
# Setting the environment is how a phase gets its environment, rather than wrapping the command in `cmake -E env`.
# That is not a stylistic choice: a value may contain the list separator itself - a Windows PATH always does - and
# every route that puts such a value on an argument list (an element crossing a function boundary, a list being
# expanded, a separator being substituted to make iteration possible) eventually splits it, at which point a path
# fragment is handed to the process launcher as if it were the command. An environment variable never becomes an
# argument, so there is nothing left to split.
#
# The entries arrive as one quoted string, one per line, because that is the one carrier no separator can break;
# the split is done here by scanning, not by list expansion, for the same reason.
function(hyb_apply_env phase_env)
    if("${phase_env}" STREQUAL "")
        return()
    endif()
    set(_remaining "${phase_env}")
    while(NOT _remaining STREQUAL "")
        string(FIND "${_remaining}" "\n" _phase_env_newline)
        if(_phase_env_newline EQUAL -1)
            set(_entry "${_remaining}")
            set(_remaining "")
        else()
            string(SUBSTRING "${_remaining}" 0 ${_phase_env_newline} _entry)
            math(EXPR _phase_env_next "${_phase_env_newline} + 1")
            string(SUBSTRING "${_remaining}" ${_phase_env_next} -1 _remaining)
        endif()
        string(FIND "${_entry}" "=" _phase_env_separator)
        if(_phase_env_separator GREATER 0)
            string(SUBSTRING "${_entry}" 0 ${_phase_env_separator} _phase_env_name)
            math(EXPR _phase_env_value_start "${_phase_env_separator} + 1")
            string(SUBSTRING "${_entry}" ${_phase_env_value_start} -1 _phase_env_value)
            set(ENV{${_phase_env_name}} "${_phase_env_value}")
        endif()
    endwhile()
endfunction()

set(configure_cmd
    "${CMAKE_COMMAND}"
    -S "${HYREMOTE_SOURCE_DIR}"
    -B "${HYB_BUILD_DIR}"
    -G "${HYB_GENERATOR}"
    "-DCMAKE_BUILD_TYPE=${HYB_BUILD_TYPE}"
    "-DHYREMOTE_BUILD_TESTS=${HYB_TESTS_BUILD}"
    "-DHYREMOTE_BUILD_EXAMPLES=${HYB_EXAMPLES}"
    "-DHYREMOTE_BUILD_CPP_API=${HYB_CPP}"
    "-DHYREMOTE_BUILD_QML_API=${HYB_QML}"
    "-DHYREMOTE_WITH_GENERIC_PLUGIN=${HYB_GENERIC}"
    "-DHYREMOTE_WITH_QPA_PROXY=${HYB_QPA}"
    "-DHYREMOTE_WITH_TRANSPORT_SECURITY=${HYB_SECURITY}")
if(NOT HYB_QT_PREFIX STREQUAL "")
    list(APPEND configure_cmd "-DCMAKE_PREFIX_PATH=${HYB_QT_PREFIX}")
endif()
if(NOT HYB_TOOLCHAIN STREQUAL "")
    list(APPEND configure_cmd "-DCMAKE_TOOLCHAIN_FILE=${HYB_TOOLCHAIN}")
endif()
if(NOT HYB_C_COMPILER STREQUAL "")
    list(APPEND configure_cmd "-DCMAKE_C_COMPILER=${HYB_C_COMPILER}")
endif()
if(NOT HYB_CXX_COMPILER STREQUAL "")
    list(APPEND configure_cmd "-DCMAKE_CXX_COMPILER=${HYB_CXX_COMPILER}")
endif()
foreach(entry IN LISTS HYB_CMAKE_CACHE_ENTRIES)
    list(APPEND configure_cmd "-D${entry}")
endforeach()

set(env_text "")
foreach(entry IN LISTS HYB_ENV_ENTRIES)
    if(env_text STREQUAL "")
        set(env_text "${entry}")
    else()
        string(APPEND env_text "\n${entry}")
    endif()
endforeach()

set(configure_log "${HYB_BUILD_DIR}/configure.log")
hyb_apply_env("${env_text}")
hyb_run_phase(configure "${configure_log}" ${configure_cmd})
if(NOT HYB_PHASE_STATUS EQUAL 0)
    message(STATUS "CONFIGURE_EXIT_STATUS=${HYB_PHASE_STATUS}")
    message(STATUS "CONFIGURE_LOG=${configure_log}")
    message(FATAL_ERROR
        "Configure failed with exit status ${HYB_PHASE_STATUS}. The phase output is above and in ${configure_log}.")
endif()

set(build_cmd "${CMAKE_COMMAND}" --build "${HYB_BUILD_DIR}")
if(NOT HYB_JOBS STREQUAL "")
    list(APPEND build_cmd --parallel "${HYB_JOBS}")
else()
    list(APPEND build_cmd --parallel)
endif()
set(build_log "${HYB_BUILD_DIR}/build.log")
hyb_run_phase(build "${build_log}" ${build_cmd})
if(NOT HYB_PHASE_STATUS EQUAL 0)
    message(STATUS "BUILD_EXIT_STATUS=${HYB_PHASE_STATUS}")
    message(STATUS "BUILD_LOG=${build_log}")
    message(FATAL_ERROR
        "Build failed with exit status ${HYB_PHASE_STATUS}. The phase output is above and in ${build_log}.")
endif()

if(HYB_INSTALL)
    hyb_install_validate_destinations("${HYB_BUILD_DIR}")
    set(HYB_INSTALL_ROOT "${HYB_BUILD_DIR}/install")
    # A fresh same-volume staging tree supplies stale safety without deleting
    # the installed SDK before the real install and content checks succeed.
    string(RANDOM LENGTH 24 ALPHABET 0123456789abcdef transaction_id)
    set(transaction "${HYB_BUILD_DIR}/.hyremote-install-transaction-${transaction_id}")
    if(EXISTS "${transaction}" OR IS_SYMLINK "${transaction}")
        message(FATAL_ERROR "INSTALL_RECOVERY_REQUIRED: transaction location is occupied: ${transaction}")
    endif()
    set(stage "${transaction}/new")
    set(backup "${transaction}/old")
    file(MAKE_DIRECTORY "${stage}")
    set(install_cmd "${CMAKE_COMMAND}" --install "${HYB_BUILD_DIR}" --prefix "${stage}")
    set(install_log "${HYB_BUILD_DIR}/install.log")
    hyb_run_phase(install "${install_log}" ${install_cmd})
    if(NOT HYB_PHASE_STATUS EQUAL 0)
        message(FATAL_ERROR "Install failed (${HYB_PHASE_STATUS}); old installation untouched. Staged evidence at '${transaction}'. See ${install_log}.")
    endif()
    hyb_install_fingerprint("${stage}" "${install_identity}" new_record)
    hyb_install_validate("${stage}" "${HYB_BUILD_DIR}")
    file(WRITE "${stage}/.hyremote-install-owner" "${new_record}")

    # Re-check old identity and bytes immediately before changing either name.
    hyb_install_require_owned("${HYB_INSTALL_ROOT}" "${install_identity}")
    hyb_install_promote("${HYB_INSTALL_ROOT}" "${stage}" "${backup}" promotion)
    if(NOT promotion STREQUAL "0")
        message(FATAL_ERROR "INSTALL_RECOVERY_REQUIRED: ${promotion}. Installed name='${HYB_INSTALL_ROOT}', retained transaction='${transaction}' (old/new). Stop and inspect; no remaining tree was deleted.")
    endif()
    hyb_install_require_owned("${HYB_INSTALL_ROOT}" "${install_identity}")
    # CMake's build-tree inventory originally contains the staged prefix.
    # Restore its ordinary installed-path meaning only after promotion.
    file(COPY_FILE "${transaction}/install_manifest.final.txt" "${HYB_BUILD_DIR}/install_manifest.txt" RESULT inventory_result)
    if(NOT inventory_result STREQUAL "0")
        message(FATAL_ERROR "INSTALL_RECOVERY_REQUIRED: installed files promoted but CMake inventory not finalized; retained '${transaction}': ${inventory_result}")
    endif()

    if(EXISTS "${backup}" OR IS_SYMLINK "${backup}")
        hyb_install_require_owned("${backup}" "${install_identity}")
        file(REMOVE_RECURSE "${backup}")
        if(EXISTS "${backup}" OR IS_SYMLINK "${backup}")
            message(FATAL_ERROR "INSTALL_RECOVERY_REQUIRED: new SDK installed; old owned backup cleanup incomplete at '${backup}'")
        endif()
    endif()
    file(REMOVE "${transaction}/install_manifest.final.txt")
    file(REMOVE_RECURSE "${transaction}")
    if(EXISTS "${transaction}" OR IS_SYMLINK "${transaction}")
        message(FATAL_ERROR "INSTALL_RECOVERY_REQUIRED: successful promotion but retained transaction '${transaction}'")
    endif()
    message(STATUS "HYREMOTE_INSTALL_ROOT=${HYB_INSTALL_ROOT}")
    message(STATUS "HYREMOTE_INSTALL_MANIFEST=${HYB_INSTALL_ROOT}/HYREMOTE-MANIFEST.txt")
endif()

if(HYB_TESTS_RUN)
    include("${CMAKE_CURRENT_LIST_DIR}/HyRemoteRuntimePathFilter.cmake")
    set(test_env ${HYB_ENV_ENTRIES})
    if(WIN32)
        # The runtime library is named after its target's OUTPUT_NAME, and its prefix and suffix belong to the
        # toolchain: MinGW emits libHyRemoteRemoteAccess.dll where MSVC emits HyRemoteRemoteAccess.dll. Matching only
        # the toolchain-independent part, and only directories the build tree itself produced, keeps a test process
        # resolving the runtime under test. Looking for one spelling and taking the first hit did neither: under
        # MinGW it matched only copies installed by the deployment fixtures, and the directory the tests load from
        # never reached PATH, so every test loading the runtime exited with 0xc0000135.
        file(GLOB_RECURSE runtime_candidates LIST_DIRECTORIES FALSE
            "${HYB_BUILD_DIR}/*HyRemoteRemoteAccess.dll")
        # #800: discard installed/fixture Runtime copies before adding PATH dirs.
        # They can carry Qt DLLs but lack offscreen, causing 0xC0000409.
        hyb_filter_test_runtime_candidates(runtime_candidates "${HYB_BUILD_DIR}")
        set(test_path "$ENV{PATH}")
        if(NOT HYB_QT_PREFIX STREQUAL "")
            string(PREPEND test_path "${HYB_QT_PREFIX}/bin;")
        endif()
        foreach(runtime_candidate IN LISTS runtime_candidates)
            get_filename_component(runtime_dir "${runtime_candidate}" DIRECTORY)
            string(PREPEND test_path "${runtime_dir};")
        endforeach()
        # The whole PATH has to stay one list element so that it reaches the phase runner intact; the runner then
        # applies it to the environment rather than putting it on a command line. Unescaped, the list separator
        # split it and the first PATH fragment was executed as the command, which failed as "no such file or
        # directory" and made --run-tests unusable on Windows.
        string(REPLACE ";" "\\;" test_path "${test_path}")
        list(APPEND test_env "PATH=${test_path}")
    elseif(UNIX)
        # Same rule as the Windows branch: match the toolchain-independent part and keep every directory the build
        # tree produced, so the tests load the runtime under test rather than a deployed copy.
        file(GLOB_RECURSE runtime_candidates LIST_DIRECTORIES FALSE
            "${HYB_BUILD_DIR}/*HyRemoteRemoteAccess.so*")
        # Apply the same staged-copy exclusion on LD_LIBRARY_PATH as on PATH.
        hyb_filter_test_runtime_candidates(runtime_candidates "${HYB_BUILD_DIR}")
        set(test_ld "$ENV{LD_LIBRARY_PATH}")
        if(NOT HYB_QT_PREFIX STREQUAL "")
            string(PREPEND test_ld "${HYB_QT_PREFIX}/lib:")
        endif()
        foreach(runtime_candidate IN LISTS runtime_candidates)
            get_filename_component(runtime_dir "${runtime_candidate}" DIRECTORY)
            string(PREPEND test_ld "${runtime_dir}:")
        endforeach()
        list(APPEND test_env "LD_LIBRARY_PATH=${test_ld}")
    endif()

    # --run-tests must fail closed on a suite that discovers nothing. "No tests were found!!!" followed by exit 0 and
    # "HyRemote build succeeded" is a false green: it lets a lane claim integration while executing none of it, which
    # is how the release-readiness gates could stay unexecuted for as long as they did. This asks CTest itself what it
    # discovered (-N registers the tests without running them), so it keys off real test registration rather than
    # workflow text.
    execute_process(
        COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${HYB_BUILD_DIR}" -N
        RESULT_VARIABLE discover_status
        OUTPUT_VARIABLE discover_output
        ERROR_VARIABLE discover_error)
    set(HYB_DISCOVERED_TEST_COUNT 0)
    if(discover_output MATCHES "Total Tests: ([0-9]+)")
        set(HYB_DISCOVERED_TEST_COUNT "${CMAKE_MATCH_1}")
    endif()
    message(STATUS "DISCOVERED_TEST_COUNT=${HYB_DISCOVERED_TEST_COUNT}")
    if(HYB_DISCOVERED_TEST_COUNT EQUAL 0)
        message(FATAL_ERROR
            "--run-tests was requested but CTest discovers no test (ctest -N reported 0, status ${discover_status}). "
            "Configure with tests enabled, or drop --run-tests: a run that executes nothing must not report success.")
    endif()

    # Native positive selection never changes the suite's registration count. Use CTest
    # itself to determine how many cases survive both -R and -E; a regex selecting zero
    # must fail *before* reporting a successful test phase or claiming full acceptance.
    if(NOT HYB_TESTS_FILTER STREQUAL "" OR NOT HYB_TESTS_EXCLUDE STREQUAL "")
        set(selected_discover_cmd "${CMAKE_CTEST_COMMAND}" --test-dir "${HYB_BUILD_DIR}" -N)
        if(NOT HYB_TESTS_FILTER STREQUAL "")
            list(APPEND selected_discover_cmd -R "${HYB_TESTS_FILTER}")
        endif()
        if(NOT HYB_TESTS_EXCLUDE STREQUAL "")
            list(APPEND selected_discover_cmd -E "${HYB_TESTS_EXCLUDE}")
        endif()
        execute_process(COMMAND ${selected_discover_cmd}
            RESULT_VARIABLE selected_status
            OUTPUT_VARIABLE selected_output
            ERROR_VARIABLE selected_error)
        set(HYB_SELECTED_TEST_COUNT 0)
        if(selected_output MATCHES "Total Tests: ([0-9]+)")
            set(HYB_SELECTED_TEST_COUNT "${CMAKE_MATCH_1}")
        endif()
        message(STATUS "SELECTED_TEST_COUNT=${HYB_SELECTED_TEST_COUNT}")
        if(NOT selected_status EQUAL 0 OR HYB_SELECTED_TEST_COUNT EQUAL 0)
            message(FATAL_ERROR
                "CTest selected zero tests or failed discovery (status ${selected_status}); "
                "filter='${HYB_TESTS_FILTER}', exclude='${HYB_TESTS_EXCLUDE}'. "
                "Use a matching positive regex; no empty test run may report PASS.")
        endif()
    endif()

    set(test_report "${HYB_BUILD_DIR}/test-results.xml")
    file(REMOVE "${test_report}")
    set(ctest_cmd "${CMAKE_CTEST_COMMAND}" --test-dir "${HYB_BUILD_DIR}" --output-on-failure
        --no-tests=error --output-junit "${test_report}")
    if(NOT HYB_TESTS_FILTER STREQUAL "")
        list(APPEND ctest_cmd -R "${HYB_TESTS_FILTER}")
    endif()
    if(NOT HYB_TESTS_PARALLEL STREQUAL "")
        list(APPEND ctest_cmd --parallel "${HYB_TESTS_PARALLEL}")
    elseif(NOT HYB_JOBS STREQUAL "")
        list(APPEND ctest_cmd --parallel "${HYB_JOBS}")
    endif()
    if(NOT HYB_TESTS_EXCLUDE STREQUAL "")
        list(APPEND ctest_cmd -E "${HYB_TESTS_EXCLUDE}")
    endif()

    if(HYB_TESTS_XVFB AND UNIX AND NOT APPLE)
        find_program(XVFB_RUN xvfb-run)
        if(NOT XVFB_RUN)
            message(FATAL_ERROR "tests.xvfb=true but xvfb-run was not found")
        endif()
        set(run_test_cmd "${XVFB_RUN}" -a ${ctest_cmd})
    else()
        set(run_test_cmd ${ctest_cmd})
    endif()

    set(test_log "${HYB_BUILD_DIR}/test.log")
    # The same one-line-per-entry form the other phases use, built here so the PATH/LD_LIBRARY_PATH entries this
    # phase adds travel the same way.
    set(test_env_text "")
    foreach(entry IN LISTS test_env)
        if(test_env_text STREQUAL "")
            set(test_env_text "${entry}")
        else()
            string(APPEND test_env_text "\n${entry}")
        endif()
    endforeach()
    hyb_apply_env("${test_env_text}")
    hyb_run_phase(test "${test_log}" ${run_test_cmd})
    if(NOT HYB_PHASE_STATUS EQUAL 0)
        # The status is the ctest process exit status, not a count of failures - ctest exits 8 whenever one or more
        # tests fail, and reporting it as "Tests failed (8)" read like eight failures and hid the actual names. The
        # run's own output has already been printed by the phase runner and is also in the log, so the failing test
        # names are where the reader is already looking instead of one file away.
        message(STATUS "TEST_EXIT_STATUS=${HYB_PHASE_STATUS}")
        message(STATUS "TEST_LOG=${test_log}")
        message(FATAL_ERROR
            "CTest exited with status ${HYB_PHASE_STATUS}. The phase output is above and in ${test_log}. "
            "That status is the ctest process exit code, not a failure count: ctest exits 8 when one or more tests "
            "failed, and the failing test names and their output are printed above.")
    endif()

    hyb_require_test_results("${test_report}" "${test_log}")
endif()

message(STATUS "HyRemote build succeeded")
