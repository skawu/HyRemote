#!/usr/bin/env bash
# Required PR gate: one head SHA must not be reused by a second PR, regardless of the first
# PR's state. A closed PR may still have left a successful check run on it. GitHub required checks are
# commit-SHA scoped, so a passing run from another PR can otherwise satisfy
# a different PR's PR-metadata/topology gate.
set -uo pipefail

repo="${GITHUB_REPOSITORY:-}"
head_sha="${HEAD_SHA:-}"
pr_number="${PR_NUMBER:-}"
attempts="${PR_HEAD_SHA_AUDIT_ATTEMPTS:-6}"
delay="${PR_HEAD_SHA_AUDIT_DELAY_SECONDS:-2}"

query_pr_associations() {
    if [[ -n "${PR_HEAD_SHA_QUERY:-}" ]]; then
        "${PR_HEAD_SHA_QUERY}" "${head_sha}" "${repo}"
        return $?
    fi
    # Read all PR states so a prior PR cannot lend its successful check context
    # to a new PR reusing the same commit. Closed, unmerged PRs are included too.
    gh api --paginate "repos/${repo}/pulls?state=all&per_page=100" \
        --jq ".[] | select(.head.sha == \"${head_sha}\") | [.number, .state, (.merged_at != null)] | @tsv"
}

audit() {
    local attempt rows number state merged current_seen other_prs
    for ((attempt = 1; attempt <= attempts; attempt++)); do
        if ! rows="$(query_pr_associations 2>/dev/null)"; then
            echo "::error::unable to enumerate PR associations for ${repo}; head-SHA isolation fails closed" >&2
            return 1
        fi
        current_seen=false
        other_prs=""
        while IFS=$'\t' read -r number state merged; do
            [[ "${number}" =~ ^[1-9][0-9]*$ ]] || continue
            case "${state}:${merged}" in
                open:false|open:true|closed:false|closed:true)
                    if [[ "${number}" == "${pr_number}" && "${state}" == "open" ]]; then
                        current_seen=true
                    elif [[ "${number}" != "${pr_number}" ]]; then
                        # Even a closed, unmerged PR may have left a successful
                        # check run on this SHA. Never reuse a head SHA across PRs.
                        other_prs="${other_prs} ${number}"
                    fi
                    ;;
                *)
                    echo "::error::unexpected PR association row: ${number} ${state} ${merged}" >&2
                    return 1
                    ;;
            esac
        done <<< "${rows}"

        if [[ "${current_seen}" == false ]]; then
            if (( attempt < attempts )); then
                echo "head-SHA isolation: PR #${pr_number} not yet visible in PR association listing (attempt ${attempt}/${attempts})"
                sleep "${delay}"
                continue
            fi
            echo "::error::current PR #${pr_number} was not found at head SHA ${head_sha}; association could not be verified" >&2
            return 1
        fi

        if [[ -n "${other_prs//[$'\n\r\t ']/}" ]]; then
            echo "::error::head SHA ${head_sha} is already associated with another PR:${other_prs}; each PR must use a unique head commit (reopen the original PR or create a new commit)" >&2
            return 1
        fi

        echo "head-SHA isolation passed: PR #${pr_number} is the only PR ever associated with ${head_sha}"
        return 0
    done
    return 1
}

write_stub() {
    local path="$1" body="$2"
    printf '%s\n' '#!/usr/bin/env bash' "${body}" >"${path}"
    chmod +x "${path}"
}

expect_exit() {
    local description="$1" expected="$2" query_hook="$3" status
    GITHUB_REPOSITORY="example/repo"
    HEAD_SHA="deadbeefdeadbeefdeadbeefdeadbeefdeadbeef"
    PR_NUMBER="123"
    PR_HEAD_SHA_QUERY="${query_hook}"
    PR_HEAD_SHA_AUDIT_ATTEMPTS=2
    PR_HEAD_SHA_AUDIT_DELAY_SECONDS=0
    repo="${GITHUB_REPOSITORY}"
    head_sha="${HEAD_SHA}"
    pr_number="${PR_NUMBER}"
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
    local merged_duplicate="${tmpdir}/merged-duplicate.sh"
    local closed_unmerged="${tmpdir}/closed-unmerged.sh"
    local query_error="${tmpdir}/query-error.sh"
    write_stub "${only_current}" 'printf "123\\topen\\tfalse\\n"'
    write_stub "${duplicate_open}" 'printf "123\\topen\\tfalse\\n456\\topen\\tfalse\\n"'
    write_stub "${no_current}" 'printf "456\\topen\\tfalse\\n"'
    write_stub "${merged_duplicate}" 'printf "123\\topen\\tfalse\\n789\\tclosed\\ttrue\\n"'
    write_stub "${closed_unmerged}" 'printf "123\\topen\\tfalse\\n456\\tclosed\\tfalse\\n"'
    write_stub "${query_error}" 'exit 2'

    expect_exit 'single current open PR passes' 0 "${only_current}" || failures=$((failures + 1))
    expect_exit 'another open PR sharing the SHA fails' 1 "${duplicate_open}" || failures=$((failures + 1))
    expect_exit 'current PR missing from association listing fails closed' 1 "${no_current}" || failures=$((failures + 1))
    expect_exit 'previously merged PR sharing the SHA fails' 1 "${merged_duplicate}" || failures=$((failures + 1))
    expect_exit 'closed unmerged historical PR still blocks SHA reuse' 1 "${closed_unmerged}" || failures=$((failures + 1))
    expect_exit 'association API failure fails closed' 1 "${query_error}" || failures=$((failures + 1))

    if (( failures > 0 )); then
        echo "check-pr-head-sha-uniqueness self test: ${failures} case(s) failed"
        return 1
    fi
    echo 'check-pr-head-sha-uniqueness self test: PASS (unique, duplicate-open, missing-current, merged-reuse, closed-unmerged, and API-error cases)'
    return 0
}

if [[ "${1:-}" == "--self-test" ]]; then
    self_test
    exit $?
fi

if [[ -z "${repo}" || ! "${head_sha}" =~ ^[0-9a-f]{40}$ || ! "${pr_number}" =~ ^[1-9][0-9]*$ ]]; then
    echo 'GITHUB_REPOSITORY, 40-hex HEAD_SHA and numeric PR_NUMBER are required' >&2
    exit 2
fi
if [[ ! "${attempts}" =~ ^[1-9][0-9]*$ ]]; then attempts=6; fi
if [[ ! "${delay}" =~ ^[0-9]+$ ]]; then delay=2; fi

audit
exit $?
