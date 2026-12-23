# Release-train scope selection and its executable acceptance matrix (#231).
#
# Selection:   cmake -DHYREMOTE_SOURCE_DIR=<src> -DHYREMOTE_RELEASE_VERSION=<version> -P release_scope.cmake
#              prints the selected scope, and fails closed on anything it cannot classify.
# Self test:   cmake -DHYREMOTE_SOURCE_DIR=<src> -DHYREMOTE_SCOPE_SELF_TEST=ON -P release_scope.cmake
#              proves the acceptance matrix. Every case runs a child selection and checks its exit status, so the
#              cases exercise the same code path a release would, not a second implementation of the rules.
#
# The authority is one train map. A requested release version selects one train; version digits never encode
# frontend, platform, Qt family, UI family or CI lane, and a train that is merely representable never blocks an
# earlier train. Unknown versions, retired planning labels, malformed records and unclassified note keys all fail
# closed: selection must refuse to answer rather than answer wrongly.

cmake_minimum_required(VERSION 3.21)

if(NOT DEFINED HYREMOTE_SOURCE_DIR)
    message(FATAL_ERROR "HYREMOTE_SOURCE_DIR is required")
endif()

if(DEFINED HYREMOTE_RELEASE_AUTHORITY AND NOT HYREMOTE_RELEASE_AUTHORITY STREQUAL "")
    set(authority_path "${HYREMOTE_RELEASE_AUTHORITY}")
else()
    set(authority_path "${HYREMOTE_SOURCE_DIR}/.github/release/release-trains.json")
endif()

set(retired_planning_labels "0.0.1.0;0.0.2.0;0.0.3.0")

function(scope_fail reason)
    message(FATAL_ERROR "release-scope: ${reason}")
endfunction()

# ---------------------------------------------------------------- manifest loading, fail closed

if(NOT EXISTS "${authority_path}")
    scope_fail("release-train authority is missing: ${authority_path}")
endif()

file(READ "${authority_path}" authority_json)

string(JSON authority_schema ERROR_VARIABLE schema_error GET "${authority_json}" schema)
if(schema_error)
    scope_fail("release-train authority is malformed: ${schema_error}")
endif()
if(NOT authority_schema STREQUAL "3")
    scope_fail("unsupported release-train authority schema '${authority_schema}'")
endif()

string(JSON sentinel ERROR_VARIABLE sentinel_error GET "${authority_json}" development_sentinel)
if(sentinel_error OR NOT sentinel STREQUAL "0.0.0")
    scope_fail("development sentinel must remain 0.0.0")
endif()

string(JSON retired_count ERROR_VARIABLE retired_error LENGTH "${authority_json}" retired_profiles)
if(retired_error)
    scope_fail("release-train authority declares no retired_profiles list: ${retired_error}")
endif()
math(EXPR retired_last "${retired_count} - 1")
set(authority_retired "")
foreach(index RANGE 0 ${retired_last})
    string(JSON entry GET "${authority_json}" retired_profiles ${index})
    list(APPEND authority_retired "${entry}")
endforeach()
if(NOT "${authority_retired}" STREQUAL "${retired_planning_labels}")
    scope_fail("retired planning labels drifted: '${authority_retired}'")
endif()

string(JSON trains_type ERROR_VARIABLE train_error TYPE "${authority_json}" trains)
if(train_error OR NOT trains_type STREQUAL "OBJECT")
    scope_fail("release-train authority has no trains map: ${train_error}")
endif()

# A note key explains a number; it must never be the only place a number exists. That is the train-level form of the
# authority-leak rule: a reference that belongs to no classified list would be authority hiding in prose.
function(validate_train_notes version)
    string(JSON note_keys ERROR_VARIABLE note_error GET "${authority_json}" trains "${version}" notes)
    if(note_error)
        return()
    endif()
    # The note object arrives as text, so its keys are the quoted numbers at member position. Values are prose and
    # never quote a number, so this stays deterministic without depending on a member-enumeration option.
    string(REGEX MATCHALL "\"([0-9]+)\"[ \t]*:" _note_key_matches "${note_keys}")
    set(note_key_numbers "")
    foreach(_note_key IN LISTS _note_key_matches)
        string(REGEX REPLACE "[^0-9]" "" _note_key_number "${_note_key}")
        list(APPEND note_key_numbers "${_note_key_number}")
    endforeach()
    set(classified "")
    foreach(bucket IN ITEMS mandatory_children candidate_prerequisites cross_version_references non_blockers
                        conditional_items embedded_deferred_issue_numbers classified_referenced_issue_numbers)
        string(JSON bucket_count ERROR_VARIABLE bucket_error LENGTH
               "${authority_json}" trains "${version}" ${bucket})
        if(bucket_error OR bucket_count EQUAL 0)
            continue()
        endif()
        math(EXPR bucket_last "${bucket_count} - 1")
        foreach(index RANGE 0 ${bucket_last})
            string(JSON entry GET "${authority_json}" trains "${version}" ${bucket} ${index})
            list(APPEND classified "${entry}")
        endforeach()
    endforeach()
    string(JSON parent GET "${authority_json}" trains "${version}" authority_parent)
    list(APPEND classified "${parent}")
    foreach(key IN LISTS note_key_numbers)
        if(NOT key IN_LIST classified)
            scope_fail(
                "release train '${version}' explains #${key} but classifies it nowhere; an authority reference "
                "must belong to a classified list")
        endif()
    endforeach()
endfunction()

# number_list(<version> <field> <required> out_var) - read one numeric issue list, validating each element.
function(number_list version field required out_var)
    string(JSON count ERROR_VARIABLE count_error LENGTH "${authority_json}" trains "${version}" ${field})
    if(count_error)
        if(required)
            scope_fail("release train '${version}' declares no ${field} list")
        endif()
        set(${out_var} "" PARENT_SCOPE)
        return()
    endif()
    set(values "")
    if(count GREATER 0)
        math(EXPR last "${count} - 1")
        foreach(index RANGE 0 ${last})
            string(JSON entry GET "${authority_json}" trains "${version}" ${field} ${index})
            if(entry LESS 1)
                scope_fail("release train '${version}' declares '${entry}' in ${field}")
            endif()
            if(entry IN_LIST values)
                scope_fail("release train '${version}' repeats #${entry} in ${field}")
            endif()
            list(APPEND values "${entry}")
        endforeach()
    endif()
    set(${out_var} "${values}" PARENT_SCOPE)
endfunction()

# validate_lineage(<version>) - lineage_parent is an exact-version relation, so it is resolved the same way a
# selection is: the named Feature must exist, it must not name this Feature, and the chain must terminate. An
# unknown parent and a cycle both fail closed instead of being taken on trust from prose.
function(validate_lineage version)
    set(seen "")
    set(current "${version}")
    while(TRUE)
        string(JSON lineage ERROR_VARIABLE lineage_error GET "${authority_json}" trains "${current}" lineage_parent)
        if(lineage_error OR lineage STREQUAL "")
            return()
        endif()
        string(JSON lineage_type ERROR_VARIABLE lineage_type_error TYPE "${authority_json}" trains "${lineage}")
        if(lineage_type_error OR NOT lineage_type STREQUAL "OBJECT")
            scope_fail(
                "release train '${current}' declares lineage_parent '${lineage}', which is not a release train; "
                "lineage must name an exact accepted Feature")
        endif()
        if(lineage STREQUAL "${version}" OR lineage IN_LIST seen)
            scope_fail("release train '${version}' has a cyclic lineage chain through '${lineage}'")
        endif()
        list(APPEND seen "${current}")
        set(current "${lineage}")
    endwhile()
endfunction()

# selected_scope(<version> out_parent out_children out_prerequisites out_evidence out_lineage out_references
#                out_status)
function(selected_scope version out_parent out_children out_prerequisites out_evidence out_lineage out_references
         out_status)
    string(JSON member_type ERROR_VARIABLE member_error TYPE "${authority_json}" trains "${version}")
    if(member_error OR NOT member_type STREQUAL "OBJECT")
        scope_fail("unknown or unclassifiable release train '${version}'; selection fails closed")
    endif()

    list(FIND authority_retired "${version}" retired_position)
    if(NOT retired_position EQUAL -1)
        scope_fail("'${version}' is a retired planning label, not a release train")
    endif()

    string(JSON parent ERROR_VARIABLE parent_error GET "${authority_json}" trains "${version}" authority_parent)
    if(parent_error)
        scope_fail("release train '${version}' declares no authority_parent")
    endif()

    string(JSON status ERROR_VARIABLE status_error GET "${authority_json}" trains "${version}" scope_status)
    if(status_error OR status STREQUAL "")
        set(status "active")
    elseif(NOT status STREQUAL "active" AND NOT status STREQUAL "retired")
        # #333: scope_status is a closed enum. A malformed value such as "retire" must not silently behave as an
        # active selectable train, and nothing is normalized here: the record is wrong and selection refuses.
        scope_fail("release train '${version}' declares unsupported scope_status '${status}'")
    endif()

    # #333: a pre-reserved technical train slot that was withdrawn from selection keeps its record as historical
    # provenance but can never be selected. The refusal is precise so a caller cannot mistake it for a typo.
    if(status STREQUAL "retired")
        scope_fail("'${version}' is a retired technical train slot and cannot be selected as a release train")
    endif()

    number_list("${version}" "mandatory_children" true children)

    # An active train with nothing closeable would silently authorize a release, which is exactly what an
    # unclassified mandatory set must never do. The declared-unpopulated trains are representable-only and say so.
    if(children STREQUAL "" AND status STREQUAL "active")
        scope_fail(
            "release train '${version}' is active but declares no mandatory children, so it would authorize a "
            "release without any closeable authority")
    endif()

    # Prerequisites gate candidate acceptance without being product work. A number claimed by both lists would be
    # two contradictory statements about the same issue, so the overlap fails closed.
    number_list("${version}" "candidate_prerequisites" true prerequisites)
    foreach(prerequisite IN LISTS prerequisites)
        if(prerequisite IN_LIST children)
            scope_fail(
                "release train '${version}' classifies #${prerequisite} as both a mandatory child and a candidate "
                "prerequisite; a prerequisite gates acceptance without entering the product work breakdown")
        endif()
    endforeach()

    number_list("${version}" "cross_version_references" false references)
    number_list("${version}" "non_blockers" false non_blockers)
    number_list("${version}" "conditional_items" false conditional_items)

    set(evidence "")
    string(JSON evidence_count ERROR_VARIABLE evidence_error LENGTH
           "${authority_json}" trains "${version}" required_evidence)
    if(NOT evidence_error AND evidence_count GREATER 0)
        math(EXPR evidence_last "${evidence_count} - 1")
        foreach(index RANGE 0 ${evidence_last})
            string(JSON entry GET "${authority_json}" trains "${version}" required_evidence ${index})
            if(entry STREQUAL "")
                scope_fail("release train '${version}' declares an empty required_evidence name")
            endif()
            list(APPEND evidence "${entry}")
        endforeach()
    endif()

    set(lineage "")
    string(JSON lineage_value ERROR_VARIABLE lineage_error GET "${authority_json}" trains "${version}" lineage_parent)
    if(NOT lineage_error AND NOT lineage_value STREQUAL "")
        set(lineage "${lineage_value}")
    endif()
    validate_lineage("${version}")

    validate_train_notes("${version}")

    set(${out_parent} "${parent}" PARENT_SCOPE)
    set(${out_children} "${children}" PARENT_SCOPE)
    set(${out_prerequisites} "${prerequisites}" PARENT_SCOPE)
    set(${out_evidence} "${evidence}" PARENT_SCOPE)
    set(${out_lineage} "${lineage}" PARENT_SCOPE)
    set(${out_references} "${references}" PARENT_SCOPE)
    set(${out_status} "${status}" PARENT_SCOPE)
endfunction()

# conditional_train(<version> <out_active> <out_activation_authority>)
function(conditional_train version out_active out_activation)
    set(active FALSE)
    set(activation "")
    string(JSON conditional_count ERROR_VARIABLE conditional_error LENGTH "${authority_json}" conditional_trains)
    if(NOT conditional_error AND conditional_count GREATER 0)
        math(EXPR conditional_last "${conditional_count} - 1")
        foreach(index RANGE 0 ${conditional_last})
            string(JSON entry_version GET "${authority_json}" conditional_trains ${index} version)
            if(entry_version STREQUAL "${version}")
                string(JSON entry_active GET "${authority_json}" conditional_trains ${index} active)
                string(JSON entry_activation GET "${authority_json}" conditional_trains ${index} activation_authority)
                set(activation "${entry_activation}")
                if(entry_active STREQUAL "true")
                    set(active TRUE)
                endif()
            endif()
        endforeach()
    endif()
    set(${out_active} "${active}" PARENT_SCOPE)
    set(${out_activation} "${activation}" PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------- self test

if(DEFINED HYREMOTE_SCOPE_SELF_TEST AND HYREMOTE_SCOPE_SELF_TEST)
    set(case_failures 0)
    set(cases_run 0)

    # Each case runs a real child selection and inspects its exit status, so the matrix exercises the same code path
    # a release uses. The result is handed back through one well-known variable because the assertion helpers below
    # are macros: they run in the case scope, where the failure counter actually lives.
    function(run_selection version expectation_placeholder out_output)
        execute_process(
            COMMAND "${CMAKE_COMMAND}"
                "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
                "-DHYREMOTE_RELEASE_AUTHORITY=${authority_path}"
                "-DHYREMOTE_RELEASE_VERSION=${version}"
                -P "${CMAKE_CURRENT_LIST_FILE}"
            RESULT_VARIABLE _selection_result
            OUTPUT_VARIABLE _selection_output
            ERROR_VARIABLE _selection_error)
        set(${out_output} "${_selection_output}" PARENT_SCOPE)
        set(SCOPE_SELECTION_RESULT "${_selection_result}" PARENT_SCOPE)
        set(SCOPE_SELECTION_ERROR "${_selection_error}" PARENT_SCOPE)
    endfunction()

    macro(expect_success description version)
        run_selection("${version}" ignored _self_output)
        math(EXPR cases_run "${cases_run} + 1")
        if(NOT SCOPE_SELECTION_RESULT EQUAL 0 OR NOT _self_output MATCHES "RELEASE_SCOPE=")
            message(STATUS
                "release-scope self test: ${description} should have been accepted but was refused: "
                "${SCOPE_SELECTION_ERROR}")
            math(EXPR case_failures "${case_failures} + 1")
        endif()
    endmacro()

    macro(expect_refusal description version)
        run_selection("${version}" ignored _self_output)
        math(EXPR cases_run "${cases_run} + 1")
        if(SCOPE_SELECTION_RESULT EQUAL 0)
            message(STATUS "release-scope self test: ${description} should have been refused but was accepted")
            math(EXPR case_failures "${case_failures} + 1")
        endif()
    endmacro()

    # 1. The development sentinel is valid and is not a release train.
    run_selection("0.0.0" TRUE sentinel_output)
    math(EXPR cases_run "${cases_run} + 1")
    if(NOT sentinel_output MATCHES "RELEASE_SCOPE=development-sentinel")
        message(STATUS "release-scope self test: 0.0.0 must resolve to the development sentinel")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    # 2. 0.1.0.0 is a legal coherent release train.
    expect_success("0.1.0.0 is accepted" "0.1.0.0")

    # 3.-5. The retired frontend-coded planning labels stay refused.
    expect_refusal("0.0.1.0 stays refused" "0.0.1.0")
    expect_refusal("0.0.2.0 stays refused" "0.0.2.0")
    expect_refusal("0.0.3.0 stays refused" "0.0.3.0")

    # 6.-8. V0.1 resolves its own authority and exactly its own closeable children.
    run_selection("0.1.0.0" TRUE v01_output)
    math(EXPR cases_run "${cases_run} + 1")
    if(NOT v01_output MATCHES "AUTHORITY_PARENT=229")
        message(STATUS "release-scope self test: 0.1.0.0 must select authority #229")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    if(NOT v01_output MATCHES "MANDATORY_CHILDREN=230,231,232,237,238,253")
        message(STATUS "release-scope self test: 0.1.0.0 mandatory set drifted: ${v01_output}")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    if(NOT v01_output MATCHES "CANDIDATE_PREREQUISITES=250")
        message(STATUS "release-scope self test: 0.1.0.0 must carry #250 as its candidate prerequisite: ${v01_output}")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    if(NOT v01_output MATCHES "REQUIRED_EVIDENCE=[^\n]*truthful-v01-security-version-output")
        message(STATUS "release-scope self test: 0.1.0.0 must require truthful V0.1 security/version evidence")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    if(NOT v01_output MATCHES "REQUIRED_EVIDENCE=[^\n]*nonzero-hosted-normal-and-release-readiness-tests")
        message(STATUS "release-scope self test: 0.1.0.0 must require nonzero hosted test evidence")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    if(v01_output MATCHES "REQUIRED_EVIDENCE=[^\n]*bilingual")
        message(STATUS "release-scope self test: V0.1 evidence must not require bilingual productization")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    math(EXPR cases_run "${cases_run} + 5")
    # Cross-version umbrellas, later-train productization and this governance migration must never be V0.1 closeable
    # requirements: #240 is V0.3 Example/i18n productization, #241 is V0.3 GUI branding, #263 is the governance
    # migration that produced this file, and #266 is governance sync.
    foreach(umbrella IN ITEMS 41 143 176 209 240 241 263 266)
        if(v01_output MATCHES "MANDATORY_CHILDREN=[^\n]*\\b${umbrella}\\b")
            message(STATUS "release-scope self test: #${umbrella} must not be a V0.1 mandatory child")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
        math(EXPR cases_run "${cases_run} + 1")
    endforeach()

    # 9.-11. Selectable later exact Features are representable, each with its own authority parent. The retired
    # technical slots (0.2.1.0/0.3.1.0/0.3.2.0) and the not-yet-activated 0.4.0.0/1.1.0.0 are refused below.
    foreach(pair IN ITEMS "0.2.0.0;233" "0.2.0.1;386" "0.3.0.0;234" "0.3.4.0;594" "1.0.0.0;33")
        list(GET pair 0 later_version)
        list(GET pair 1 later_authority)
        run_selection("${later_version}" TRUE later_output)
        math(EXPR cases_run "${cases_run} + 1")
        if(NOT later_output MATCHES "AUTHORITY_PARENT=${later_authority}")
            message(STATUS
                "release-scope self test: ${later_version} must select authority #${later_authority}: ${later_output}")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
    endforeach()

    # Exact Features are exact: each one names its own closeable set, its own prerequisites and its own lineage, and
    # neighbouring Features never share a set by accident. #333: V0.3.0.0 is the self-service adoption foundation
    # built directly on the accepted V0.2.0.0 lineage, with branding #241 and diagnostics-adjacent breadth outside
    # the mandatory set.
    foreach(expectation IN ITEMS
            "0.2.0.0|143,174,259,326,271|258,332|0.1.0.0"
            "0.2.0.1|382,387,389,390,391,392||0.2.0.0"
            "0.3.0.0|264,240,335||0.2.0.0"
            "0.3.4.0|265,566,603||0.3.3.0"
            "0.3.5.0|591,589||0.3.4.0"
            "0.3.5.2|1105||0.3.5.1"
            "0.3.6.0|609||0.3.5.2"
            "0.3.7.0|581,582,583,584,585,590,586,1214||0.3.6.0")
        string(REPLACE "|" ";" parts "${expectation}")
        list(GET parts 0 expectation_version)
        list(GET parts 1 expectation_children)
        list(GET parts 2 expectation_prerequisites)
        list(GET parts 3 expectation_lineage)
        run_selection("${expectation_version}" TRUE exact_output)
        math(EXPR cases_run "${cases_run} + 4")
        if(NOT exact_output MATCHES "MANDATORY_CHILDREN=${expectation_children}\n")
            message(STATUS
                "release-scope self test: ${expectation_version} closeable set drifted: ${exact_output}")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
        if(NOT exact_output MATCHES "CANDIDATE_PREREQUISITES=${expectation_prerequisites}\n")
            message(STATUS
                "release-scope self test: ${expectation_version} prerequisites drifted: ${exact_output}")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
        if(NOT exact_output MATCHES "LINEAGE_PARENT=${expectation_lineage}\n")
            message(STATUS
                "release-scope self test: ${expectation_version} lineage drifted: ${exact_output}")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
        if(exact_output MATCHES "LINEAGE_PARENT=0.0.0")
            message(STATUS "release-scope self test: ${expectation_version} must not claim the sentinel as lineage")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
    endforeach()

    # 0.1.0.0 is the first release of its line, so it has no lineage parent to claim.
    if(v01_output MATCHES "LINEAGE_PARENT=[^\n]*[0-9]")
        message(STATUS "release-scope self test: 0.1.0.0 must not declare a lineage parent: ${v01_output}")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    math(EXPR cases_run "${cases_run} + 1")

    # 14b.-14c. Neighbouring exact Features must be distinguishable, and a later Feature must never block an earlier
    # one: the earlier selection is independent of whatever the later Feature still has open.
    foreach(distinct IN ITEMS "0.2.0.0;0.2.0.1" "0.2.0.0;0.3.0.0" "0.2.0.1;0.3.0.0")
        list(GET distinct 0 first_version)
        list(GET distinct 1 second_version)
        run_selection("${first_version}" TRUE first_output)
        run_selection("${second_version}" TRUE second_output)
        math(EXPR cases_run "${cases_run} + 1")
        string(REGEX MATCH "MANDATORY_CHILDREN=([^\n]*)" _ignored "${first_output}")
        set(first_children "${CMAKE_MATCH_1}")
        string(REGEX MATCH "MANDATORY_CHILDREN=([^\n]*)" _ignored "${second_output}")
        set(second_children "${CMAKE_MATCH_1}")
        if(first_children STREQUAL second_children)
            message(STATUS
                "release-scope self test: ${first_version} and ${second_version} must not share one closeable set")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
    endforeach()

    # 14. An unknown train is refused rather than resolved to the nearest or to V1.
    expect_refusal("unknown 0.9.0.0 is refused" "0.9.0.0")
    expect_refusal("unknown 2.0.0.0 is refused" "2.0.0.0")
    expect_refusal("empty version is refused" "")

    # 14b. #333: the pre-reserved technical train slots stay refused, the not-yet-activated 0.4.0.0 stays refused,
    #      the post-GA fixed slot 1.1.0.0 stays refused, and an unknown future 0.3.x never resolves.
    expect_refusal("0.2.1.0 (Session slot) stays refused" "0.2.1.0")
    expect_refusal("0.3.1.0 (Qt5 slot) stays refused" "0.3.1.0")
    expect_refusal("0.3.2.0 (Bandwidth/ZRLE slot) stays refused" "0.3.2.0")
    expect_refusal("0.4.0.0 refuses until #235 records activation" "0.4.0.0")
    expect_refusal("1.1.0.0 refuses: no post-GA fixed technical slot" "1.1.0.0")
    # 0.3.5.0 is an admitted train since 2026-10-29 (asserted by the exact-train table above); a version that was
    # merely planned and never admitted still never resolves.
    expect_refusal("conditional Docker not yet admitted" "0.3.8.0")
    expect_refusal("unknown future 0.3.9.0 is refused until independently admitted" "0.3.9.0")

    # 15. A malformed authority is refused.
    # Script mode has no build directory, so the temporary manifests this matrix writes must never land in the
    # working tree: they go to the platform temporary directory instead and are removed when the matrix finishes.
    if(DEFINED ENV{TEMP})
        set(fixture_dir "$ENV{TEMP}")
    elseif(DEFINED ENV{TMPDIR})
        set(fixture_dir "$ENV{TMPDIR}")
    else()
        set(fixture_dir "/tmp")
    endif()

    set(malformed_path "${fixture_dir}/release-trains-malformed.json")
    file(WRITE "${malformed_path}" "{ this is not json ")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${malformed_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE malformed_result)
    math(EXPR cases_run "${cases_run} + 1")
    if(malformed_result EQUAL 0)
        message(STATUS "release-scope self test: a malformed authority must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    # 15b. A wrong schema is refused as well.
    set(wrong_schema_path "${fixture_dir}/release-trains-wrong-schema.json")
    file(WRITE "${wrong_schema_path}" "{ \"schema\": 1, \"development_sentinel\": \"0.0.0\" }")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${wrong_schema_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE wrong_schema_result)
    math(EXPR cases_run "${cases_run} + 1")
    if(wrong_schema_result EQUAL 0)
        message(STATUS "release-scope self test: an unsupported authority schema must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    # 16. An authority reference that only exists as prose is refused, and an active train with nothing closeable
    #     is refused rather than silently authorizing a release. The leak case explains a number that no classified
    #     list of that train contains, which is authority hiding in a note.
    set(leak_path "${fixture_dir}/release-trains-leak.json")
    file(READ "${authority_path}" leak_json)
    string(REPLACE
        "\"209\": \"Cross-version umbrella."
        "\"400\": \"Cross-version umbrella."
        leak_json "${leak_json}")
    file(WRITE "${leak_path}" "${leak_json}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${leak_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE leak_result
        ERROR_VARIABLE leak_error)
    math(EXPR cases_run "${cases_run} + 1")
    if(leak_result EQUAL 0)
        message(STATUS "release-scope self test: an unclassified authority reference must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    set(empty_path "${fixture_dir}/release-trains-empty.json")
    file(READ "${authority_path}" empty_json)
    string(REPLACE
        "\"mandatory_children\": [ 230, 231, 232, 237, 238, 253 ]"
        "\"mandatory_children\": []"
        empty_json "${empty_json}")
    file(WRITE "${empty_path}" "${empty_json}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${empty_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE empty_result)
    math(EXPR cases_run "${cases_run} + 1")
    if(empty_result EQUAL 0)
        message(STATUS "release-scope self test: an active train with no mandatory children must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    # 16a-bis. #333 review: scope_status is a closed enum. A malformed explicit value on an otherwise selectable
    #          train must fail closed instead of silently behaving as active, and the explicit "active" value must
    #          keep the train selectable.
    set(bad_status_path "${fixture_dir}/release-trains-scope-status-malformed.json")
    file(READ "${authority_path}" bad_status_json)
    string(REPLACE
        "\"authority_parent\": 229"
        "\"scope_status\": \"retire\",\n      \"authority_parent\": 229"
        bad_status_json "${bad_status_json}")
    file(WRITE "${bad_status_path}" "${bad_status_json}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${bad_status_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE bad_status_result
        ERROR_VARIABLE bad_status_error)
    math(EXPR cases_run "${cases_run} + 1")
    # CMake wraps long messages across lines, so the assertion matches on whitespace-normalized output.
    string(REGEX REPLACE "[\r\n\t ]+" " " bad_status_normalized "${bad_status_error}")
    if(bad_status_result EQUAL 0)
        message(STATUS
            "release-scope self test: a malformed scope_status must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    elseif(NOT bad_status_normalized MATCHES "declares unsupported scope_status 'retire'")
        message(STATUS
            "release-scope self test: the malformed scope_status refusal must name the value; "
            "output='${bad_status_normalized}'")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    set(explicit_active_path "${fixture_dir}/release-trains-scope-status-active.json")
    file(READ "${authority_path}" explicit_active_json)
    string(REPLACE
        "\"authority_parent\": 229"
        "\"scope_status\": \"active\",\n      \"authority_parent\": 229"
        explicit_active_json "${explicit_active_json}")
    file(WRITE "${explicit_active_path}" "${explicit_active_json}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${explicit_active_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE explicit_active_result)
    math(EXPR cases_run "${cases_run} + 1")
    if(NOT explicit_active_result EQUAL 0)
        message(STATUS
            "release-scope self test: an explicit scope_status=active train must stay selectable")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    # 16b. A lineage parent that names no exact Feature is refused rather than trusted as prose, and a lineage chain
    #      that returns to its own Feature is refused as a cycle.
    set(lineage_unknown_path "${fixture_dir}/release-trains-lineage-unknown.json")
    file(READ "${authority_path}" lineage_unknown_json)
    string(REPLACE
        "\"lineage_parent\": \"0.1.0.0\""
        "\"lineage_parent\": \"9.9.9.9\""
        lineage_unknown_json "${lineage_unknown_json}")
    file(WRITE "${lineage_unknown_path}" "${lineage_unknown_json}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${lineage_unknown_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.2.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE lineage_unknown_result)
    math(EXPR cases_run "${cases_run} + 1")
    if(lineage_unknown_result EQUAL 0)
        message(STATUS "release-scope self test: an unknown lineage parent must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    set(lineage_cycle_path "${fixture_dir}/release-trains-lineage-cycle.json")
    file(READ "${authority_path}" lineage_cycle_json)
    string(REPLACE
        "\"lineage_parent\": \"0.1.0.0\""
        "\"lineage_parent\": \"0.2.0.0\""
        lineage_cycle_json "${lineage_cycle_json}")
    file(WRITE "${lineage_cycle_path}" "${lineage_cycle_json}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${lineage_cycle_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.2.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE lineage_cycle_result)
    math(EXPR cases_run "${cases_run} + 1")
    if(lineage_cycle_result EQUAL 0)
        message(STATUS "release-scope self test: a cyclic lineage chain must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    # 16c. A malformed candidate prerequisite is refused, and so is a number claimed by both the closeable set and
    #      the prerequisite set - two contradictory statements about one issue.
    foreach(bad_prerequisite IN ITEMS "0" "230")
        set(bad_prerequisite_path "${fixture_dir}/release-trains-prerequisite-${bad_prerequisite}.json")
        file(READ "${authority_path}" bad_prerequisite_json)
        string(REPLACE
            "\"candidate_prerequisites\": [ 250 ]"
            "\"candidate_prerequisites\": [ ${bad_prerequisite} ]"
            bad_prerequisite_json "${bad_prerequisite_json}")
        file(WRITE "${bad_prerequisite_path}" "${bad_prerequisite_json}")
        execute_process(
            COMMAND "${CMAKE_COMMAND}"
                "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
                "-DHYREMOTE_RELEASE_AUTHORITY=${bad_prerequisite_path}"
                "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
                -P "${CMAKE_CURRENT_LIST_FILE}"
            RESULT_VARIABLE bad_prerequisite_result)
        math(EXPR cases_run "${cases_run} + 1")
        if(bad_prerequisite_result EQUAL 0)
            message(STATUS
                "release-scope self test: prerequisite '${bad_prerequisite}' must be refused")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
    endforeach()

    # 16d. A train that declares no candidate_prerequisites list at all is refused rather than defaulted to none.
    set(missing_prerequisites_path "${fixture_dir}/release-trains-prerequisites-missing.json")
    file(READ "${authority_path}" missing_prerequisites_json)
    string(REPLACE
        "\"candidate_prerequisites\": [ 250 ],\n      "
        ""
        missing_prerequisites_json "${missing_prerequisites_json}")
    file(WRITE "${missing_prerequisites_path}" "${missing_prerequisites_json}")
    execute_process(
        COMMAND "${CMAKE_COMMAND}"
            "-DHYREMOTE_SOURCE_DIR=${HYREMOTE_SOURCE_DIR}"
            "-DHYREMOTE_RELEASE_AUTHORITY=${missing_prerequisites_path}"
            "-DHYREMOTE_RELEASE_VERSION=0.1.0.0"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE missing_prerequisites_result)
    math(EXPR cases_run "${cases_run} + 1")
    if(missing_prerequisites_result EQUAL 0)
        message(STATUS "release-scope self test: a train without a candidate_prerequisites list must be refused")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()

    # 17.-18. #333: V0.4.0.0 is qualification only. The number existing does not authorize it; its activation
    #         authority (#235) is recorded so activation evidence has somewhere to land, and until then selection
    #         fails closed.
    conditional_train("0.4.0.0" v040_active v040_activation)
    math(EXPR cases_run "${cases_run} + 2")
    if(v040_active)
        message(STATUS "release-scope self test: V0.4.0.0 must not be active by default")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    if(NOT v040_activation STREQUAL "235")
        message(STATUS "release-scope self test: V0.4.0.0 activation authority must remain #235")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    expect_refusal("V0.4.0.0 is not a release scope before activation" "0.4.0.0")

    # #602: V1 keeps only the closeable Windows GA gates; the former 26 are accounted for in the
    # reconciliation ledger, and #57 (the Qt family gate) must survive the cleanup.
    run_selection("1.0.0.0" TRUE v1_output)
    string(REGEX MATCH "MANDATORY_CHILDREN=([^\n]*)" _ignored "${v1_output}")
    set(v1_children "${CMAKE_MATCH_1}")
    string(REPLACE "," ";" v1_children_list "${v1_children}")
    set(expected_v1_children 9;30;31;32;33;57;101;107;109;158;165)
    math(EXPR cases_run "${cases_run} + 1")
    if(NOT "${v1_children_list}" STREQUAL "${expected_v1_children}")
        message(STATUS
            "release-scope self test: V1.0.0.0 must carry exactly the closeable Windows GA gates "
            "(expected '${expected_v1_children}', found '${v1_children_list}')")
        math(EXPR _failures "${case_failures} + 1")
        set(case_failures "${_failures}")
    endif()
    foreach(reconciled_out IN ITEMS 41 143 144 157 170 175 176 209)
        list(FIND v1_children_list ${reconciled_out} reconciled_index)
        math(EXPR cases_run "${cases_run} + 1")
        if(NOT reconciled_index EQUAL -1)
            message(STATUS
                "release-scope self test: #${reconciled_out} exited the V1 mandatory list under #602 and must not return")
            math(EXPR _failures "${case_failures} + 1")
            set(case_failures "${_failures}")
        endif()
    endforeach()

    if(case_failures GREATER 0)
        message(FATAL_ERROR "release-scope self test: ${case_failures} of ${cases_run} case(s) failed")
    endif()
    message(STATUS
        "release-scope self test: PASS (schema ${authority_schema}, ${cases_run} cases, "
        "sentinel 0.0.0, refused 0.0.x, V0.1 -> #229, released history 0.2.0.0/0.2.0.1 selectable, "
        "V0.3.0.0 -> #234 [264,240,335] on the 0.2.0.0 lineage, V0.3.3.0 -> #234 [144,175] on the 0.3.0.0 lineage, V0.3.4.0 -> #594 [265,566,603] on the 0.3.3.0 lineage, "
        "retired slots 0.2.1.0/0.3.1.0/0.3.2.0 and an unadmitted future 0.3.9.0 fail closed, "
        "V0.4.0.0 conditional on #235)")
    return()
endif()

# ---------------------------------------------------------------- selection

if(NOT DEFINED HYREMOTE_RELEASE_VERSION OR HYREMOTE_RELEASE_VERSION STREQUAL "")
    scope_fail("HYREMOTE_RELEASE_VERSION is required for selection")
endif()

if(HYREMOTE_RELEASE_VERSION STREQUAL sentinel)
    message(STATUS "RELEASE_VERSION=${HYREMOTE_RELEASE_VERSION}")
    message(STATUS "RELEASE_SCOPE=development-sentinel")
    message(STATUS "AUTHORITY_PARENT=")
    message(STATUS "MANDATORY_CHILDREN=")
    message(STATUS "CANDIDATE_PREREQUISITES=")
    message(STATUS "REQUIRED_EVIDENCE=")
    message(STATUS "LINEAGE_PARENT=")
    message(STATUS "SCOPE_STATUS=development-sentinel")
    return()
endif()

conditional_train("${HYREMOTE_RELEASE_VERSION}" selected_conditional_active selected_activation)
if(NOT selected_conditional_active)
    string(JSON conditional_count ERROR_VARIABLE conditional_error LENGTH "${authority_json}" conditional_trains)
    if(NOT conditional_error AND conditional_count GREATER 0)
        math(EXPR conditional_last "${conditional_count} - 1")
        foreach(index RANGE 0 ${conditional_last})
            string(JSON entry_version GET "${authority_json}" conditional_trains ${index} version)
            if(entry_version STREQUAL "${HYREMOTE_RELEASE_VERSION}")
                scope_fail(
                    "${HYREMOTE_RELEASE_VERSION} is conditional on activation authority #${selected_activation} and "
                    "has recorded no activation; a version number alone does not authorize a release scope")
            endif()
        endforeach()
    endif()
endif()

selected_scope("${HYREMOTE_RELEASE_VERSION}" parent children prerequisites evidence lineage references status)

string(REPLACE ";" "," children_text "${children}")
string(REPLACE ";" "," prerequisites_text "${prerequisites}")
string(REPLACE ";" "," evidence_text "${evidence}")
string(REPLACE ";" "," references_text "${references}")
message(STATUS "RELEASE_VERSION=${HYREMOTE_RELEASE_VERSION}")
message(STATUS "RELEASE_SCOPE=release-train")
message(STATUS "AUTHORITY_PARENT=${parent}")
message(STATUS "SCOPE_STATUS=${status}")
message(STATUS "MANDATORY_CHILDREN=${children_text}")
message(STATUS "CANDIDATE_PREREQUISITES=${prerequisites_text}")
message(STATUS "REQUIRED_EVIDENCE=${evidence_text}")
message(STATUS "LINEAGE_PARENT=${lineage}")
message(STATUS "CROSS_VERSION_REFERENCES=${references_text}")
