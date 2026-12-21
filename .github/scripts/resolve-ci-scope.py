#!/usr/bin/env python3
"""Resolve the CI scope for one event.

The workflow calls this script instead of carrying the classifier inline, so the rules that decide which capabilities
to build and which tests to exclude are expressed once and can be executed by a self test. A classifier that only
exists inside a workflow cannot be tested, and an untested classifier is how a lane that claims to be "full
integration" can quietly exclude the release-readiness gates forever.

Contract:
  * ``--event``, ``--base``, ``--head``, ``--draft`` describe the run.
  * Every derived value is written to ``$GITHUB_OUTPUT`` when it is set, and printed otherwise.
  * ``--self-test`` proves the required cases and exits non-zero on the first contradiction.

Lanes (``lane``):
  * ``PR_DRAFT`` - a draft pull request runs cheap governance only. Product jobs require a ready pull request, so a
    draft never starts the Windows/Linux Qt matrix.
  * ``PR_FAST`` - live ready-PR merge decision: scoped Windows tests must pass.
  * ``POST_MERGE`` - retired classifier compatibility only; no CI develop push event.
  * ``FULL_GATE`` - explicit exact-SHA candidate/release qualification dispatched manually,
    never a side effect of a PR commit or ordinary develop merge.

Decisions (``decision``) - what the run can be waited on for (#380):
  * ``OBSERVE`` - fire-and-observe. No merge or release decision is waiting on this lane: a draft pull request, the
    non-PR/draft runs. OBSERVE cannot authorize a merge or release.
  * ``MERGE`` - actual PR merge decision: require selected Windows Qt and governance
    jobs via the stable ci-merge-verdict check plus code review.
  * ``CANDIDATE`` - an admitted exact-SHA full qualification. A candidate or release decision may wait on it.
"""

from __future__ import annotations

import argparse
import json
import os
import re
import subprocess
import sys

PEERS = ["cpp", "qml", "generic", "qpa"]

# Historical product matrix lists both Windows and Linux. Owner #563 makes Windows
# the only *required* product/RC/GA lane; Linux is user-validation/best-effort.
# Keep the Linux entry as a diagnostic reference, not an automatic blocking gate.
PRODUCT_MATRIX = [
    {
        "name": "Linux x86_64 / Qt 6.8.3",
        "os": "ubuntu-24.04",
        "aqt_host": "linux",
        "aqt_arch": "linux_gcc_64",
        "qt_dir": "gcc_64",
    },
    {
        "name": "Windows x86_64 / Qt 6.8.3",
        "os": "windows-2022",
        "aqt_host": "windows",
        "aqt_arch": "win64_msvc2022_64",
        "qt_dir": "msvc2022_64",
    },
]

COMMON_FILES = {
    "CMakeLists.txt", "build.cmd", "build.yml", ".github/workflows/ci.yml",
}

COMMON_PREFIXES = (
    "src/core/", "src/runtime/", "cmake/", "tests/build-authority/",
    "tests/release-readiness/", ".github/scripts/",
)

FRONTEND_PREFIXES = {
    "cpp": ("src/integrations/cpp/", "tests/consumer-installed-sdk/"),
    "qml": ("src/integrations/qml/", "tests/consumer-installed-qml/"),
    "generic": ("src/integrations/generic/", "tests/consumer-installed-generic/"),
    "qpa": ("src/integrations/qpa/", "tests/consumer-installed-qpa/"),
}

# Examples and logo assets are only product inputs when they are actually built. A README under examples/ is
# documentation: treating every path below examples/ as product code meant that editing examples/README.md selected
# all four frontends and started two Qt runners to build nothing.
EXAMPLE_SOURCE_ROOTS = ("examples/", "logo/")
EXAMPLE_BUILD_SUFFIXES = (
    ".cmake", ".cpp", ".cc", ".cxx", ".c", ".h", ".hh", ".hpp", ".qml", ".qrc", ".ui", ".ts", ".json", ".png",
)
EXAMPLE_BUILD_NAMES = ("CMakeLists.txt",)

COMMON_DEPLOY_PATHS = (
    "cmake/HyRemoteDeploy.cmake",
    "cmake/HyRemoteInstall.cmake",
    "tests/release-readiness/run_release_evidence.cmake",
    # This script defines the host dependency closure used by every clean consumer/deploy cell on Linux. If it changes,
    # a normal product build can still pass while isolated consumers fail during configure, so every deploy family
    # must execute rather than being excluded by the fast-lane selector.
    ".github/scripts/install-linux-qt-desktop-deps.sh",
)

# Surfaces that carry release/product truth the readiness gates assert. A change here has to execute readiness, or
# the gate that reads it can go stale unnoticed. This is deliberately narrower than all of docs/: an unrelated
# guide must not drag the expensive lane along.
READINESS_PREFIXES = (
    "tests/release-readiness/",
    ".github/release/",
    ".github/workflows/git-flow-policy.yml",
    "cmake/HyRemoteInstall.cmake",
    "cmake/HyRemoteDeploy.cmake",
    "cmake/HyRemoteConfig.cmake.in",
    "README.md",
    "SECURITY.md",
    "NOTICE.md",
    "CONTRIBUTING.md",
    "docs/release-package-manifest.md",
    "docs/input-model.md",
    "docs/known-limitations.md",
    "docs/compatibility.md",
    "docs/v1-api-stability.md",
    "docs/security.md",
    "docs/security-model.md",
    "docs/versioning.md",
    "docs/dependency-policy.md",
    "docs/releases/",
    "docs/internal/repository-layout.md",
    "docs/internal/release-candidate-checklist.md",
    "docs/internal/git-flow-release.md",
    "docs/internal/v1-ga-acceptance.md",
    "docs/internal/v1-physical-acceptance.md",
    "docs/internal/development-roadmap.md",
)

READINESS_TEST_PREFIX = "hyremote-release-readiness-"
# Exact registered names after MERGE_CASES; the family exclusion is intentional.
# The QPA source-fixture test is registered only if that capability is present.
READINESS_TEST_IDENTITIES = (
    "hyremote-release-readiness-facts-layout",
    "hyremote-release-readiness-product-claims",
    "hyremote-release-readiness-deploy-helper-contract",
    "hyremote-release-readiness-source-qpa-authority",
)

# The exact-candidate product fit drives the production transport through a standard RFB viewer (Pillow + vncdotool).
# That viewer is candidate test tooling rather than a product or development dependency, so the test is candidate
# acceptance evidence instead of a regression: an ordinary fast pull request does not run it, the change that touches
# the product-fit lane itself does - which is how the candidate-preparation pull request proves the wiring really
# executes - and the exact-candidate full gate requires it unconditionally.
RFB_PRODUCT_FIT_TEST = "hyremote-v01-rfb-product-fit$"
RFB_PRODUCT_FIT_PREFIXES = ("src/integrations/cpp/tests/",)

# HyRemoteTool's standard-viewer product fit is the same class of exact-candidate evidence. Ordinary
# feature PRs do not acquire Pillow/vncdotool merely because Tool product code changed; the wiring/script
# PR itself and FULL_GATE execute it fail-closed.
# Installed Tool is T4 evidence, independent from the expensive viewer product-fit.
TOOL_INSTALLED_TEST = "hyremote-tool-installed-diagnostic$"
TOOL_INSTALLED_PREFIXES = (
    "tools/hyremote-tool/",
    # Direct shared Tool sources and parent registration also need to build Tool.
    "examples/hyremotebranding.",
    "tools/CMakeLists.txt",
    "logo/hyremote-branding.qrc",
    "logo/huayan-logo-single.png",
    "cmake/HyRemoteInstall.cmake",
    "cmake/HyRemoteDeploy.cmake",
    "tests/release-readiness/run_release_evidence.cmake",
    ".github/scripts/resolve-ci-scope.py",
    ".github/workflows/ci.yml",
)
TOOL_PRODUCT_FIT_TEST = "hyremote-tool-product-fit$"
TOOL_PRODUCT_FIT_PREFIXES = (
    ".github/scripts/resolve-ci-scope.py",
    ".github/workflows/ci.yml",
    "tools/hyremote-tool/CMakeLists.txt",
    "tools/hyremote-tool/hyrfbclient.cpp",
    "tools/hyremote-tool/hytestrfbclient.cpp",
)

# Release-authority surfaces that need no Qt SDK, no Windows runner and no product build: they are CMake policy and
# selection scripts over the repository itself. They run in a lightweight governance job, and they must not drag the
# product matrix along just to execute a policy script.
# Exactly these prose governance documents have no compiled product impact. Paths outside
# this narrow whitelist (including new files under tests/) continue to fail closed.
# They do need the Qt-free grouped repository/documentation facts gate.
PROSE_ONLY_GOVERNANCE_PATHS = (
    "AGENTS.md",
    "CONTRIBUTING.md",
    "tests/TEST_CATALOG.md",
    "tests/EXECUTION_MANUAL.md",
)

# A script-discipline guard runs in the Qt-free facts-layout governance group.
# Any PR that adds/moves an executable script, touches the project asset rules,
# or edits the guard/its registration must execute that group. This is additive:
# it only ever turns governance on, never off, and does not change product lanes.
SCRIPT_DISCIPLINE_SUFFIXES = (".py", ".ps1", ".cmd", ".bat", ".sh")
SCRIPT_DISCIPLINE_PREFIXES = (
    ".codebuddy/",
    "tests/release-readiness/check_script_discipline.cmake",
    "tests/release-readiness/run_grouped_checks.cmake",
)

GOVERNANCE_PREFIXES = (
    *PROSE_ONLY_GOVERNANCE_PATHS,
    *SCRIPT_DISCIPLINE_PREFIXES,
    ".github/release/",
    ".github/workflows/git-flow-policy.yml",
    "tests/release-readiness/release_scope.cmake",
    "tests/release-readiness/check_release_authority_policy.cmake",
    # A01/E01: the exact-cell matrix guard reads three documents, so a change to any of them has to execute it.
    # It is CMake policy over tracked text with no Qt SDK and no product build, which is what this lane is for.
    "tests/release-readiness/check_compatibility_cells.cmake",
    "docs/compatibility.md",
    "docs/en/compatibility.md",
    "docs/internal/windows-qt-lts-route-matrix-2026-10-24.md",
    # E02/#602: the reconciliation ledger must be executed whenever it, or the machine list it accounts for,
    # changes. The manifest itself is already a governance input.
    "tests/release-readiness/check_ga_scope_reconciliation.cmake",
    "docs/internal/v1-ga-scope-reconciliation-2026-10-28.md",
)

# These scripts, listed exactly, are excluded from product selection even though they live under a directory whose
# other contents are product-relevant: a change to the selector, the authority policy or the cell-matrix guard is
# governance.
GOVERNANCE_ONLY_PATHS = (
    *PROSE_ONLY_GOVERNANCE_PATHS,
    # The Git Flow topology job executes this validator and its self-test; it is not a Qt build input.
    ".github/scripts/release_correction.py",
    ".github/scripts/check_source_naming.py",
    "tests/release-readiness/release_scope.cmake",
    "tests/release-readiness/check_release_authority_policy.cmake",
    "tests/release-readiness/check_compatibility_cells.cmake",
    "tests/release-readiness/check_ga_scope_reconciliation.cmake",
)

# A name no exclusion is ever allowed to match. Any expression that matches it excludes every test, which would make
# the lane claim integration while executing nothing.
DANGEROUS_REGEX_PROBE = "hyremote-probe-name-that-no-exclusion-may-match"

# What the Qt 5.15.2 lane physically cannot see: it builds the C++/Widgets surface only (`--mode=cpp --no-examples`)
# on top of Core and the Shared Runtime. A change confined to these directories cannot alter that build, so paying for a
# Qt 5 download plus 50 tests buys no evidence. The set is deliberately stated as "unreachable", not "not QML": a new
# shared directory, a new cmake module or an unknown path defaults to selecting the lane, so a reduction can never
# silently drop a real impact.
QT5_UNREACHABLE_PREFIXES = (
    "src/integrations/qml/",
    "src/integrations/generic/",
    "src/integrations/qpa/",
    "tests/consumer-installed-qml/",
    "tests/consumer-installed-generic/",
    "tests/consumer-installed-qpa/",
    "examples/",
    "logo/",
    "docs/",
)

# Exact workbench files enter target_sources/QML_FILES only in the Qt 6 branch of tools/hyremote-tool/CMakeLists.txt.
# Keep shared Tool sources, build wiring and unknown files out of this allowlist so they still select Qt 5.
QT6_ONLY_TOOL_FILES = {
    "tools/hyremote-tool/HyToolWorkbench.qml",
    "tools/hyremote-tool/hysdkinspector.cpp",
    "tools/hyremote-tool/hysdkinspector.h",
    "tools/hyremote-tool/hytoolworkbench.cpp",
    "tools/hyremote-tool/hytoolworkbench.h",
}

# VNC Authentication and the private-security surfaces behind it. The ordinary product matrix is security-off, so a
# green ordinary run is not evidence that these still build or pass: a diff that can invalidate this path has to make
# the product job request security explicitly. This is deliberately the narrow set of files that actually control
# VNC-auth capability and registration, not "everything under src/runtime/".
SECURITY_EVIDENCE_PATHS = (
    # The C++ facade keeps one security-sensitive contract after the VNC-auth tests moved to Runtime: its CMake
    # registration decides whether hytestremoteaccess.cpp sees the same private capability define as the Runtime.
    "src/integrations/cpp/tests/CMakeLists.txt",
    "src/integrations/cpp/tests/hytestremoteaccess.cpp",
    # Authenticated startup itself changes behavior under HYREMOTE_HAS_TRANSPORT_SECURITY, so changes here require
    # evidence from a build that actually compiled that branch.
    "src/runtime/src/hyaccessinstance.cpp",
    "src/runtime/tests/hytestvncauth.cpp",
    "src/runtime/tests/hytestrfbvncauthhandshake.cpp",
    "src/runtime/tests/CMakeLists.txt",
    "src/runtime/src/transport/hyvncauth.cpp",
    "src/runtime/src/transport/hyvncauth_p.h",
    "src/runtime/src/transport/hyrfbtransport.cpp",
    "src/runtime/src/transport/hyrfbtransport_p.h",
    "src/runtime/src/detail/hysecuritydescriptor.cpp",
    "src/runtime/src/detail/hysecuritydescriptor_p.h",
    "cmake/HyRemoteProjectOptions.cmake",
    # The one additional file source inspection proved directly controls the capability: under HYREMOTE_WITH_VNC this
    # file adds the RFB transport source to the Shared Runtime target and defines HYREMOTE_HAS_RFB_TRANSPORT, which is
    # the other half of the tests' HYREMOTE_WITH_VNC + HYREMOTE_TRANSPORT_SECURITY_AVAILABLE guard.
    "src/runtime/CMakeLists.txt",
    # The deployment closure of the transport security runtime. Source inspection: these four files decide whether a
    # security-enabled deploy carries the OpenSSL runtime the shared runtime loads (HyRemoteProjectOptions resolves it,
    # HyRemoteInstall packages it, HyRemoteConfig publishes it, HyRemoteDeploy emits it), so a diff here can only be
    # settled by a security-on run. The rest of cmake/ does not control the capability and is deliberately absent.
    "cmake/HyRemoteDeploy.cmake",
    "cmake/HyRemoteInstall.cmake",
    "cmake/HyRemoteConfig.cmake.in",
)


def exclusion_is_total(test_exclude: str) -> bool:
    """True when the exclusion expression would exclude every test, or cannot be compiled at all."""
    if not test_exclude:
        return False
    try:
        pattern = re.compile(test_exclude)
    except re.error:
        return True
    return pattern.search(DANGEROUS_REGEX_PROBE) is not None


def is_built_example_path(path: str) -> bool:
    """True when a path below examples/ or logo/ is something the build actually consumes."""
    if not path.startswith(EXAMPLE_SOURCE_ROOTS):
        return False
    name = path.rsplit("/", 1)[-1]
    return name in EXAMPLE_BUILD_NAMES or name.endswith(EXAMPLE_BUILD_SUFFIXES)


def is_test_only(changed: list[str]) -> bool:
    """True when a ready PR touches only the repository test tree.

    Test-only changes cannot alter the shipped product, so they do not need the
    full Windows+Linux product matrix. The Windows product lane still builds and
    runs the complete test set; the release/full gate always keeps both
    platforms. A CMake or workflow change is not test-only because it can change
    how the product is built.
    """
    return bool(changed) and all(path.startswith("tests/") for path in changed)


def lane_for(event: str, draft: bool) -> str:
    if event == "workflow_dispatch":
        return "FULL_GATE"
    if event == "push":
        return "POST_MERGE"
    if event == "pull_request":
        return "PR_DRAFT" if draft else "PR_FAST"
    return "UNKNOWN"


def decision_for(lane: str) -> str:
    """The one decision this lane can produce, as waited on by humans and agents (#380).

    ``PR_FAST`` is ``MERGE`` even when the diff selects no product capability: the decision describes what this CI
    run is for - the ready pull request's merge decision - not whether a Qt matrix starts. Everything that is not a
    ready-pull-request or an admitted full gate defaults to ``OBSERVE``, because nothing may wait on a lane whose
    purpose is unknown.
    """
    return {
        "PR_DRAFT": "OBSERVE",
        "PR_FAST": "MERGE",
        "POST_MERGE": "OBSERVE",
        "FULL_GATE": "CANDIDATE",
    }.get(lane, "OBSERVE")


def changed_paths(event: str, base: str, head: str) -> list[str]:
    if event == "pull_request":
        revision_range = f"{base}...{head}"
    elif event == "push":
        if not base or not head:
            raise ValueError("post-merge changed-path classification requires before and head SHAs")
        if set(base) == {"0"}:
            base = f"{head}~1"
        revision_range = f"{base}..{head}"
    else:
        # Explicit manual FULL_GATE selects every product capability regardless of diff.
        return []

    # A rename can affect both source and destination capabilities. Treat it as
    # a deletion plus an addition, and read literal paths instead of Git's
    # quoted representation for non-ASCII characters, tabs or newlines.
    paths = subprocess.check_output(
        ["git", "diff", "--name-only", "--no-renames", "-z", revision_range, "--"]
    )
    return [os.fsdecode(path) for path in paths.split(b"\0") if path]


def resolve(event: str, changed: list[str], draft: bool = False,
            legacy_dual_platform: bool = False) -> dict[str, str]:
    lane = lane_for(event, draft)
    full_gate = lane == "FULL_GATE"
    product_lane = lane in ("PR_FAST", "FULL_GATE", "POST_MERGE")
    test_only = product_lane and not full_gate and is_test_only(changed)
    if legacy_dual_platform and not full_gate:
        raise ValueError('legacy dual-platform qualification is only available on explicit FULL_GATE dispatch')
    # New Features, Windows-first RC/GA and ordinary PRs: Windows only. Explicit historical
    # v0.2.0.1 maintenance may still request the release-time Windows+Linux evidence contract.
    product_matrix = PRODUCT_MATRIX if legacy_dual_platform else [PRODUCT_MATRIX[1]]
    selected: set[str] = set()

    # The full gate is full by definition: every frontend and every piece of deploy evidence, regardless of a diff,
    # because its whole purpose is the complete **Windows** acceptance run.
    if full_gate:
        selected.update(PEERS)

    for path in changed:
        if path in GOVERNANCE_ONLY_PATHS:
            continue
        if path in COMMON_FILES or path.startswith(COMMON_PREFIXES):
            selected.update(PEERS)
            continue
        matched = False
        for peer, prefixes in FRONTEND_PREFIXES.items():
            if path.startswith(prefixes):
                selected.add(peer)
                matched = True
        if matched:
            continue
        if is_built_example_path(path):
            selected.update(PEERS)
        elif path.startswith("tools/hyremote-tool/"):
            # The companion client is built outside examples but still consumes
            # the product's wire behavior and Qt deployment. Keep its changes
            # on the ordinary product lane.
            selected.update(PEERS)
        elif path.startswith("tests/"):
            selected.update(PEERS)

    def evidence_for(prefixes: tuple[str, ...]) -> bool:
        return full_gate or any(
            path.startswith(COMMON_DEPLOY_PATHS + prefixes) for path in changed
        )

    generic_evidence = evidence_for(("src/integrations/generic/", "tests/consumer-installed-generic/"))
    qml_evidence = evidence_for(("src/integrations/qml/", "tests/consumer-installed-qml/"))
    qpa_evidence = evidence_for(("src/integrations/qpa/", "tests/consumer-installed-qpa/"))
    cpp_evidence = evidence_for((
        "src/integrations/cpp/", "tests/consumer-installed-sdk/", "tests/consumer-installed-cpp/",
    ))

    # The full gate always runs readiness. A ready pull request runs it only when the change can invalidate it.
    readiness_evidence = full_gate or any(
        path.startswith(READINESS_PREFIXES) for path in changed
    )

    # Candidate acceptance evidence rather than a regression.
    rfb_product_fit_evidence = full_gate or any(
        path.startswith(RFB_PRODUCT_FIT_PREFIXES) for path in changed
    )
    tool_product_fit_evidence = full_gate or any(
        path.startswith(TOOL_PRODUCT_FIT_PREFIXES) for path in changed
    )
    tool_installed_evidence = full_gate or any(
        path.startswith(TOOL_INSTALLED_PREFIXES) for path in changed
    )

    governance = full_gate or any(
        path.startswith(GOVERNANCE_PREFIXES)
        or path in GOVERNANCE_ONLY_PATHS
        or path.endswith(SCRIPT_DISCIPLINE_SUFFIXES)
        for path in changed
    )

    # Ordinary product CI builds with security off, so the VNC-auth tests are never compiled by it and a green
    # ordinary run says nothing about them. This stays strictly path-driven: making the full gate security-on would
    # silently change the release/candidate security profile, which is separate release authority rather than
    # something a scope classifier may decide.
    security_evidence = any(path in SECURITY_EVIDENCE_PATHS for path in changed)

    ordered = [peer for peer in PEERS if peer in selected]
    integrations = ",".join(ordered)
    # Only ready-PR and explicitly dispatched FULL_GATE runs subscribe to CI.
    product = bool(ordered) and product_lane

    # The Qt 5 lane is required only when the diff can reach the layer it builds. The full gate stays full by
    # definition, for the same reason as the frontend selection above.
    qt5_scope = bool(ordered) and (
        full_gate or any(
            path not in QT6_ONLY_TOOL_FILES
            and not path.startswith(QT5_UNREACHABLE_PREFIXES)
            # A known governance-only prose file must not widen a mixed PR.
            # Keep the existing behavior for prose with readiness consumers.
            and not (path in PROSE_ONLY_GOVERNANCE_PATHS and not path.startswith(READINESS_PREFIXES))
            for path in changed
        )
    )

    # Fast pull requests keep runtime/product correctness tests but move clean SDK/deploy sub-builds to the PRs
    # that can affect those contracts.
    excluded = [] if readiness_evidence else [READINESS_TEST_PREFIX]
    if not generic_evidence:
        excluded.append("hyremote-generic-installed-consumers$")
    if not cpp_evidence:
        excluded.append("hyremote-cpp-installed-consumers$")
    if not qml_evidence:
        excluded.append("hyremote-qml-deploy-helper-")
        excluded.append("hyremote-qml-installed-consumer$")
    if not qpa_evidence:
        excluded.append("hyremote-qpa-deploy-helper-")
        excluded.append("hyremote-qpa-installed-product-fit$")
    if not rfb_product_fit_evidence:
        excluded.append(RFB_PRODUCT_FIT_TEST)
    if not tool_product_fit_evidence:
        excluded.append(TOOL_PRODUCT_FIT_TEST)
    if not tool_installed_evidence:
        excluded.append(TOOL_INSTALLED_TEST)
    # An empty exclusion must stay empty. Building "^(" + "|".join([]) + ")" produced "^()", which matches every
    # test name: CTest then excluded everything, reported success, and a lane that promised full integration
    # executed nothing. That is a false green, not a formatting detail. A lane that runs no product job has no
    # exclusion to report at all, so it reports none rather than a meaningless expression.
    test_exclude = "^(" + "|".join(excluded) + ")" if (excluded and product) else ""

    return {
        "lane": lane,
        "decision": decision_for(lane),
        "test_only": "true" if test_only else "false",
        "product_matrix": json.dumps(product_matrix, separators=(",", ":")),
        "product": "true" if product else "false",
        "qt5_scope": "true" if (qt5_scope and product) else "false",
        "integrations": integrations if product else "",
        "qpa": "true" if ("qpa" in selected and product) else "false",
        "qml": "true" if ("qml" in selected and product) else "false",
        "cpp": "true" if ("cpp" in selected and product) else "false",
        "generic_evidence": "true" if (generic_evidence and product) else "false",
        "cpp_evidence": "true" if (cpp_evidence and product) else "false",
        "qml_evidence": "true" if (qml_evidence and product) else "false",
        "qpa_evidence": "true" if (qpa_evidence and product) else "false",
        "readiness_evidence": "true" if readiness_evidence else "false",
        "rfb_product_fit_evidence": "true" if (rfb_product_fit_evidence and product) else "false",
        "tool_product_fit_evidence": "true" if (tool_product_fit_evidence and product) else "false",
        "tool_installed_evidence": "true" if (tool_installed_evidence and product) else "false",
        "governance": "true" if governance else "false",
        "security_evidence": "true" if (security_evidence and product) else "false",
        "test_exclude": test_exclude,
    }


def self_test() -> int:
    # A renamed grouped identity must never escape the PR-fast readiness exclusion.
    for readiness_name in READINESS_TEST_IDENTITIES:
        if not readiness_name.startswith(READINESS_TEST_PREFIX):
            print(f"CASE FAILED: readiness gate escapes the prefix: {readiness_name}")
            return 1

    failures = 0

    cases = [
        # Docs-only develop merges and historical draft PRs do not run Qt product checks.
        ("draft product PR runs no product job", "pull_request", ["src/runtime/runtime.cpp"], True,
         {"lane": "PR_DRAFT", "product": "false", "integrations": ""}),
        ("draft governance PR runs no product job", "pull_request", ["README.md"], True,
         {"lane": "PR_DRAFT", "product": "false"}),
        ("develop docs merge skips Qt", "push", ["docs/proposals/notes.md"], False,
         {"lane": "POST_MERGE", "product": "false", "integrations": "", "test_exclude": ""}),
        ("develop docs merge does not need deploy evidence", "push", ["docs/proposals/notes.md"], False,
         {"generic_evidence": "false", "cpp_evidence": "false", "qml_evidence": "false", "qpa_evidence": "false"}),
        ("develop source merge starts Qt", "push", ["src/runtime/session.cpp"], False,
         {"lane": "POST_MERGE", "product": "true", "integrations": "cpp,qml,generic,qpa"}),
        ("manual dispatch is the full gate", "workflow_dispatch", [], False,
         {"lane": "FULL_GATE", "product": "true", "integrations": "cpp,qml,generic,qpa"}),
        ("full gate runs all evidence", "workflow_dispatch", [], False,
         {"generic_evidence": "true", "cpp_evidence": "true", "qml_evidence": "true", "qpa_evidence": "true",
          "readiness_evidence": "true", "test_exclude": ""}),
        # Example documentation is documentation; example build inputs are product inputs.
        ("examples README does not select product", "pull_request", ["examples/README.md"], False,
         {"product": "false", "integrations": ""}),
        ("learning example README does not select product", "pull_request",
         ["examples/learning/01-widgets-cpp/README.md"], False, {"product": "false"}),
        ("example source file selects product", "pull_request",
         ["examples/learning/01-widgets-cpp/main.cpp"], False, {"product": "true"}),
        ("example build file selects product", "pull_request",
         ["examples/learning/02-quick-cpp/CMakeLists.txt"], False, {"product": "true"}),
        ("logo resource selects product", "pull_request", ["logo/hyremote-branding.qrc"], False,
         {"product": "true"}),
        ("logo documentation does not select product", "pull_request", ["logo/README.md"], False,
         {"product": "false"}),
        ("source naming audit is governance, not product", "pull_request",
         [".github/scripts/check_source_naming.py"], False,
         {"governance": "true", "product": "false", "qt5_scope": "false"}),
        ("source naming plus product change still selects product", "pull_request",
         [".github/scripts/check_source_naming.py", "src/runtime/src/hyaccessinstance.cpp"], False,
         {"governance": "true", "product": "true", "qt5_scope": "true"}),
        # Release authority is governance: no Qt SDK, no Windows runner, no product matrix.
        ("release correction validator is governance only", "pull_request",
         [".github/scripts/release_correction.py"], False,
         {"governance": "true", "product": "false", "qt5_scope": "false"}),
        ("release correction plus runtime remains product", "pull_request",
         [".github/scripts/release_correction.py", "src/runtime/src/hyaccessinstance.cpp"], False,
         {"governance": "true", "product": "true", "qt5_scope": "true"}),
        ("release authority is governance, not product", "pull_request",
         [".github/release/release-trains.json"], False,
         {"governance": "true", "product": "false"}),
        ("release scope selector is governance, not product", "pull_request",
         ["tests/release-readiness/release_scope.cmake"], False,
         {"governance": "true", "product": "false"}),
        ("authority policy gate is governance, not product", "pull_request",
         ["tests/release-readiness/check_release_authority_policy.cmake"], False,
         {"governance": "true", "product": "false"}),
        ("release policy workflow is governance", "pull_request",
         [".github/workflows/git-flow-policy.yml"], False, {"governance": "true"}),
        # A01/E01: every document the exact-cell matrix guard reads must execute it, in a lane with no Qt.
        ("compatibility matrix is governance, not product", "pull_request",
         ["docs/compatibility.md"], False, {"governance": "true", "product": "false"}),
        ("english compatibility matrix is governance, not product", "pull_request",
         ["docs/en/compatibility.md"], False, {"governance": "true", "product": "false"}),
        ("internal route matrix is governance, not product", "pull_request",
         ["docs/internal/windows-qt-lts-route-matrix-2026-10-24.md"], False,
         {"governance": "true", "product": "false"}),
        ("compatibility cell guard is governance, not product", "pull_request",
         ["tests/release-readiness/check_compatibility_cells.cmake"], False,
         {"governance": "true", "product": "false"}),
        ("GA scope ledger is governance, not product", "pull_request",
         ["docs/internal/v1-ga-scope-reconciliation-2026-10-28.md"], False,
         {"governance": "true", "product": "false"}),
        ("GA scope guard is governance, not product", "pull_request",
         ["tests/release-readiness/check_ga_scope_reconciliation.cmake"], False,
         {"governance": "true", "product": "false"}),
        # Ready product pull requests are classified by the real diff (#244 stays intact).
        ("ready runtime PR builds every capability", "pull_request", ["src/runtime/runtime.cpp"], False,
         {"lane": "PR_FAST", "product": "true", "integrations": "cpp,qml,generic,qpa"}),
        ("ready cpp PR builds the cpp capability", "pull_request",
         ["src/integrations/cpp/cpp_remote_access.cpp"], False, {"product": "true"}),
        # #393 TS-1: the Qt 5 lane builds C++/Widgets only, so a QML/QPA/Generic-only or example/logo-only product diff
        # must not select it - while any shared Runtime/Core/cmake path must.
        ("qml-only PR skips the Qt5 lane", "pull_request", ["src/integrations/qml/QmlRemoteAccess.cpp"], False,
         {"product": "true", "qt5_scope": "false"}),
        ("qpa-only PR skips the Qt5 lane", "pull_request", ["src/integrations/qpa/hyqpaconfig.cpp"], False,
         {"product": "true", "qt5_scope": "false"}),
        ("example-only PR skips the Qt5 lane", "pull_request", ["examples/learning/01-widgets-cpp/main.cpp"], False,
         {"product": "true", "qt5_scope": "false"}),
        ("brand asset PR selects no Qt lane", "pull_request", ["logo/hyremote-app.ico"], False,
         {"product": "false", "qt5_scope": "false"}),
        ("Qt6 Workbench sources skip Qt5, keep Qt6 and installed Tool evidence", "pull_request",
         ["tools/hyremote-tool/HyToolWorkbench.qml", "tools/hyremote-tool/hysdkinspector.cpp",
          "tools/hyremote-tool/hysdkinspector.h", "tools/hyremote-tool/hytoolworkbench.cpp",
          "tools/hyremote-tool/hytoolworkbench.h"], False,
         {"product": "true", "qt5_scope": "false", "tool_installed_evidence": "true"}),
        ("mixed Workbench and shared Tool source keeps Qt5", "pull_request",
         ["tools/hyremote-tool/hytoolworkbench.cpp", "tools/hyremote-tool/main.cpp"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("unknown Tool file keeps Qt5", "pull_request", ["tools/hyremote-tool/new-tool-code.cpp"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("moving a shared Tool source into Workbench keeps Qt5 and installed Tool evidence", "pull_request",
         ["tools/hyremote-tool/hytoolworkbench.cpp", "tools/hyremote-tool/hycommon.cpp"], False,
         {"product": "true", "qt5_scope": "true", "tool_installed_evidence": "true"}),
        ("non-ASCII QML path keeps QML and installed QML evidence, not Qt5", "pull_request",
         ["src/integrations/qml/采集.qml"], False,
         {"product": "true", "qt5_scope": "false", "integrations": "qml", "qml_evidence": "true"}),
        ("Qt6 Workbench plus policy-only prose keeps governance but skips Qt5", "pull_request",
         ["tools/hyremote-tool/HyToolWorkbench.qml", "AGENTS.md", "tests/EXECUTION_MANUAL.md"], False,
         {"product": "true", "qt5_scope": "false", "tool_installed_evidence": "true", "governance": "true"}),
        ("Qt6 Workbench plus readiness prose retains existing Qt5 qualification", "pull_request",
         ["tools/hyremote-tool/HyToolWorkbench.qml", "CONTRIBUTING.md"], False,
         {"product": "true", "qt5_scope": "true", "readiness_evidence": "true", "governance": "true"}),
        ("shared runtime PR keeps the Qt5 lane", "pull_request", ["src/runtime/src/detail/hyhostpaths.cpp"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("cmake PR keeps the Qt5 lane", "pull_request", ["cmake/HyRemoteBuild.cmake"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("core PR keeps the Qt5 lane", "pull_request", ["src/core/src/storage.cpp"], False,
         {"product": "true", "qt5_scope": "true"}),
        # #393: a four-document governance PR previously spent 223s Qt5 + 267s Qt6 just because two
        # Markdown files live under tests/. The no-Qt governance job now runs the facts/layout group.
        ("test catalog documentation is governance only", "pull_request", ["tests/TEST_CATALOG.md"], False,
         {"product": "false", "qt5_scope": "false", "governance": "true"}),
        ("execution manual documentation is governance only", "pull_request", ["tests/EXECUTION_MANUAL.md"], False,
         {"product": "false", "governance": "true"}),
        ("agent manual is governance only", "pull_request", ["AGENTS.md"], False,
         {"product": "false", "governance": "true"}),
        ("contributing instructions run Qt-free fact gates", "pull_request", ["CONTRIBUTING.md"], False,
         {"product": "false", "governance": "true", "readiness_evidence": "true"}),
        ("four prose files do not start Qt5/Qt6", "pull_request",
         ["AGENTS.md", "CONTRIBUTING.md", "tests/TEST_CATALOG.md", "tests/EXECUTION_MANUAL.md"], False,
         {"product": "false", "qt5_scope": "false", "governance": "true"}),
        ("mixed prose and runtime code still runs both Qt lanes", "pull_request",
         ["tests/TEST_CATALOG.md", "src/runtime/src/hyaccessinstance.cpp"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("new unknown test README fails closed", "pull_request", ["tests/new-area/README.md"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("CMake test harness cannot skip Qt", "pull_request", ["tests/release-readiness/run_grouped_checks.cmake"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("runtime test source cannot skip Qt", "pull_request", ["src/runtime/tests/hytestwatermarkpolicy.cpp"], False,
         {"product": "true", "qt5_scope": "true"}),
        ("unrelated docs keep the fast lane", "pull_request", ["docs/proposals/notes.md"], False,
         {"lane": "PR_FAST", "product": "false"}),
        # Script discipline: any executable-script change (including a new one
        # under tmp/) and any project-asset/guard change must run the Qt-free
        # governance group. Product lanes are unchanged by this additive rule.
        ("new script runs the script-discipline governance lane", "pull_request",
         ["tools/perf/new_probe.py"], False, {"governance": "true", "product": "false"}),
        ("stray tmp script runs the script-discipline governance lane", "pull_request",
         ["tmp/sem/observer.py"], False, {"governance": "true"}),
        ("project asset change runs the governance lane", "pull_request",
         [".codebuddy/rules/session-anchor.md"], False, {"governance": "true", "product": "false"}),
        ("guard registration change runs the governance lane", "pull_request",
         ["tests/release-readiness/run_grouped_checks.cmake"], False, {"governance": "true"}),
        # Readiness-consumed surfaces must execute readiness.
        ("release package manifest runs readiness", "pull_request", ["docs/release-package-manifest.md"], False,
         {"readiness_evidence": "true"}),
        ("input model runs readiness", "pull_request", ["docs/input-model.md"], False,
         {"readiness_evidence": "true"}),
        ("readiness gate change runs readiness", "pull_request",
         ["tests/release-readiness/check_release_metadata.cmake"], False, {"readiness_evidence": "true"}),
        ("release authority change runs readiness", "pull_request", [".github/release/release-trains.json"], False,
         {"readiness_evidence": "true"}),
        ("install authority change runs readiness", "pull_request", ["cmake/HyRemoteInstall.cmake"], False,
         {"readiness_evidence": "true"}),
        ("Linux host dependency authority runs every deploy family", "pull_request",
         [".github/scripts/install-linux-qt-desktop-deps.sh"], False,
         {"generic_evidence": "true", "cpp_evidence": "true", "qml_evidence": "true", "qpa_evidence": "true"}),
        # A PR that reaches every integration evidence contract is full integration for that run, so it excludes no
        # integration sub-build - an empty exclusion survives as an empty exclusion. The candidate-only product fit is
        # the single named exception and is asserted separately below.
        ("full-integration PR excludes no integration sub-build", "pull_request",
         ["src/integrations/cpp/cpp_remote_access.cpp",
          "src/integrations/qml/qml_remote_access.cpp",
          "src/integrations/generic/generic_plugin.cpp",
          "src/integrations/qpa/qpa_platform.cpp",
          "tests/release-readiness/run_release_evidence.cmake"], False, {"readiness_evidence": "true"}),
        # The ordinary product matrix is security-off, so a diff that can invalidate the VNC-auth/private-security
        # path has to make the product job request security explicitly. A green security-off run is not evidence for
        # tests it never compiled.
        ("vnc auth primitive test requests security evidence", "pull_request",
         ["src/runtime/tests/hytestvncauth.cpp"], False, {"security_evidence": "true", "product": "true"}),
        ("vnc auth handshake test requests security evidence", "pull_request",
         ["src/runtime/tests/hytestrfbvncauthhandshake.cpp"], False, {"security_evidence": "true"}),
        ("runtime test registration requests security evidence", "pull_request",
         ["src/runtime/tests/CMakeLists.txt"], False, {"security_evidence": "true"}),
        ("vnc auth implementation requests security evidence", "pull_request",
         ["src/runtime/src/transport/hyvncauth.cpp"], False, {"security_evidence": "true"}),
        ("vnc auth header requests security evidence", "pull_request",
         ["src/runtime/src/transport/hyvncauth_p.h"], False, {"security_evidence": "true"}),
        ("rfb transport implementation requests security evidence", "pull_request",
         ["src/runtime/src/transport/hyrfbtransport.cpp"], False, {"security_evidence": "true"}),
        ("rfb transport header requests security evidence", "pull_request",
         ["src/runtime/src/transport/hyrfbtransport_p.h"], False, {"security_evidence": "true"}),
        ("security descriptor source requests security evidence", "pull_request",
         ["src/runtime/src/detail/hysecuritydescriptor.cpp"], False, {"security_evidence": "true"}),
        ("security descriptor header requests security evidence", "pull_request",
         ["src/runtime/src/detail/hysecuritydescriptor_p.h"], False, {"security_evidence": "true"}),
        ("transport security option requests security evidence", "pull_request",
         ["cmake/HyRemoteProjectOptions.cmake"], False, {"security_evidence": "true"}),
        ("runtime vnc capability registration requests security evidence", "pull_request",
         ["src/runtime/CMakeLists.txt"], False, {"security_evidence": "true"}),
        ("cpp facade test registration requests security evidence", "pull_request",
         ["src/integrations/cpp/tests/CMakeLists.txt"], False, {"security_evidence": "true"}),
        ("cpp facade capability contract requests security evidence", "pull_request",
         ["src/integrations/cpp/tests/hytestremoteaccess.cpp"], False, {"security_evidence": "true"}),
        ("authenticated startup branch requests security evidence", "pull_request",
         ["src/runtime/src/hyaccessinstance.cpp"], False, {"security_evidence": "true"}),
        # ... and nothing beyond that narrow set pays the security-on cost.
        ("unrelated runtime source requests no security evidence", "pull_request",
         ["src/runtime/runtime.cpp"], False, {"security_evidence": "false", "product": "true"}),
        ("unrelated runtime test requests no security evidence", "pull_request",
         ["src/runtime/tests/hytestsecuritydescriptor.cpp"], False, {"security_evidence": "false"}),
        ("documentation-only change requests no security evidence", "pull_request",
         ["docs/proposals/notes.md"], False, {"security_evidence": "false"}),
        ("draft security PR requests no security evidence", "pull_request",
         ["src/runtime/tests/hytestvncauth.cpp"], True,
         {"security_evidence": "false", "product": "false"}),
        ("docs-only merge requests no security evidence", "push", ["docs/proposals/notes.md"], False, {"security_evidence": "false"}),
        # The full gate must not silently become security-on: exact release/candidate security profile selection is
        # separate release authority, and this slice only binds affected-PR hosted evidence.
        ("full gate does not silently become security-on", "workflow_dispatch", [], False,
         {"security_evidence": "false", "lane": "FULL_GATE", "product": "true"}),
        # Decision classes (#380): what a run may be waited on for. A ready pull request is MERGE even when its diff
        # selects no product capability, because the decision describes the run's purpose, not the matrix size.
        ("draft product PR decides OBSERVE", "pull_request", ["src/runtime/runtime.cpp"], True,
         {"decision": "OBSERVE"}),
        ("ready docs-only PR decides MERGE without a product matrix", "pull_request",
         ["docs/proposals/notes.md"], False, {"decision": "MERGE", "product": "false"}),
        ("ready governance-only PR decides MERGE", "pull_request",
         [".github/release/release-trains.json"], False, {"decision": "MERGE", "product": "false"}),
        ("ready affected-product PR decides MERGE", "pull_request", ["src/runtime/runtime.cpp"], False,
         {"decision": "MERGE", "product": "true"}),
        ("develop push decides OBSERVE", "push", ["src/runtime/session.cpp"], False, {"decision": "OBSERVE"}),
        ("admitted full gate decides CANDIDATE", "workflow_dispatch", [], False, {"decision": "CANDIDATE"}),
    ]

    for description, event, changed, draft, expected in cases:
        resolved = resolve(event, changed, draft)
        for key, value in expected.items():
            if resolved[key] != value:
                print(f"CASE FAILED: {description}: {key}={resolved[key]!r}, expected {value!r}")
                failures += 1
        # A readiness case must really stop excluding the gates, not merely report true.
        if expected.get("readiness_evidence") == "true" and resolved["product"] == "true":
            if READINESS_TEST_PREFIX in resolved["test_exclude"]:
                print(f"CASE FAILED: {description}: readiness still excluded from {resolved['test_exclude']!r}")
                failures += 1
        if expected.get("readiness_evidence") == "false" and resolved["product"] == "true":
            if READINESS_TEST_PREFIX not in resolved["test_exclude"]:
                print(f"CASE FAILED: {description}: fast lane lost the readiness exclusion")
                failures += 1

    # The fast lane must still move the expensive clean consumer sub-builds to the PRs that can affect them.
    fast = resolve("pull_request", ["src/core/session/session.cpp"])
    if READINESS_TEST_PREFIX in fast["test_exclude"] and "hyremote-generic-installed-consumers$" not in fast["test_exclude"]:
        print("CASE FAILED: fast lane must still exclude unrelated clean-consumer sub-builds")
        failures += 1
    for expected in ("hyremote-generic-installed-consumers$", "hyremote-cpp-installed-consumers$",
                     "hyremote-qml-deploy-helper-", "hyremote-qpa-deploy-helper-"):
        if expected not in fast["test_exclude"]:
            print(f"CASE FAILED: fast PR must exclude the sub-build it cannot affect: {expected}")
            failures += 1
    # The fast lane keeps the runtime/product tests it can affect.
    cpp_only = resolve("pull_request", ["src/integrations/cpp/cpp_remote_access.cpp"])
    if "hyremote-cpp-installed-consumers$" in cpp_only["test_exclude"]:
        print("CASE FAILED: a C++ PR must keep its own clean consumer evidence")
        failures += 1

    # The candidate product fit is candidate acceptance evidence: the exact-candidate full gate requires it, the change
    # that touches its own lane runs it - which is how the candidate-preparation pull request proves the wiring - and
    # an ordinary pull request excludes it, including one that reaches every other evidence contract.
    full_integration_pr = resolve("pull_request", [
        "src/integrations/cpp/cpp_remote_access.cpp",
        "src/integrations/qml/qml_remote_access.cpp",
        "src/integrations/generic/generic_plugin.cpp",
        "src/integrations/qpa/qpa_platform.cpp",
        "tests/release-readiness/run_release_evidence.cmake",
    ])
    if "hyremote-cpp-installed-consumers$" in full_integration_pr["test_exclude"]:
        print("CASE FAILED: a full-integration PR must not exclude its own clean consumer evidence")
        failures += 1
    for description, event, changed, expected_excluded in (
            ("the candidate product-fit lane change runs it", "pull_request",
             ["src/integrations/cpp/tests/rfb_product_fit.py"], False),
            ("an ordinary pull request excludes it", "pull_request", ["src/core/session/session.cpp"], True),
            ("a full-integration pull request still excludes it", "pull_request",
             ["src/integrations/cpp/cpp_remote_access.cpp",
              "src/integrations/generic/generic_plugin.cpp",
              "tests/release-readiness/run_release_evidence.cmake"], True),
            ("the full gate requires it", "workflow_dispatch", [], False)):
        resolved = resolve(event, changed)
        excluded_now = RFB_PRODUCT_FIT_TEST in resolved["test_exclude"]
        if excluded_now != expected_excluded:
            print(f"CASE FAILED: {description}: test_exclude={resolved['test_exclude']!r}")
            failures += 1

    for description, event, changed, expected_excluded in (
            ("the Tool product-fit wiring change runs it", "pull_request",
             ["tools/hyremote-tool/hytestrfbclient.cpp"], False),
            ("CI workflow wiring runs Tool product fit", "pull_request",
             [".github/workflows/ci.yml"], False),
            ("CI scope classifier wiring runs Tool product fit", "pull_request",
             [".github/scripts/resolve-ci-scope.py"], False),
            ("Tool client contract runs Tool product fit", "pull_request",
             ["tools/hyremote-tool/hyrfbclient.cpp"], False),
            ("an ordinary Tool implementation PR still excludes it", "pull_request",
             ["tools/hyremote-tool/main.cpp"], True),
            ("an unrelated pull request excludes Tool product fit", "pull_request",
             ["src/core/session/session.cpp"], True),
            ("the full gate requires Tool product fit", "workflow_dispatch", [], False)):
        resolved = resolve(event, changed)
        excluded_now = TOOL_PRODUCT_FIT_TEST in resolved["test_exclude"]
        if excluded_now != expected_excluded:
            print(f"CASE FAILED: {description}: test_exclude={resolved['test_exclude']!r}")
            failures += 1

    # The build-tree viewer fit and installed Tool are separately selected.
    for description, event, changed, should_run in (
            ("Tool main selects installed execution", "pull_request",
             ["tools/hyremote-tool/main.cpp"], True),
            ("Tool registration selects installed execution", "pull_request",
             ["tools/hyremote-tool/CMakeLists.txt"], True),
            ("Tool shared branding source selects installed execution", "pull_request",
             ["examples/hyremotebranding.cpp"], True),
            ("Tool shared branding header selects installed execution", "pull_request",
             ["examples/hyremotebranding.h"], True),
            ("Tool canonical logo qrc selects installed execution", "pull_request",
             ["logo/hyremote-branding.qrc"], True),
            ("Tool canonical logo image selects installed execution", "pull_request",
             ["logo/huayan-logo-single.png"], True),
            ("parent tools registration selects installed execution", "pull_request",
             ["tools/CMakeLists.txt"], True),
            ("deploy change selects installed Tool", "pull_request",
             ["cmake/HyRemoteDeploy.cmake"], True),
            ("runner change selects installed Tool", "pull_request",
             ["tests/release-readiness/run_release_evidence.cmake"], True),
            ("unrelated core change excludes Tool", "pull_request",
             ["src/core/session/session.cpp"], False),
            ("full gate selects installed Tool", "workflow_dispatch", [], True)):
        resolved = resolve(event, changed)
        if (TOOL_INSTALLED_TEST not in resolved["test_exclude"]) != should_run:
            print(f"CASE FAILED: {description}: test_exclude={resolved['test_exclude']!r}")
            failures += 1

    # Whatever the lane, an exclusion must never be able to exclude everything: "^()" is the shape that turned a
    # full-integration lane into a no-op, and any other total expression would be just as dishonest. This is a real
    # match test against a name no exclusion may ever match, not a string comparison of the expression.
    for description, event, changed, draft in (
            ("docs-only develop merge", "push", ["docs/proposals/notes.md"], False),
            ("full gate", "workflow_dispatch", [], False),
            ("fast PR", "pull_request", ["src/core/session/session.cpp"], False),
            ("documentation PR", "pull_request", ["docs/proposals/notes.md"], False),
            ("draft product PR", "pull_request", ["src/runtime/runtime.cpp"], True)):
        resolved = resolve(event, changed, draft)
        if exclusion_is_total(resolved["test_exclude"]):
            print(f"CASE FAILED: {description} produced an exclusion that matches every test: "
                  f"{resolved['test_exclude']!r}")
            failures += 1

    # All ready PR and full-gate matrices contain only the mandatory Windows lane;
    # Linux is optional/manual and must never delay a Windows release (#563).
    for description, event, changed, draft, expected in (
            ("test-only ready PR", "pull_request", ["tests/TEST_CATALOG.md"], False, True),
            ("test code ready PR", "pull_request",
             ["tests/release-readiness/check_release_metadata.cmake"], False, True),
            ("test plus product change", "pull_request",
             ["tests/TEST_CATALOG.md", "src/core/session/session.cpp"], False, False),
            ("docs change", "pull_request", ["docs/proposals/notes.md"], False, False),
            ("test-only draft", "pull_request", ["tests/TEST_CATALOG.md"], True, False),
            ("full gate", "workflow_dispatch", [], False, False)):
        resolved = resolve(event, changed, draft)
        actual = resolved["test_only"] == "true"
        if actual != expected:
            print(f"CASE FAILED: {description}: test_only={resolved['test_only']!r}")
            failures += 1
        matrix = json.loads(resolved["product_matrix"])
        expected_platforms = 1
        if len(matrix) != expected_platforms:
            print(f"CASE FAILED: {description}: product_matrix has {len(matrix)} entries, "
                  f"expected {expected_platforms}")
            failures += 1
        if matrix and matrix[0].get("os") != "windows-2022":
            print(f"CASE FAILED: {description}: mandatory product lane must keep Windows, got {matrix[0].get('os')!r}")
            failures += 1

    # Historical maintenance may explicitly request both hosted platforms, never by default.
    legacy = resolve('workflow_dispatch', [], False, legacy_dual_platform=True)
    legacy_matrix = json.loads(legacy['product_matrix'])
    if len(legacy_matrix) != 2 or {cell['os'] for cell in legacy_matrix} != {'windows-2022', 'ubuntu-24.04'}:
        print('CASE FAILED: explicit legacy full gate must retain Windows+Linux evidence')
        failures += 1
    try:
        resolve('pull_request', ['src/core/session/session.cpp'], False, legacy_dual_platform=True)
        print('CASE FAILED: ordinary PR cannot opt into legacy release matrix')
        failures += 1
    except ValueError:
        pass

    # Ready PRs require Windows Qt for product changes; docs-only PRs do not imply product PASS.
    for affected in ("src/runtime/session.cpp", "cmake/HyRemoteBuild.cmake",
                     "src/integrations/qpa/qpa_platform.cpp"):
        result = resolve("pull_request", [affected])
        matrix = json.loads(result["product_matrix"])
        if result["product"] != "true" or len(matrix) != 1 or matrix[0]["os"] != "windows-2022":
            print(f"CASE FAILED: ready PR did not select Windows for {affected}")
            failures += 1
    docs_only = resolve("pull_request", ["docs/proposals/notes.md"])
    if docs_only["product"] != "false" or docs_only["decision"] != "MERGE":
        print("CASE FAILED: docs-only merge has incorrect decision/Qt scope")
        failures += 1

    # The whole lane -> decision map, asserted exhaustively: an unknown lane must stay OBSERVE so that nothing can
    # start waiting on a lane whose purpose is not defined.
    expected_decisions = {
        "PR_DRAFT": "OBSERVE", "PR_FAST": "MERGE", "POST_MERGE": "OBSERVE", "FULL_GATE": "CANDIDATE",
        "UNKNOWN": "OBSERVE",
    }
    for lane, expected in expected_decisions.items():
        actual = decision_for(lane)
        if actual != expected:
            print(f"CASE FAILED: decision map: lane={lane} decision={actual!r}, expected {expected!r}")
            failures += 1

    if failures:
        print(f"resolve-ci-scope self test: {failures} contradiction(s)")
        return 1
    print("resolve-ci-scope self test: PASS (draft and docs-only merge skip Qt, merged code uses Windows, "
          "one product platform, examples documentation selects no capability, release authority is governance, "
          "empty exclusions stay empty, no exclusion can match every test, fast lane preserved, readiness runs "
          "where it is consumed, the candidate-only product fit runs where it is required rather than by default, "
          "security-on evidence is selected only by the VNC-auth/private-security surfaces and never silently by "
          "the full gate, and the decision map is OBSERVE/MERGE/CANDIDATE with PR_FAST always a merge decision)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--event", default=os.environ.get("EVENT_NAME", ""))
    parser.add_argument("--base", default=os.environ.get("BASE_SHA", ""))
    parser.add_argument("--head", default=os.environ.get("HEAD_SHA", ""))
    parser.add_argument("--draft", default=os.environ.get("PR_IS_DRAFT", ""))
    parser.add_argument("--legacy-dual-platform", default=os.environ.get("LEGACY_DUAL_PLATFORM", "false"))
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return self_test()

    if not args.event:
        print("--event is required", file=sys.stderr)
        return 2

    draft = str(args.draft).strip().lower() in ("1", "true", "yes")
    legacy_dual = str(args.legacy_dual_platform).strip().lower() in ('true', '1', 'yes')
    outputs = resolve(args.event, changed_paths(args.event, args.base, args.head), draft,
                      legacy_dual_platform=legacy_dual)

    output_path = os.environ.get("GITHUB_OUTPUT")
    lines = [f"{key}={value}" for key, value in outputs.items()]
    if output_path:
        with open(output_path, "a", encoding="utf-8") as handle:
            handle.write("\n".join(lines) + "\n")
    for line in lines:
        print(line)

    summary_path = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary_path:
        product_scope = ("Qt product matrix (" + outputs["integrations"] + ")"
                         if outputs["product"] == "true" else "none - no hosted product validation required")
        with open(summary_path, "a", encoding="utf-8") as handle:
            handle.write("## CI scope\n\n")
            handle.write(f"- lane: {outputs['lane']}\n")
            handle.write(f"- decision: {outputs['decision']}\n")
            handle.write(f"- product scope: {product_scope}\n")
            handle.write(f"- selected capabilities: {outputs['integrations'] or 'none'}\n")
            handle.write(f"- Qt build: {'yes' if outputs['product'] == 'true' else 'no'}\n")
            handle.write("- build type: Release\n")
            handle.write(f"- Generic/C++/QML/QPA deploy evidence: {outputs['generic_evidence']}/"
                         f"{outputs['cpp_evidence']}/{outputs['qml_evidence']}/{outputs['qpa_evidence']}\n")
            handle.write(f"- release readiness: {outputs['readiness_evidence']}\n")
            handle.write(
                f"- candidate product-fit evidence (RFB/Tool): "
                f"{outputs['rfb_product_fit_evidence']}/{outputs['tool_product_fit_evidence']}\n"
            )
            handle.write(f"- installed Tool evidence: {outputs['tool_installed_evidence']}\n")
            handle.write(f"- release-authority governance: {outputs['governance']}\n")
            handle.write(f"- security-on evidence: {outputs['security_evidence']}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
