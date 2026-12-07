#!/usr/bin/env bash
# Required PR gate: GitHub required checks are commit-SHA scoped. A previous
# pull-request-topology success on the same SHA can satisfy another PR unless
# the check-run's owning workflow run is tied back to its PR number. Inspect
# every historical run for this exact check context, not only current PR heads.
set -uo pipefail

repo="${GITHUB_REPOSITORY:-}"
head_sha="${HEAD_SHA:-}"
pr_number="${PR_NUMBER:-}"
head_ref="${GITHUB_HEAD_REF:-}"
current_run_id="${GITHUB_RUN_ID:-}"
workflow_id="${PR_HEAD_SHA_WORKFLOW_ID:-359215522}"
attempts="${PR_HEAD_SHA_AUDIT_ATTEMPTS:-6}"
delay="${PR_HEAD_SHA_AUDIT_DELAY_SECONDS:-2}"

# Cache the exact-SHA PR matches because one head can have several historical runs.
historical_pr_associations=""
historical_pr_associations_loaded=false

resolve_historical_pr_associations() {
    if [[ "${historical_pr_associations_loaded}" == true ]]; then
        return 0
    fi

    # GitHub can clear a historical workflow run's pull_requests array after
    # the PR head ref is auto-deleted. Enumerate all PRs (open and closed) and
    # recover every PR whose head SHA is exact; retain its current head ref for
    # diagnostics. Do not filter by branch or head repository: SHA reuse across
    # branches or forks is still cross-PR reuse.
    if [[ -n "${PR_HEAD_SHA_ALL_PRS_QUERY:-}" ]]; then
        if ! historical_pr_associations="$("${PR_HEAD_SHA_ALL_PRS_QUERY}" "${head_sha}" "${repo}")"; then
            return 1
        fi
    else
        if ! historical_pr_associations="$(
            PR_HEAD_SHA_AUDIT_SHA="${head_sha}" gh api --paginate "repos/${repo}/pulls?state=all&per_page=100" --jq '
                .[] |
                if (.number | type) != "number" or (.head.sha | type) != "string" or (.head.ref | type) != "string"
                then error("incomplete PR head record")
                else select(.head.sha == env.PR_HEAD_SHA_AUDIT_SHA) | [.number, .head.ref] | @tsv
                end
            ' 2>/dev/null
        )"; then
            return 1
        fi
    fi
    historical_pr_associations_loaded=true
}

query_pr_associations() {
    if [[ -n "${PR_HEAD_SHA_QUERY:-}" ]]; then
        "${PR_HEAD_SHA_QUERY}" "${head_sha}" "${repo}" "${current_run_id}" "${pr_number}" "${head_ref}"
        return $?
    fi

    local rows run_head_sha details_url prefix remainder run_id job_path run_row
    local event observed_workflow observed_sha observed_branch pr_numbers number found_current

    # filter=all is required: the GitHub check-runs API defaults to latest, which
    # can omit an older successful run on the same SHA from another PR.
    if ! rows="$(gh api --paginate "repos/${repo}/commits/${head_sha}/check-runs?check_name=pull-request-topology&filter=all&per_page=100" \
        --jq '.check_runs[] | select(.name == "pull-request-topology" and .app.slug == "github-actions") | [.head_sha, .details_url] | @tsv' 2>/dev/null)"; then
        echo "::error::unable to enumerate pull-request-topology check runs for ${head_sha}; head-SHA isolation fails closed" >&2
        return 1
    fi

    [[ -n "${rows}" ]] || return 0
    prefix="https://github.com/${repo}/actions/runs/"

    while IFS=$'\t' read -r run_head_sha details_url; do
        [[ -n "${run_head_sha}" && -n "${details_url}" ]] || {
            echo "::error::malformed pull-request-topology check-run record" >&2
            return 1
        }
        if [[ "${run_head_sha}" != "${head_sha}" ]]; then
            echo "::error::check-run SHA mismatch while auditing ${head_sha}" >&2
            return 1
        fi
        if [[ "${details_url}" != "${prefix}"* ]]; then
            echo "::error::unexpected check-run details URL; cannot establish owning workflow run" >&2
            return 1
        fi

        remainder="${details_url#"${prefix}"}"
        run_id="${remainder%%/*}"
        job_path="${remainder#*/}"
        if [[ ! "${run_id}" =~ ^[1-9][0-9]*$ || ! "${job_path}" =~ ^job/[1-9][0-9]*$ ]]; then
            echo "::error::unexpected GitHub Actions check-run URL: ${details_url}" >&2
            return 1
        fi

        if ! run_row="$(gh api "repos/${repo}/actions/runs/${run_id}" \
            --jq '[.event, (.workflow_id | tostring), .head_sha, .head_branch, ((.pull_requests // []) | map(.number | tostring) | join(","))] | @tsv' 2>/dev/null)"; then
            echo "::error::unable to read owning workflow run ${run_id}; head-SHA isolation fails closed" >&2
            return 1
        fi

        IFS=$'\t' read -r event observed_workflow observed_sha observed_branch pr_numbers <<< "${run_row}"
        if [[ "${event}" != "pull_request" || "${observed_workflow}" != "${workflow_id}" || "${observed_sha}" != "${head_sha}" || "${observed_branch}" != "${head_ref}" ]]; then
            echo "::error::check run ${run_id} is not owned by the expected Git Flow PR workflow on ${head_sha}" >&2
            return 1
        fi

        # The current run is identified by GITHUB_RUN_ID and its PR number is
        # supplied by the triggering pull_request event. Preserve an UNKNOWN row
        # for historical runs with an empty pull_requests array; audit() resolves
        # it against the complete all-PR listing before deciding fail-closed.
        if [[ "${run_id}" == "${current_run_id}" && -z "${pr_numbers}" ]]; then
            printf 'PR\t%s\t%s\t%s\n' "${pr_number}" "${run_id}" "${observed_branch}"
            continue
        fi
        if [[ -z "${pr_numbers}" ]]; then
            printf 'UNKNOWN\t-\t%s\t%s\n' "${run_id}" "${observed_branch}"
            continue
        fi

        found_current=false
        IFS=',' read -ra associated_prs <<< "${pr_numbers}"
        for number in "${associated_prs[@]}"; do
            if [[ ! "${number}" =~ ^[1-9][0-9]*$ ]]; then
                echo "::error::invalid PR number in workflow run ${run_id}: ${number}" >&2
                return 1
            fi
            if [[ "${run_id}" == "${current_run_id}" && "${number}" == "${pr_number}" ]]; then
                found_current=true
            fi
            printf 'PR\t%s\t%s\t%s\n' "${number}" "${run_id}" "${observed_branch}"
        done

        if [[ "${run_id}" == "${current_run_id}" && "${found_current}" == false ]]; then
            echo "::error::current workflow run ${run_id} is not associated with PR #${pr_number}" >&2
            return 1
        fi
    done <<< "${rows}"
}

audit() {
    local attempt rows kind number run_id observed_branch current_run_seen current_pr_seen other_prs unknown_runs resolved_prs associated_branch
    for ((attempt = 1; attempt <= attempts; attempt++)); do
        if ! rows="$(query_pr_associations 2>/dev/null)"; then
            echo "::error::unable to establish PR ownership for check runs on ${head_sha}; head-SHA isolation fails closed" >&2
            return 1
        fi

        current_run_seen=false
        current_pr_seen=false
        other_prs=""
        unknown_runs=""

        if [[ -n "${rows}" ]]; then
            while IFS=$'\t' read -r kind number run_id observed_branch; do
                case "${kind}" in
                    PR)
                        if [[ ! "${number}" =~ ^[1-9][0-9]*$ || ! "${run_id}" =~ ^[1-9][0-9]*$ || -z "${observed_branch}" ]]; then
                            echo "::error::malformed PR association row: ${kind} ${number} ${run_id}" >&2
                            return 1
                        fi
                        [[ "${run_id}" == "${current_run_id}" ]] && current_run_seen=true
                        if [[ "${observed_branch}" != "${head_ref}" ]]; then
                            other_prs="${other_prs} PR#${number}(run:${run_id},branch:${observed_branch})"
                        elif [[ "${number}" == "${pr_number}" ]]; then
                            current_pr_seen=true
                        else
                            other_prs="${other_prs} ${number}(run:${run_id})"
                        fi
                        ;;
                    UNKNOWN)
                        if [[ "${number}" != "-" || ! "${run_id}" =~ ^[1-9][0-9]*$ || -z "${observed_branch}" ]]; then
                            echo "::error::malformed unattributed workflow-run row: ${number} ${run_id}" >&2
                            return 1
                        fi
                        if ! resolve_historical_pr_associations; then
                            echo "::error::unable to resolve historical workflow run ${run_id} through exact all-PR head-SHA associations; head-SHA isolation fails closed" >&2
                            return 1
                        fi
                        resolved_prs="${historical_pr_associations}"
                        if [[ -z "${resolved_prs}" ]]; then
                            unknown_runs="${unknown_runs} ${run_id}(branch:${observed_branch})"
                            continue
                        fi
                        while IFS=$'\t' read -r number associated_branch; do
                            if [[ ! "${number}" =~ ^[1-9][0-9]*$ || -z "${associated_branch}" ]]; then
                                echo "::error::invalid exact head-SHA PR association for workflow run ${run_id}: ${number} ${associated_branch}" >&2
                                return 1
                            fi
                            if [[ "${associated_branch}" != "${head_ref}" ]]; then
                                other_prs="${other_prs} PR#${number}(run:${run_id},branch:${associated_branch})"
                            elif [[ "${number}" == "${pr_number}" ]]; then
                                current_pr_seen=true
                            else
                                other_prs="${other_prs} ${number}(run:${run_id})"
                            fi
                        done <<< "${resolved_prs}"
                        ;;
                    *)
                        echo "::error::unexpected association row kind: ${kind}" >&2
                        return 1
                        ;;
                esac
            done <<< "${rows}"
        fi

        if [[ -n "${other_prs}" ]]; then
            echo "::error::head SHA ${head_sha} has pull-request-topology check runs associated with another PR:${other_prs}; create a new commit for this PR" >&2
            return 1
        fi
        if [[ -n "${unknown_runs}" ]]; then
            echo "::error::head SHA ${head_sha} has historical pull-request-topology runs without a retained or recoverable PR association:${unknown_runs}; refusing possible cross-PR check reuse" >&2
            return 1
        fi

        if [[ "${current_run_seen}" == true && "${current_pr_seen}" == true ]]; then
            echo "head-SHA isolation passed: all pull-request-topology check runs on ${head_sha} are attributable only to PR #${pr_number}"
            return 0
        fi

        if (( attempt < attempts )); then
            echo "head-SHA isolation: waiting for current Git Flow run ${current_run_id} to become visible (attempt ${attempt}/${attempts})"
            sleep "${delay}"
            continue
        fi
        echo "::error::current Git Flow run ${current_run_id} for PR #${pr_number} was not visible or attributable on ${head_sha}" >&2
        return 1
    done
    return 1
}

expect_cached_lookup_once() {
    local query_hook="$1" all_prs_query_hook="$2" count_file="$3" status calls
    GITHUB_REPOSITORY="example/repo"
    HEAD_SHA="deadbeefdeadbeefdeadbeefdeadbeefdeadbeef"
    PR_NUMBER="123"
    GITHUB_HEAD_REF="feature/example"
    GITHUB_RUN_ID="999"
    PR_HEAD_SHA_WORKFLOW_ID="359215522"
    PR_HEAD_SHA_QUERY="${query_hook}"
    PR_HEAD_SHA_ALL_PRS_QUERY="${all_prs_query_hook}"
    PR_HEAD_SHA_ALL_PRS_CALL_COUNT_FILE="${count_file}"
    export PR_HEAD_SHA_ALL_PRS_CALL_COUNT_FILE
    historical_pr_associations=""
    historical_pr_associations_loaded=false
    PR_HEAD_SHA_AUDIT_ATTEMPTS=2
    PR_HEAD_SHA_AUDIT_DELAY_SECONDS=0
    repo="${GITHUB_REPOSITORY}"
    head_sha="${HEAD_SHA}"
    pr_number="${PR_NUMBER}"
    head_ref="${GITHUB_HEAD_REF}"
    current_run_id="${GITHUB_RUN_ID}"
    workflow_id="${PR_HEAD_SHA_WORKFLOW_ID}"
    attempts=2
    delay=0
    audit >/dev/null 2>&1
    status=$?
    calls="$(wc -l < "${count_file}")"
    unset PR_HEAD_SHA_ALL_PRS_CALL_COUNT_FILE
    if [[ "${status}" -ne 0 || "${calls}" -ne 1 ]]; then
        echo "CASE FAILED: exact-SHA all-PR lookup is cached across UNKNOWN rows: exit ${status}, lookup calls ${calls}, expected 1" >&2
        return 1
    fi
    echo "  ok: exact-SHA all-PR lookup is cached across UNKNOWN rows"
    return 0
}


write_stub() {
    local path="$1" body="$2"
    printf '%s\n' '#!/usr/bin/env bash' "${body}" >"${path}"
    chmod +x "${path}"
}

expect_exit() {
    local description="$1" expected="$2" query_hook="$3" all_prs_query_hook="${4:-}" status
    GITHUB_REPOSITORY="example/repo"
    HEAD_SHA="deadbeefdeadbeefdeadbeefdeadbeefdeadbeef"
    PR_NUMBER="123"
    GITHUB_HEAD_REF="feature/example"
    GITHUB_RUN_ID="999"
    PR_HEAD_SHA_WORKFLOW_ID="359215522"
    PR_HEAD_SHA_QUERY="${query_hook}"
    PR_HEAD_SHA_ALL_PRS_QUERY="${all_prs_query_hook}"
    historical_pr_associations=""
    historical_pr_associations_loaded=false
    PR_HEAD_SHA_AUDIT_ATTEMPTS=2
    PR_HEAD_SHA_AUDIT_DELAY_SECONDS=0
    repo="${GITHUB_REPOSITORY}"
    head_sha="${HEAD_SHA}"
    pr_number="${PR_NUMBER}"
    head_ref="${GITHUB_HEAD_REF}"
    current_run_id="${GITHUB_RUN_ID}"
    workflow_id="${PR_HEAD_SHA_WORKFLOW_ID}"
    attempts=2
    delay=0
    audit >/dev/null 2>&1
    status=$?
    if [[ "${status}" -ne "${expected}" ]]; then
        echo "CASE FAILED: ${description}: exit ${status}, expected ${expected}" >&2
        return 1
    fi
    echo "  ok: ${description}"
    return 0
}

self_test() {
    local failures=0 tmpdir
    tmpdir="$(mktemp -d)"
    trap "rm -rf '${tmpdir}'" EXIT
    local only_current="${tmpdir}/only-current.sh"
    local duplicate_open="${tmpdir}/duplicate-open.sh"
    local no_current="${tmpdir}/no-current.sh"
    local force_pushed_history="${tmpdir}/force-pushed-history.sh"
    local same_pr_history="${tmpdir}/same-pr-history.sh"
    local unattributed_history="${tmpdir}/unattributed-history.sh"
    local wrong_current_run="${tmpdir}/wrong-current-run.sh"
    local query_error="${tmpdir}/query-error.sh"
    local branch_mismatch="${tmpdir}/branch-mismatch.sh"
    local same_pr_deleted_head="${tmpdir}/same-pr-deleted-head.sh"
    local other_pr_same_sha="${tmpdir}/other-pr-same-sha.sh"
    local multiple_prs_same_sha="${tmpdir}/multiple-prs-same-sha.sh"
    local other_branch_same_sha="${tmpdir}/other-branch-same-sha.sh"
    local other_repo_same_sha="${tmpdir}/other-repo-same-sha.sh"
    local no_exact_sha_match="${tmpdir}/no-exact-sha-match.sh"
    local all_prs_api_error="${tmpdir}/all-prs-api-error.sh"
    local malformed_all_prs="${tmpdir}/malformed-all-prs.sh"
    local two_unattributed_history="${tmpdir}/two-unattributed-history.sh"
    local counted_same_pr="${tmpdir}/counted-same-pr.sh"
    local lookup_calls="${tmpdir}/lookup-calls.txt"

    write_stub "${only_current}" 'printf "PR\t123\t999\tfeature/example\n"'
    write_stub "${duplicate_open}" 'printf "PR\t123\t999\tfeature/example\nPR\t456\t888\thotfix/other\n"'
    write_stub "${no_current}" 'printf "PR\t456\t888\thotfix/other\n"'
    write_stub "${force_pushed_history}" 'printf "PR\t123\t999\tfeature/example\nPR\t456\t777\tfeature/old-head\n"'
    write_stub "${same_pr_history}" 'printf "PR\t123\t999\tfeature/example\nPR\t123\t777\tfeature/example\n"'
    write_stub "${unattributed_history}" 'printf "PR\t123\t999\tfeature/example\nUNKNOWN\t-\t777\tfeature/example\n"'
    write_stub "${wrong_current_run}" 'printf "PR\t456\t999\thotfix/other\n"'
    write_stub "${branch_mismatch}" 'printf "PR\t123\t777\thotfix/other\nPR\t123\t999\tfeature/example\n"'
    write_stub "${query_error}" 'exit 2'
    write_stub "${same_pr_deleted_head}" 'printf "123\tfeature/example\n"'
    write_stub "${other_pr_same_sha}" 'printf "456\tfeature/example\n"'
    write_stub "${multiple_prs_same_sha}" 'printf "123\tfeature/example\n456\tfeature/other\n"'
    write_stub "${other_branch_same_sha}" 'printf "456\tfeature/other\n"'
    write_stub "${other_repo_same_sha}" 'printf "456\tfeature/example\n"'
    write_stub "${no_exact_sha_match}" ':'
    write_stub "${all_prs_api_error}" 'exit 2'
    write_stub "${malformed_all_prs}" 'printf "not-a-number\tfeature/example\n"'
    write_stub "${two_unattributed_history}" 'printf "PR\t123\t999\tfeature/example\nUNKNOWN\t-\t777\tfeature/example\nUNKNOWN\t-\t778\tfeature/example\n"'
    write_stub "${counted_same_pr}" 'printf "%s\n" called >> "${PR_HEAD_SHA_ALL_PRS_CALL_COUNT_FILE}"; printf "123\tfeature/example\n"'

    expect_exit 'only the current PR has a check run on this SHA' 0 "${only_current}" || failures=$((failures + 1))
    expect_exit 'another open PR sharing the SHA fails' 1 "${duplicate_open}" || failures=$((failures + 1))
    expect_exit 'current workflow run missing from check history fails closed' 1 "${no_current}" || failures=$((failures + 1))
    expect_exit 'a force-pushed-away historical head still associated with another PR fails' 1 "${force_pushed_history}" || failures=$((failures + 1))
    expect_exit 'older check runs from the same PR remain allowed' 0 "${same_pr_history}" || failures=$((failures + 1))
    expect_exit 'same-PR history after auto-deleted head resolves by exact SHA' 0 "${unattributed_history}" "${same_pr_deleted_head}" || failures=$((failures + 1))
    : > "${lookup_calls}"
    expect_cached_lookup_once "${two_unattributed_history}" "${counted_same_pr}" "${lookup_calls}" || failures=$((failures + 1))
    expect_exit 'a closed historical run associated with another PR still fails' 1 "${unattributed_history}" "${other_pr_same_sha}" || failures=$((failures + 1))
    expect_exit 'multiple PRs associated with the exact head SHA still fail' 1 "${unattributed_history}" "${multiple_prs_same_sha}" || failures=$((failures + 1))
    expect_exit 'a different branch with the same head SHA still fails' 1 "${unattributed_history}" "${other_branch_same_sha}" || failures=$((failures + 1))
    expect_exit 'a fork PR with the same head SHA still fails' 1 "${unattributed_history}" "${other_repo_same_sha}" || failures=$((failures + 1))
    expect_exit 'no exact head-SHA association remains fail-closed' 1 "${unattributed_history}" "${no_exact_sha_match}" || failures=$((failures + 1))
    expect_exit 'all-PR association API failure fails closed' 1 "${unattributed_history}" "${all_prs_api_error}" || failures=$((failures + 1))
    expect_exit 'malformed all-PR association row fails closed' 1 "${unattributed_history}" "${malformed_all_prs}" || failures=$((failures + 1))
    expect_exit 'current workflow run associated with the wrong PR fails' 1 "${wrong_current_run}" || failures=$((failures + 1))
    expect_exit 'a historical run from a different head branch fails' 1 "${branch_mismatch}" || failures=$((failures + 1))
    expect_exit 'GitHub API failure fails closed' 1 "${query_error}" || failures=$((failures + 1))

    if (( failures > 0 )); then
        echo "check-pr-head-sha-uniqueness self test: ${failures} case(s) failed"
        return 1
    fi
    echo 'check-pr-head-sha-uniqueness self test: PASS (current run, duplicate PR, force-pushed history, same-PR history, unattributed history, and API-error cases)'
    return 0
}

if [[ "${1:-}" == "--self-test" ]]; then
    self_test
    exit $?
fi

if [[ -z "${repo}" || ! "${head_sha}" =~ ^[0-9a-f]{40}$ || ! "${pr_number}" =~ ^[1-9][0-9]*$ || -z "${head_ref}" || ! "${current_run_id}" =~ ^[1-9][0-9]*$ || ! "${workflow_id}" =~ ^[1-9][0-9]*$ ]]; then
    echo 'GITHUB_REPOSITORY, 40-hex HEAD_SHA, numeric PR_NUMBER and GITHUB_RUN_ID are required' >&2
    exit 2
fi
if [[ ! "${attempts}" =~ ^[1-9][0-9]*$ ]]; then attempts=6; fi
if [[ ! "${delay}" =~ ^[0-9]+$ ]]; then delay=2; fi

audit
exit $?
