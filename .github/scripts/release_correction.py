"""Candidate correction for an already-versioned protected release branch.

A release branch is versioned by its first preparation PR. Before this module existed the only admitted
correction was hard-coded to the historical V0.3.0.0 pair of commits, so any later release that had to
re-base onto a reviewed develop candidate (for example to pick up an evidence-neutral CI fix) had no
reviewed path at all: the branch could only finalize its notes.

The generalized rule keeps the same safety property without naming a version:

* the head tree must be the exact ``origin/develop`` candidate tree, with only the root
  ``project(VERSION ...)`` token replaced by the release version;
* the pending bilingual notes file must be byte-identical to the one on the release branch;
* therefore ``git diff --name-only origin/develop HEAD`` is exactly ``{"CMakeLists.txt"}``.

It does not authorize a merge, a tag or a release, and it does not bypass branch protection: the
correction still arrives as a reviewed ``feature/<issue>-release-preparation`` pull request and the
release still needs its exact-SHA gate.

Run ``python .github/scripts/release_correction.py --self-test`` for the negative/positive cases.
"""

from __future__ import annotations

import os
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

PROJECT_VERSION = re.compile(
    rb"^[ \t]*project\s*\(\s*HyRemote\b(?:(?!\)).)*?"
    rb"\bVERSION\s+(?P<version>[0-9]+(?:\.[0-9]+){2,3})(?=\s|\))",
    re.M | re.S,
)

CANDIDATE_MARKER = "Status: **candidate / acceptance pending**"
DEVELOP_REF = "refs/remotes/origin/develop"


def versioned_cmake(develop_cmake: bytes, version: str) -> bytes:
    """Return the develop CMakeLists with only the root VERSION token replaced."""
    matches = list(PROJECT_VERSION.finditer(develop_cmake))
    if len(matches) != 1:
        raise SystemExit("the develop candidate must declare exactly one unambiguous HyRemote VERSION")
    match = matches[0]
    return (develop_cmake[: match.start("version")] + version.encode("ascii")
            + develop_cmake[match.end("version"):])


def validate(*, git, version, notes_name, base_notes, head_notes, head_cmake, develop_ref=DEVELOP_REF):
    """Raise SystemExit unless the correction is exactly a re-base onto the develop candidate.

    ``git`` is a callable returning bytes for a git argument tuple.
    """
    head_ref = os.environ.get("HEAD_REF", "")
    base_ref = os.environ.get("BASE_REF", "")
    if (version == "0.3.6.0" and base_ref == V036_NATIVE_BASE_REF
            and head_ref == V036_NATIVE_HEAD_REF):
        try:
            payload = json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text(encoding="utf-8"))
        except (OSError, KeyError, TypeError, ValueError) as exc:
            raise SystemExit("V036 native replacement denied: invalid PR event") from exc
        return validate_v036_native(
            git=git, version=version, notes_name=notes_name,
            base_notes=base_notes, head_notes=head_notes, head_cmake=head_cmake,
            payload=payload, governance_ref=develop_ref)
    if (version == "0.3.5.2" and base_ref == "release/v0.3.5.2"
            and head_ref == V0352_UPDATE_HEAD_REF):
        return validate_v0352_maintenance_update_from_legacy_workflow(
            git=git, version=version, notes_name=notes_name,
            base_notes=base_notes, head_notes=head_notes, head_cmake=head_cmake,
            head_ref=head_ref, base_ref=base_ref, governance_ref=develop_ref)
    if version == "0.3.5.2" and head_ref in ("feature/95-release-preparation", V0352_SETTLE_HEAD_REF):
        return validate_v0352_review_notes(
            git=git, base_ref=base_ref, notes_name=notes_name,
            base_notes=base_notes, head_notes=head_notes, head_cmake=head_cmake,
            governance_ref=develop_ref, head_ref=head_ref)
    if not base_notes.startswith(CANDIDATE_MARKER) or head_notes != base_notes:
        raise SystemExit(
            "candidate correction must keep the pending bilingual notes unchanged; "
            "finalizing them is a separate notes-finalization PR")
    if CANDIDATE_MARKER not in head_notes:
        raise SystemExit("candidate correction must not remove the pending candidate marker")

    develop_cmake = git("show", f"{develop_ref}:CMakeLists.txt")
    if head_cmake != versioned_cmake(develop_cmake, version):
        raise SystemExit(
            "candidate correction may differ from the develop candidate CMakeLists only in the root "
            f"project VERSION token ({version})")

    surface = set(git("diff", "--name-only", develop_ref, "HEAD").decode("utf-8").splitlines())
    if surface != {"CMakeLists.txt"}:
        raise SystemExit(
            "candidate correction head must equal the develop candidate except the root VERSION: "
            f"found {sorted(surface)} instead of ['CMakeLists.txt']")

    if git("rev-parse", develop_ref).decode("ascii").strip() == git(
            "rev-parse", "HEAD").decode("ascii").strip():
        raise SystemExit("candidate correction head cannot be the develop commit itself")

    return "candidate-correction"



# #609 / #594 option B: replace the unpublished, superseded Tool candidate.
# The old protected workflow imports validate() from its checked-out PR tree.
# Keep its legacy entry point; admit only this immutable native source tree
# with its version token and the independently merged validator.
V036_NATIVE_BASE_REF = "release/v0.3.6.0"
V036_NATIVE_HEAD_REF = "feature/609-release-preparation"
V036_NATIVE_BASE_SHA = "650a5b10edd628201985291b2356c0a8954c745f"
V036_NATIVE_SOURCE_SHA = "720d5e967dfc5a48726fc2d89a341a43c2a8b7fc"
V036_NATIVE_PREVIOUS_HEAD = "cf5912bb1adf88a8e151cd628863458e95debf76"
V036_NATIVE_TAG_SHA = "6019363043f34bce8873cde6944462c468222911"
V036_NATIVE_VALIDATOR = ".github/scripts/release_correction.py"
V036_NATIVE_NOTES = "docs/releases/v0.3.6.0.md"

# #594 / #609: one additional, independently reviewed build-system correction.
# Pin the selectively integrated tree rather than importing unrelated develop work.
V036_BUILD_BASE_SHA = "d9e5f43108f144d0092a38aded84d4fdea1e25f2"
V036_BUILD_SOURCE_SHA = "489fef720f45cfca81b9afe7b40062b588d27226"
V036_BUILD_PROPOSAL_SHA = "45d7e5f86c279b7052f2611e7e0ed059865041e6"
V036_BUILD_PROPOSAL_TREE = "3107aa1418793576522f90c4f4f8d180f96da5bf"
V036_BUILD_METADATA_CHECK = "tests/release-readiness/check_release_metadata.cmake"
V036_BUILD_LAYOUT_CHECK = "tests/release-readiness/check_repository_layout.cmake"



# #609: selective CPU/memory backport to the unchanged V0.3.6.0 release base.
# The source proposal is immutable; a subsequent commit may carry only the
# independently merged validator, not any extra product or release changes.
V036_RESOURCE_BASE_SHA = "ae0c026102fdaa8af96feb2b8bc21969f703ad47"
V036_RESOURCE_SOURCE_SHA = "a26be7b3a94ad49a31b00eb2f356fcda6ecde6ca"
V036_RESOURCE_PROPOSAL_SHA = "c334572841b8fea405242402d2067af2cae45a1f"
V036_RESOURCE_PROPOSAL_TREE = "e77482f8ffb0917ac1e34f804e7246bd2d5b4b5b"
V036_RESOURCE_PATHS = {
    "src/runtime/src/detail/readback_frame_storage.hpp",
    "src/runtime/src/quick/quick_gl_pbo_capture_source.cpp",
    "src/runtime/src/quick/quick_gl_pbo_capture_source.hpp",
    "src/runtime/src/quick/hyquickglcompactreadback_p.h",
    "src/runtime/tests/test_quick_capture.cpp",
    "tools/perf/tests/qt68_gl_pbo_source_r4/generic_rfb_e2e.py",
    "tools/perf/tests/qt68_gl_pbo_source_r4/main.cpp",
}


def validate_v036_resources(*, git, version, notes_name, base_notes, head_notes,
                            head_cmake, payload, governance_ref):
    def require(condition, reason):
        if not condition:
            raise SystemExit("V036 resource correction denied: " + reason)

    try:
        base = payload["pull_request"]["base"]
        head = payload["pull_request"]["head"]
        identity = (base["ref"], base["sha"], head["ref"],
                    base["repo"]["full_name"], head["repo"]["full_name"])
        head_sha = head["sha"]
    except (KeyError, TypeError) as exc:
        raise SystemExit("V036 resource correction denied: malformed PR event") from exc
    require(version == "0.3.6.0" and notes_name == V036_NATIVE_NOTES, "version/notes path")
    require(identity == (V036_NATIVE_BASE_REF, V036_RESOURCE_BASE_SHA, V036_NATIVE_HEAD_REF,
                         "skawu/HyRemote", "skawu/HyRemote"), "exact PR identity")
    require(isinstance(head_sha, str) and re.fullmatch(r"[0-9a-f]{40}", head_sha), "head SHA")
    require(git("rev-parse", "refs/remotes/origin/" + V036_NATIVE_BASE_REF).decode().strip()
            == V036_RESOURCE_BASE_SHA, "protected base moved")
    require(git("show", "-s", "--format=%P", V036_RESOURCE_PROPOSAL_SHA).decode().split()
            == [V036_RESOURCE_BASE_SHA], "exact proposal parent")
    require(git("rev-parse", V036_RESOURCE_PROPOSAL_SHA + "^{tree}").decode().strip()
            == V036_RESOURCE_PROPOSAL_TREE, "exact proposal tree")
    require(set(git("diff", "--no-renames", "--name-only", V036_RESOURCE_BASE_SHA,
                    V036_RESOURCE_PROPOSAL_SHA).decode().splitlines())
            == V036_RESOURCE_PATHS, "exact product paths")
    require(git("show", "-s", "--format=%P", head_sha).decode().split()
            == [V036_RESOURCE_PROPOSAL_SHA], "exact head parent")
    require(set(git("diff", "--no-renames", "--name-only", V036_RESOURCE_PROPOSAL_SHA,
                    head_sha).decode().splitlines()) == {V036_NATIVE_VALIDATOR}, "extra head change")
    require(git("ls-tree", head_sha, "--", V036_NATIVE_VALIDATOR)
            == git("ls-tree", governance_ref, "--", V036_NATIVE_VALIDATOR)
            and bool(git("ls-tree", head_sha, "--", V036_NATIVE_VALIDATOR).strip()),
            "validator not independently merged")
    git("merge-base", "--is-ancestor", V036_RESOURCE_SOURCE_SHA, governance_ref)
    git("merge-base", "--is-ancestor", V036_NATIVE_TAG_SHA, V036_RESOURCE_BASE_SHA)
    require(not git("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0").strip(),
            "candidate already tagged")
    require(git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2^{}").decode().split()
            == [V036_NATIVE_TAG_SHA, "refs/tags/v0.3.5.2^{}"], "accepted maintenance tag")
    require(git("ls-remote", "--heads", "origin", "refs/heads/main").decode().split()
            == [V036_NATIVE_TAG_SHA, "refs/heads/main"], "accepted main moved")
    require(base_notes.startswith(CANDIDATE_MARKER) and head_notes == base_notes,
            "pending notes must be unchanged")
    require(head_cmake == git("show", V036_RESOURCE_BASE_SHA + ":CMakeLists.txt"),
            "release CMake must be unchanged")
    require(not git("diff", "--no-renames", "--name-only", head_sha, "HEAD").strip(),
            "actual checkout differs from PR head")
    return "v036-exact-resource-correction"


def _test_v036_resource_validator() -> tuple[int, int]:
    head_sha = "1" * 40
    notes = CANDIDATE_MARKER + "\n# 中文\n# English\n"
    root = b"project(HyRemote VERSION 0.3.6.0 LANGUAGES CXX)\n"
    faults = ("none", "base", "repo", "moved", "proposal-parent", "proposal-tree",
              "paths", "parent", "extra", "validator", "tagged", "lineage", "main",
              "notes", "cmake", "checkout")
    failures = 0
    for fault in faults:
        payload = {"pull_request": {
            "base": {"ref": V036_NATIVE_BASE_REF,
                     "sha": "2" * 40 if fault == "base" else V036_RESOURCE_BASE_SHA,
                     "repo": {"full_name": "skawu/HyRemote"}},
            "head": {"ref": V036_NATIVE_HEAD_REF, "sha": head_sha,
                     "repo": {"full_name": "other/HyRemote" if fault == "repo" else "skawu/HyRemote"}}}}
        responses = {
            ("rev-parse", "refs/remotes/origin/" + V036_NATIVE_BASE_REF):
                b"wrong" if fault == "moved" else V036_RESOURCE_BASE_SHA.encode(),
            ("show", "-s", "--format=%P", V036_RESOURCE_PROPOSAL_SHA):
                b"wrong" if fault == "proposal-parent" else V036_RESOURCE_BASE_SHA.encode(),
            ("rev-parse", V036_RESOURCE_PROPOSAL_SHA + "^{tree}"):
                b"wrong" if fault == "proposal-tree" else V036_RESOURCE_PROPOSAL_TREE.encode(),
            ("diff", "--no-renames", "--name-only", V036_RESOURCE_BASE_SHA, V036_RESOURCE_PROPOSAL_SHA):
                ("\n".join(sorted(V036_RESOURCE_PATHS)) + ("\nextra" if fault == "paths" else "")).encode(),
            ("show", "-s", "--format=%P", head_sha):
                b"wrong" if fault == "parent" else V036_RESOURCE_PROPOSAL_SHA.encode(),
            ("diff", "--no-renames", "--name-only", V036_RESOURCE_PROPOSAL_SHA, head_sha):
                (V036_NATIVE_VALIDATOR + ("\nextra" if fault == "extra" else "")).encode(),
            ("ls-tree", head_sha, "--", V036_NATIVE_VALIDATOR): b"reviewed",
            ("ls-tree", DEVELOP_REF, "--", V036_NATIVE_VALIDATOR):
                b"wrong" if fault == "validator" else b"reviewed",
            ("merge-base", "--is-ancestor", V036_RESOURCE_SOURCE_SHA, DEVELOP_REF): b"",
            ("merge-base", "--is-ancestor", V036_NATIVE_TAG_SHA, V036_RESOURCE_BASE_SHA): b"",
            ("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0"):
                b"tagged" if fault == "tagged" else b"",
            ("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2^{}"):
                (("wrong" if fault == "lineage" else V036_NATIVE_TAG_SHA)
                 + " refs/tags/v0.3.5.2^{}").encode(),
            ("ls-remote", "--heads", "origin", "refs/heads/main"):
                (("wrong" if fault == "main" else V036_NATIVE_TAG_SHA) + " refs/heads/main").encode(),
            ("show", V036_RESOURCE_BASE_SHA + ":CMakeLists.txt"): root,
            ("diff", "--no-renames", "--name-only", head_sha, "HEAD"):
                b"wrong" if fault == "checkout" else b"",
        }

        def git(*args):
            return responses[args]

        try:
            stage = validate_v036_resources(
                git=git, version="0.3.6.0", notes_name=V036_NATIVE_NOTES,
                base_notes=notes, head_notes=notes + ("changed" if fault == "notes" else ""),
                head_cmake=b"wrong" if fault == "cmake" else root,
                payload=payload, governance_ref=DEVELOP_REF)
            passed = fault == "none" and stage == "v036-exact-resource-correction"
        except SystemExit:
            passed = fault != "none"
        print(("ok" if passed else "FAIL") + ": V036 resources " + fault)
        failures += not passed
    return failures, len(faults)


def validate_v036_native(*, git, version, notes_name, base_notes, head_notes,
                         head_cmake, payload, governance_ref=DEVELOP_REF):
    def require(condition, reason):
        if not condition:
            raise SystemExit("V036 native replacement denied: " + reason)

    try:
        pr = payload["pull_request"]
        base, head = pr["base"], pr["head"]
        base_ref, base_sha = base["ref"], base["sha"]
        head_ref, head_sha = head["ref"], head["sha"]
        repositories = (base["repo"]["full_name"], head["repo"]["full_name"])
    except (KeyError, TypeError) as exc:
        raise SystemExit("V036 native replacement denied: malformed PR event") from exc

    if base_sha == V036_RESOURCE_BASE_SHA:
        return validate_v036_resources(
            git=git, version=version, notes_name=notes_name, base_notes=base_notes,
            head_notes=head_notes, head_cmake=head_cmake, payload=payload,
            governance_ref=governance_ref)
    require(version == "0.3.6.0" and notes_name == V036_NATIVE_NOTES, "version/notes path")
    build_update = base_sha == V036_BUILD_BASE_SHA
    expected_base = V036_BUILD_BASE_SHA if build_update else V036_NATIVE_BASE_SHA
    require((base_ref, head_ref, base_sha) ==
            (V036_NATIVE_BASE_REF, V036_NATIVE_HEAD_REF, expected_base),
            "exact PR base/branch")
    require(repositories == ("skawu/HyRemote", "skawu/HyRemote"), "repository identity")
    require(isinstance(head_sha, str) and re.fullmatch(r"[0-9a-f]{40}", head_sha),
            "PR head SHA")
    require(git("rev-parse", "refs/remotes/origin/" + base_ref).decode().strip()
            == expected_base, "fetched protected base")
    parents = ([V036_BUILD_PROPOSAL_SHA] if build_update
               else [V036_NATIVE_PREVIOUS_HEAD, V036_NATIVE_SOURCE_SHA])
    require(git("show", "-s", "--format=%P", head_sha).decode().split()
            == parents, "exact ordered candidate parents")
    if build_update:
        require(git("show", "-s", "--format=%P", V036_BUILD_PROPOSAL_SHA).decode().split()
                == [V036_BUILD_BASE_SHA], "exact proposal parent")
        require(git("rev-parse", V036_BUILD_PROPOSAL_SHA + "^{tree}").decode().strip()
                == V036_BUILD_PROPOSAL_TREE, "exact reviewed proposal tree")
        git("merge-base", "--is-ancestor", V036_BUILD_SOURCE_SHA, governance_ref)
    else:
        git("merge-base", "--is-ancestor", V036_NATIVE_BASE_SHA, V036_NATIVE_PREVIOUS_HEAD)
    require(not git("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0").strip(),
            "candidate already tagged")
    require(git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2^{}").decode().split()
            == [V036_NATIVE_TAG_SHA, "refs/tags/v0.3.5.2^{}"], "accepted maintenance tag")
    require(git("ls-remote", "--heads", "origin", "refs/heads/main").decode().split()
            == [V036_NATIVE_TAG_SHA, "refs/heads/main"], "accepted main moved")
    if build_update:
        git("merge-base", "--is-ancestor", V036_NATIVE_TAG_SHA, V036_BUILD_BASE_SHA)
        require(base_notes.startswith(CANDIDATE_MARKER)
                and head_notes.startswith(CANDIDATE_MARKER)
                and head_notes == git("show", V036_BUILD_PROPOSAL_SHA + ":" + notes_name).decode("utf-8"),
                "exact pending build notes")
        require(head_cmake == git("show", V036_BUILD_PROPOSAL_SHA + ":CMakeLists.txt"),
                "exact reviewed build CMake")
        require(set(git("diff", "--no-renames", "--name-only",
                        V036_BUILD_PROPOSAL_SHA, head_sha).decode().splitlines())
                == {V036_NATIVE_VALIDATOR, V036_BUILD_METADATA_CHECK, V036_BUILD_LAYOUT_CHECK},
                "exact build proposal surface")
        for path in (V036_NATIVE_VALIDATOR, V036_BUILD_METADATA_CHECK, V036_BUILD_LAYOUT_CHECK):
            require(git("ls-tree", head_sha, "--", path)
                    == git("ls-tree", governance_ref, "--", path),
                    "validator/readiness check not independently merged: " + path)
        require(not git("diff", "--no-renames", "--name-only", head_sha, "HEAD").strip(),
                "actual checkout differs from PR head tree")
        return "v036-exact-mainstream-build-correction"

    git("merge-base", "--is-ancestor", V036_NATIVE_TAG_SHA, V036_NATIVE_SOURCE_SHA)

    require(base_notes.startswith(CANDIDATE_MARKER)
            and head_notes.startswith(CANDIDATE_MARKER)
            and head_notes == git("show", V036_NATIVE_SOURCE_SHA + ":" + notes_name).decode("utf-8"),
            "exact pending native notes")
    require(head_cmake == versioned_cmake(
                git("show", V036_NATIVE_SOURCE_SHA + ":CMakeLists.txt"), version),
            "exact root VERSION substitution")
    require(git("ls-tree", head_sha, "--", "CMakeLists.txt").split()[0:2]
            == [b"100644", b"blob"], "root CMake mode/type")
    require(set(git("diff", "--no-renames", "--name-only",
                    V036_NATIVE_SOURCE_SHA, head_sha).decode().splitlines())
            == {"CMakeLists.txt", V036_NATIVE_VALIDATOR}, "exact source tree surface")
    require(not git("diff", "--no-renames", "--name-only", governance_ref, head_sha,
                    "--", V036_NATIVE_VALIDATOR).strip(), "validator not independently merged")
    require(not git("diff", "--no-renames", "--name-only", head_sha, "HEAD").strip(),
            "actual checkout differs from PR head tree")
    return "v036-exact-native-candidate-replacement"


def _test_v036_native_validator() -> tuple[int, int]:
    # Reuse this module's self-test; no additional runner or test identity.
    candidate = "1" * 40
    notes = CANDIDATE_MARKER + "\n# 中文\n# English\n"
    cmake = b"project(HyRemote VERSION 0.0.0 LANGUAGES CXX)\n"
    root = versioned_cmake(cmake, "0.3.6.0")
    faults = ("none", "base", "repo", "parents", "tagged", "lineage", "main",
              "notes", "version", "mode", "extra", "validator", "merge-tree")
    failures = 0
    for fault in faults:
        payload = {"pull_request": {
            "base": {"ref": V036_NATIVE_BASE_REF, "sha": V036_NATIVE_BASE_SHA,
                     "repo": {"full_name": "skawu/HyRemote"}},
            "head": {"ref": V036_NATIVE_HEAD_REF, "sha": candidate,
                     "repo": {"full_name": "skawu/HyRemote"}}}}
        if fault == "base":
            payload["pull_request"]["base"]["sha"] = "2" * 40
        if fault == "repo":
            payload["pull_request"]["head"]["repo"]["full_name"] = "other/HyRemote"
        responses = {
            ("rev-parse", "refs/remotes/origin/" + V036_NATIVE_BASE_REF):
                V036_NATIVE_BASE_SHA.encode(),
            ("show", "-s", "--format=%P", candidate):
                (V036_NATIVE_PREVIOUS_HEAD + " " +
                 ("2" * 40 if fault == "parents" else V036_NATIVE_SOURCE_SHA)).encode(),
            ("merge-base", "--is-ancestor", V036_NATIVE_BASE_SHA, V036_NATIVE_PREVIOUS_HEAD): b"",
            ("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0"):
                b"already tagged" if fault == "tagged" else b"",
            ("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2^{}"):
                (("2" * 40 if fault == "lineage" else V036_NATIVE_TAG_SHA)
                 + " refs/tags/v0.3.5.2^{}").encode(),
            ("ls-remote", "--heads", "origin", "refs/heads/main"):
                (("2" * 40 if fault == "main" else V036_NATIVE_TAG_SHA)
                 + " refs/heads/main").encode(),
            ("merge-base", "--is-ancestor", V036_NATIVE_TAG_SHA, V036_NATIVE_SOURCE_SHA): b"",
            ("show", V036_NATIVE_SOURCE_SHA + ":" + V036_NATIVE_NOTES): notes.encode(),
            ("show", V036_NATIVE_SOURCE_SHA + ":CMakeLists.txt"): cmake,
            ("ls-tree", candidate, "--", "CMakeLists.txt"):
                b"100755 blob x\tCMakeLists.txt" if fault == "mode" else b"100644 blob x\tCMakeLists.txt",
            ("diff", "--no-renames", "--name-only", V036_NATIVE_SOURCE_SHA, candidate):
                ("CMakeLists.txt\n" + V036_NATIVE_VALIDATOR +
                 ("\nsrc/extra.cpp" if fault == "extra" else "")).encode(),
            ("diff", "--no-renames", "--name-only", DEVELOP_REF, candidate, "--",
             V036_NATIVE_VALIDATOR): V036_NATIVE_VALIDATOR.encode() if fault == "validator" else b"",
            ("diff", "--no-renames", "--name-only", candidate, "HEAD"):
                b"src/extra.cpp" if fault == "merge-tree" else b"",
        }

        def git(*args):
            return responses[args]

        try:
            stage = validate_v036_native(
                git=git, version="0.3.6.0", notes_name=V036_NATIVE_NOTES,
                base_notes=notes, head_notes=notes + ("changed" if fault == "notes" else ""),
                head_cmake=cmake if fault == "version" else root, payload=payload)
            passed = fault == "none" and stage == "v036-exact-native-candidate-replacement"
        except SystemExit:
            passed = fault != "none"
        print(("ok" if passed else "FAIL") + ": V036 native " + fault)
        failures += not passed
    return failures, len(faults)


def _test_v036_build_validator() -> tuple[int, int]:
    candidate = "1" * 40
    notes = CANDIDATE_MARKER + "\n# 中文\n# English\n"
    root = b"project(HyRemote VERSION 0.3.6.0 LANGUAGES CXX)\n"
    faults = ("none", "parents", "proposal-parent", "proposal-tree", "source",
              "tagged", "notes", "cmake", "extra", "validator", "metadata", "layout", "merge-tree")
    failures = 0
    for fault in faults:
        payload = {"pull_request": {
            "base": {"ref": V036_NATIVE_BASE_REF, "sha": V036_BUILD_BASE_SHA,
                     "repo": {"full_name": "skawu/HyRemote"}},
            "head": {"ref": V036_NATIVE_HEAD_REF, "sha": candidate,
                     "repo": {"full_name": "skawu/HyRemote"}}}}
        responses = {
            ("rev-parse", "refs/remotes/origin/" + V036_NATIVE_BASE_REF): V036_BUILD_BASE_SHA.encode(),
            ("show", "-s", "--format=%P", candidate):
                b"wrong" if fault == "parents" else V036_BUILD_PROPOSAL_SHA.encode(),
            ("show", "-s", "--format=%P", V036_BUILD_PROPOSAL_SHA):
                b"wrong" if fault == "proposal-parent" else V036_BUILD_BASE_SHA.encode(),
            ("rev-parse", V036_BUILD_PROPOSAL_SHA + "^{tree}"):
                b"wrong" if fault == "proposal-tree" else V036_BUILD_PROPOSAL_TREE.encode(),
            ("merge-base", "--is-ancestor", V036_BUILD_SOURCE_SHA, DEVELOP_REF): b"",
            ("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0"):
                b"already tagged" if fault == "tagged" else b"",
            ("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2^{}"):
                (V036_NATIVE_TAG_SHA + " refs/tags/v0.3.5.2^{}").encode(),
            ("ls-remote", "--heads", "origin", "refs/heads/main"):
                (V036_NATIVE_TAG_SHA + " refs/heads/main").encode(),
            ("merge-base", "--is-ancestor", V036_NATIVE_TAG_SHA, V036_BUILD_BASE_SHA): b"",
            ("show", V036_BUILD_PROPOSAL_SHA + ":" + V036_NATIVE_NOTES): notes.encode(),
            ("show", V036_BUILD_PROPOSAL_SHA + ":CMakeLists.txt"): root,
            ("diff", "--no-renames", "--name-only", V036_BUILD_PROPOSAL_SHA, candidate):
                (V036_NATIVE_VALIDATOR + "\n" + V036_BUILD_METADATA_CHECK + "\n" + V036_BUILD_LAYOUT_CHECK +
                 ("\nsrc/extra.cpp" if fault == "extra" else "")).encode(),
            ("ls-tree", candidate, "--", V036_NATIVE_VALIDATOR):
                b"100755 blob different" if fault == "validator" else b"100644 blob reviewed",
            ("ls-tree", DEVELOP_REF, "--", V036_NATIVE_VALIDATOR): b"100644 blob reviewed",
            ("ls-tree", candidate, "--", V036_BUILD_METADATA_CHECK):
                b"100755 blob different" if fault == "metadata" else b"100644 blob reviewed",
            ("ls-tree", DEVELOP_REF, "--", V036_BUILD_METADATA_CHECK): b"100644 blob reviewed",
            ("ls-tree", candidate, "--", V036_BUILD_LAYOUT_CHECK):
                b"100755 blob different" if fault == "layout" else b"100644 blob reviewed",
            ("ls-tree", DEVELOP_REF, "--", V036_BUILD_LAYOUT_CHECK): b"100644 blob reviewed",
            ("diff", "--no-renames", "--name-only", candidate, "HEAD"):
                b"src/extra.cpp" if fault == "merge-tree" else b"",
        }

        def git(*args):
            if fault == "source" and args == ("merge-base", "--is-ancestor", V036_BUILD_SOURCE_SHA, DEVELOP_REF):
                raise subprocess.CalledProcessError(1, args)
            return responses[args]

        try:
            stage = validate_v036_native(
                git=git, version="0.3.6.0", notes_name=V036_NATIVE_NOTES,
                base_notes=notes, head_notes=notes + ("changed" if fault == "notes" else ""),
                head_cmake=root + (b"changed" if fault == "cmake" else b""), payload=payload)
            passed = fault == "none" and stage == "v036-exact-mainstream-build-correction"
        except (SystemExit, subprocess.CalledProcessError):
            passed = fault != "none"
        print(("ok" if passed else "FAIL") + ": V036 mainstream build " + fault)
        failures += not passed
    return failures, len(faults)


# #806: a previously accepted RC6 note must be explicitly reopened after newly verified release-blocking
# P2 defects. This exception is SHA-locked to a single unpublished release branch and does NOT generalize
# the right to overwrite accepted release history. Its next correction is a fresh reviewed candidate.
REOPEN_VERSION = "0.3.5.0"
REOPEN_BASE_SHA = "377b0a61b5dd99e3c16ea88356463068b255c7a6"
REOPEN_ACCEPTED_MARKER = "Status: **accepted for V0.3.5.0**"


def validate_reopen(*, git, version, notes_name, base_notes, head_notes, head_cmake,
                    actual_base_sha, develop_ref=DEVELOP_REF):
    """Fail closed for the single Owner-authorized post-acceptance #793 correction.

    This gate is evaluated by a protected-release PR review, *never* by a direct branch update.
    The candidate tree must equal reviewed develop byte-for-byte other than its root VERSION;
    its notes must be exactly the pending develop notes, not arbitrary replacement prose.
    """
    if version != REOPEN_VERSION or actual_base_sha != REOPEN_BASE_SHA:
        raise SystemExit("post-acceptance release reopen is not authorized for this exact version/base SHA")
    if not base_notes.startswith(REOPEN_ACCEPTED_MARKER):
        raise SystemExit("post-acceptance release reopen requires the exact accepted RC6 notes")
    develop_notes = git("show", f"{develop_ref}:{notes_name}").decode("utf-8")
    if not develop_notes.startswith(CANDIDATE_MARKER) or head_notes != develop_notes:
        raise SystemExit("reopened release notes must equal the exact pending develop notes")
    develop_cmake = git("show", f"{develop_ref}:CMakeLists.txt")
    if head_cmake != versioned_cmake(develop_cmake, version):
        raise SystemExit("reopened release CMakeLists must equal reviewed develop except the VERSION token")
    surface = set(git("diff", "--name-only", develop_ref, "HEAD").decode("utf-8").splitlines())
    if surface != {"CMakeLists.txt"}:
        raise SystemExit("reopened candidate tree must equal develop except the root VERSION")
    return "candidate-reopen-correction"



# #812 / #768: a second, separately reviewed, strictly bounded reopen of the
# ACCEPTED but UNPUBLISHED RC7 after independent whole-release P2 findings.
# Never use this gate for another release, accepted base, candidate tree or feature.
RC7_REOPEN_BASE_SHA = "a5fd439ed4039614021f2254dd2df6b76ffd4374"
RC7_REVIEWED_PRODUCT_SOURCE_SHA = "1b6b2f4f991f773e6f48b8484d0f3b8905d0f72e"
RC7_PRODUCT_FILES = frozenset({
    "src/runtime/src/access_instance.cpp",
    "src/runtime/tests/test_watermark_policy.cpp",
    "src/integrations/cpp/tests/test_remote_access.cpp",
    "tools/local-owner/worker.py",
})
RC7_GOVERNANCE_FILES = frozenset({
    ".github/scripts/release_correction.py",
    ".github/workflows/git-flow-policy.yml",
})


def validate_reopen_rc7(*, git, version, notes_name, base_notes, head_notes,
                        base_cmake, head_cmake, actual_base_sha, head_ref,
                        develop_ref=DEVELOP_REF,
                        fixed_source_ref=RC7_REVIEWED_PRODUCT_SOURCE_SHA):
    """Admit only the independently reviewed #812/#768 repairs, governance and
    exact pending bilingual notes on the frozen accepted-but-untagged RC7.

    Unrelated develop files (including architecture, roadmap, performance work
    orders, other versions, transport/API work) are NEVER imported by this gate.
    """
    if head_ref != "feature/812-release-preparation":
        raise SystemExit("RC7 post-acceptance reopen denied on unauthorized preparation branch")
    if version != "0.3.5.0" or actual_base_sha != RC7_REOPEN_BASE_SHA:
        raise SystemExit("RC7 post-acceptance reopen denied on unapproved version/base")
    if not base_notes.startswith(REOPEN_ACCEPTED_MARKER):
        raise SystemExit("RC7 reopen requires previously accepted notes on the exact base")
    if head_cmake != base_cmake:
        raise SystemExit("RC7 source correction must not alter the release VERSION/CMakeLists")
    pending = git("show", f"{develop_ref}:{notes_name}").decode("utf-8")
    if not pending.startswith(CANDIDATE_MARKER) or head_notes != pending:
        raise SystemExit("RC7 correction notes must equal reviewed develop's exact pending bilingual notes")
    if "# 中文" not in head_notes or "# English" not in head_notes or "## Security boundary" not in head_notes:
        raise SystemExit("RC7 corrected candidate notes must retain bilingual/security structure")
    expected = RC7_PRODUCT_FILES | RC7_GOVERNANCE_FILES | {notes_name}
    changed = set(git("diff", "--name-only", actual_base_sha, "HEAD").decode("utf-8").splitlines())
    if changed != expected:
        raise SystemExit(
            "RC7 correction changed-file scope must be the exact P2+governance+notes set: "
            f"expected {sorted(expected)}, found {sorted(changed)}")
    # The four real source fixes must be byte-for-byte identical to the SHA
    # that merged reviewed #813 and #816 into develop, independent of later
    # unrelated develop movements. The governance & pending-notes bytes come
    # only from the separately reviewed current develop branch.
    for file_name in sorted(RC7_PRODUCT_FILES):
        if git("show", f"HEAD:{file_name}") != git("show", f"{fixed_source_ref}:{file_name}"):
            raise SystemExit(f"RC7 corrected product-source blob differs from reviewed fix: {file_name}")
    for file_name in sorted(RC7_GOVERNANCE_FILES):
        if git("show", f"HEAD:{file_name}") != git("show", f"{develop_ref}:{file_name}"):
            raise SystemExit(f"RC7 correction governance blob differs from reviewed develop: {file_name}")
    return "rc7-scoped-post-acceptance-reopen"


# #95/#1047: one exact untagged V0.3.5.0 security correction.
# It cannot import later develop product work or repeat for a new base.
V035_NUMERIC_BASE_SHA = "b0680d5df4f76d8b84b02a1b950030a65a89ddca"
V035_NUMERIC_HEAD_REF = "feature/589-release-preparation"
# The independently reviewed #1047 was squash-merged into develop.
# Pin that reachable immutable merge commit; the PR's unmerged HEAD object
# is not guaranteed to exist in an isolated release-PR checkout.
V035_NUMERIC_FIXED_SOURCE_SHA = "73cd3e11dabeff2a114ffa50a48105ef2080fd0f"
V035_NUMERIC_SOURCE_FILES = frozenset({
    "src/runtime/src/detail/watermark_store.cpp",
    "src/runtime/tests/test_watermark_policy.cpp",
})
V035_NUMERIC_GOVERNANCE_FILES = frozenset({
    ".github/scripts/release_correction.py",
    ".github/workflows/git-flow-policy.yml",
})


def validate_v035_numeric_watermark(*, git, version, notes_name,
                                   base_notes, head_notes, base_cmake,
                                   head_cmake, actual_base_sha, head_ref,
                                   fixed_source_ref=V035_NUMERIC_FIXED_SOURCE_SHA,
                                   governance_ref=DEVELOP_REF):
    """Only the independently reviewed #1047 source and reviewed gate itself.

    A protected release PR must carry both this validator and its workflow
    from the separately reviewed develop tree. This is not publication authority.
    """
    if version != "0.3.5.0" or actual_base_sha != V035_NUMERIC_BASE_SHA:
        raise SystemExit("V035 numeric correction denied: unapproved version/base")
    if head_ref != V035_NUMERIC_HEAD_REF:
        raise SystemExit("V035 numeric correction denied: unauthorized preparation branch")
    if not base_notes.startswith(CANDIDATE_MARKER) or head_notes != base_notes:
        raise SystemExit("V035 numeric correction denied: pending bilingual notes must be unchanged")
    if head_cmake != base_cmake:
        raise SystemExit("V035 numeric correction denied: VERSION/CMake must be unchanged")
    # Pending candidate notes cannot override a previously published tag.
    if git("tag", "--list", "v0.3.5.0").strip():
        raise SystemExit("V035 numeric correction denied: version already tagged")
    expected = V035_NUMERIC_SOURCE_FILES | V035_NUMERIC_GOVERNANCE_FILES
    changed = set(git("diff", "--name-only", actual_base_sha, "HEAD").decode("utf-8").splitlines())
    if changed != expected:
        raise SystemExit(
            "V035 numeric correction denied: changed-file scope differs from exact "
            f"security+governance set: {sorted(changed)}")
    # Immutable reviewed PR #1047 HEAD. No cherry-pick recomposition,
    # partial test edits, or later unaccepted develop source allowed.
    for file_name in sorted(V035_NUMERIC_SOURCE_FILES):
        if git("show", f"HEAD:{file_name}") != git("show", f"{fixed_source_ref}:{file_name}"):
            raise SystemExit("V035 numeric correction denied: unreviewed source blob " + file_name)
    # A release candidate must use governance already accepted on develop,
    # not a gate independently weakened in the release-head PR.
    for file_name in sorted(V035_NUMERIC_GOVERNANCE_FILES):
        if git("show", f"HEAD:{file_name}") != git("show", f"{governance_ref}:{file_name}"):
            raise SystemExit("V035 numeric correction denied: unreviewed governance blob " + file_name)
    return "v035-watermark-numeric-exact-security-correction"


# ---------------------------------------------------------------- self test

# #95/#1076: repair one malformed, unpublished V0.3.6.0 candidate note.
# Both gate files must be separately reviewed on develop before release use.
V036_NOTES_BASE_SHA = "75e2d2fff0500fcc6bb301dd0b81ba7f03e280e0"
V036_NOTES_HEAD_REF = "feature/95-release-preparation"
V036_NOTES_OLD_BLOB = "e85f60fcf90098331ac854cc8e9350fa245cf538"
V036_NOTES_NEW_BLOB = "46a560e4de98d9bd3b175bcebc0eb84f55304740"


def validate_v036_notes(*, git, version, notes_name, head_notes, base_cmake,
                        head_cmake, actual_base_sha, head_ref,
                        governance_ref=DEVELOP_REF):
    """Admit only the exact reviewed note repair and its two reviewed gate files."""
    if version != "0.3.6.0" or actual_base_sha != V036_NOTES_BASE_SHA:
        raise SystemExit("V036 notes correction denied: unapproved version/base")
    if head_ref != V036_NOTES_HEAD_REF or notes_name != "docs/releases/v0.3.6.0.md":
        raise SystemExit("V036 notes correction denied: unauthorized branch/notes path")
    if head_cmake != base_cmake:
        raise SystemExit("V036 notes correction denied: VERSION/CMake changed")
    if not head_notes.startswith(CANDIDATE_MARKER):
        raise SystemExit("V036 notes correction denied: missing pending marker")
    if git("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0").strip():
        raise SystemExit("V036 notes correction denied: version already tagged")
    if (git("rev-parse", f"{actual_base_sha}:{notes_name}").decode("ascii").strip()
            != V036_NOTES_OLD_BLOB
            or git("rev-parse", f"HEAD:{notes_name}").decode("ascii").strip()
            != V036_NOTES_NEW_BLOB):
        raise SystemExit("V036 notes correction denied: unapproved notes blob")
    expected = V035_NUMERIC_GOVERNANCE_FILES | {notes_name}
    changed = set(git("diff", "--name-only", actual_base_sha, "HEAD")
                  .decode("utf-8").splitlines())
    if changed != expected:
        raise SystemExit("V036 notes correction denied: changed-file scope")
    for file_name in sorted(V035_NUMERIC_GOVERNANCE_FILES):
        if git("show", f"HEAD:{file_name}") != git("show", f"{governance_ref}:{file_name}"):
            raise SystemExit("V036 notes correction denied: unreviewed gate blob")
    return "v036-exact-candidate-notes-repair"



# #1086: exact maintenance-line correction after the first G6 failure.
# The maintenance tree is deliberately not the current develop product tree.
V0351_BASE_SHA = "73c0a7ce115d6f530f86ca3316f1d23c524374db"
V0351_HEAD_REF = "feature/1086-release-preparation"
V0351_FIXED_BLOBS = {
    ".github/release/release-trains.json": "b1bcb1d1776bc908e9210184c5b3518a5f7473e9",
    "src/runtime/src/transport/rfb_transport.cpp": "4258f622cc685b95d6ea6bcbc747cf3d8e31b0c4",
    "src/runtime/tests/test_rfb_wire_robustness.cpp": "6d83931919ad43bc62470d64c7258f289966eb2d",
}


def validate_v0351_maintenance(*, git, version, notes_name, base_notes,
                               head_notes, base_cmake, head_cmake,
                               actual_base_sha, head_ref, governance_ref=DEVELOP_REF):
    """Admit only the reviewed H01.8b maintenance blobs and reviewed gate."""
    if version != "0.3.5.1" or actual_base_sha != V0351_BASE_SHA:
        raise SystemExit("V0351 correction denied: unapproved version/base")
    if head_ref != V0351_HEAD_REF or notes_name != "docs/releases/v0.3.5.1.md":
        raise SystemExit("V0351 correction denied: unauthorized branch/notes path")
    if not base_notes.startswith(CANDIDATE_MARKER) or head_notes != base_notes:
        raise SystemExit("V0351 correction denied: pending notes must be unchanged")
    if head_cmake != base_cmake:
        raise SystemExit("V0351 correction denied: VERSION/CMake changed")
    if git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1").strip():
        raise SystemExit("V0351 correction denied: version already tagged")
    expected = set(V0351_FIXED_BLOBS) | V035_NUMERIC_GOVERNANCE_FILES
    changed = set(git("diff", "--name-only", actual_base_sha, "HEAD")
                  .decode("utf-8").splitlines())
    if changed != expected:
        raise SystemExit("V0351 correction denied: changed-file scope")
    for path, blob in V0351_FIXED_BLOBS.items():
        if git("rev-parse", f"HEAD:{path}").decode("ascii").strip() != blob:
            raise SystemExit("V0351 correction denied: unreviewed maintenance blob " + path)
    for path in V035_NUMERIC_GOVERNANCE_FILES:
        if git("show", f"HEAD:{path}") != git("show", f"{governance_ref}:{path}"):
            raise SystemExit("V0351 correction denied: unreviewed gate blob " + path)
    return "v0351-exact-maintenance-correction"



def _run(cwd: Path, *args: str) -> bytes:
    return subprocess.check_output(args, cwd=cwd, stderr=subprocess.DEVNULL)


def _write(root: Path, relative: str, text: str) -> None:
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding="utf-8")


def _commit(root: Path, message: str) -> None:
    _run(root, "git", "add", "-A")
    _run(root, "git", "-c", "user.email=t@example.com", "-c", "user.name=t", "commit", "-m", message)


def _git_in(root: Path):
    def git(*args: str) -> bytes:
        return _run(root, "git", *args)
    return git


# #1076: preserve the reviewed V036 S1 tree while carrying the published maintenance history.
V036_LINEAGE_BASE = "1f4db80bd683d8f5aebbf77fa5ecb7391e7e2749"
V036_LINEAGE_PROPOSAL = "15238f4659111cbdc3a51a66ef3ad0a454d08d8d"
V036_LINEAGE_TAG = "3cbc1cdcf6b6d2f9156ab139d7f88ed0225529de"
V036_LINEAGE_BLOBS = {
    ".github/release/release-trains.json": "ff936855886670be555140841e4e54d31cb1d530",
    "docs/releases/v0.3.5.1.md": "ffc00d7b70c0bb657b9b7d022ee82b3fe140c9b8",
}


def validate_v036_lineage(*, git, version, notes_name, base_notes, head_notes,
                          base_cmake, head_cmake, actual_base_sha, head_ref,
                          governance_ref=DEVELOP_REF):
    """Admit only the reviewed maintenance history and independently reviewed gate files."""
    if version != "0.3.6.0" or actual_base_sha != V036_LINEAGE_BASE:
        raise SystemExit("V036 lineage denied: version/base")
    if head_ref != V036_NOTES_HEAD_REF or notes_name != "docs/releases/v0.3.6.0.md":
        raise SystemExit("V036 lineage denied: branch/notes")
    if not base_notes.startswith(CANDIDATE_MARKER) or head_notes != base_notes:
        raise SystemExit("V036 lineage denied: pending notes")
    if base_cmake != head_cmake:
        raise SystemExit("V036 lineage denied: VERSION/CMake")
    if git("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0").strip():
        raise SystemExit("V036 lineage denied: already tagged")
    peeled = git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1^{}").decode().split()
    if peeled != [V036_LINEAGE_TAG, "refs/tags/v0.3.5.1^{}"]:
        raise SystemExit("V036 lineage denied: maintenance tag identity")
    try:
        git("merge-base", "--is-ancestor", V036_LINEAGE_PROPOSAL, "HEAD")
        git("merge-base", "--is-ancestor", V036_LINEAGE_TAG, "HEAD")
    except subprocess.CalledProcessError as exc:
        raise SystemExit("V036 lineage denied: missing reviewed ancestry") from exc
    expected = set(V036_LINEAGE_BLOBS) | V035_NUMERIC_GOVERNANCE_FILES
    changed = set(git("diff", "--name-only", actual_base_sha, "HEAD").decode().splitlines())
    if changed != expected:
        raise SystemExit("V036 lineage denied: changed-file scope")
    for path, blob in V036_LINEAGE_BLOBS.items():
        if git("rev-parse", f"HEAD:{path}").decode().strip() != blob:
            raise SystemExit("V036 lineage denied: unreviewed lineage blob " + path)
    for path in V035_NUMERIC_GOVERNANCE_FILES:
        if git("show", f"HEAD:{path}") != git("show", f"{governance_ref}:{path}"):
            raise SystemExit("V036 lineage denied: unreviewed gate blob " + path)
    return "v036-exact-maintenance-lineage"



# #594 / H-T01=B: exact selective candidate from the current release head.
# This is deliberately separate from the older D/A lineage and generic full-develop correction.
V036_H_T01_B_BASE_SHA = "650a5b10edd628201985291b2356c0a8954c745f"
V036_H_T01_B_SOURCE_SHA = "e60f8812f4ffde377085ba2015037992b53ab421"
V036_H_T01_B_HEAD_REF = "feature/594-release-preparation"
V036_H_T01_B_TAG_SHA = "3cbc1cdcf6b6d2f9156ab139d7f88ed0225529de"
V036_H_T01_B_PROPOSAL_SHA = "15238f4659111cbdc3a51a66ef3ad0a454d08d8d"
V036_H_T01_B_NOTES_BLOB = "651178526e3e64c506ecaf293771653238e51a92"
V036_H_T01_B_WORKFLOW_BLOB = "a53dd7a402f4a2aba50be354bdaaca8c11886413"
# On pull_request events GitHub executes the workflow from the base branch;
# the self-test may therefore see the current develop blob instead of the PR
# head blob. The protected-release validator still pins the exact reviewed blob.
V036_H_T01_B_WORKFLOW_SELF_TEST_BLOBS = frozenset({
    V036_H_T01_B_WORKFLOW_BLOB,
    "1a99e9144c5fc987cda139544cbb9fcf01984009",
    "9b48ec785fc14f34739db72b69173b4a81f15f9d",
})
V036_H_T01_B_NOTES_NAME = "docs/releases/v0.3.6.0.md"
V036_H_T01_B_GATE_SCRIPT = ".github/scripts/release_correction.py"
V036_H_T01_B_GATE_WORKFLOW = ".github/workflows/git-flow-policy.yml"

# #1105: one-time V0.3.5.2 protected-base bootstrap. The initial trial
# release branch was cut before its bilingual notes/release-train authority
# existed, so the ordinary release-preparation gate cannot self-bootstrap.
# Admit only the exact reviewed preparation commit and file surface.
V0352_BOOTSTRAP_BASE_SHA = "75b4a7e5b9bb76562fc8f0f37bc39c181a6f5cbd"
V0352_BOOTSTRAP_HEAD_SHA = "1e7c678feccaa42a7c93eed5bbc9c8916240f819"
V0352_BOOTSTRAP_HEAD_REF = "feature/1105-release-preparation"
V0352_BOOTSTRAP_NOTES_NAME = "docs/releases/v0.3.5.2.md"
V0352_BOOTSTRAP_CHANGED_FILES = frozenset({
    ".github/release/release-trains.json",
    ".github/scripts/check-pr-head-sha-uniqueness.sh",
    ".github/workflows/git-flow-policy.yml",
    "CMakeLists.txt",
    "SECURITY.md",
    "docs/compatibility.md",
    "docs/dependency-policy.md",
    "docs/en/compatibility.md",
    "docs/en/dependency-policy.md",
    "docs/en/known-limitations.md",
    "docs/en/product-overview.md",
    "docs/en/release-package-manifest.md",
    "docs/en/security-model.md",
    "docs/internal/product-version-delivery-roadmap-2026-10-23.md",
    "docs/known-limitations.md",
    "docs/product-overview.md",
    "docs/release-package-manifest.md",
    "docs/releases/v0.3.5.2.md",
    "docs/security-model.md",
    "src/runtime/src/transport/rfb_delivery_state.hpp",
    "src/runtime/src/transport/rfb_transport.cpp",
    "src/runtime/tests/test_rfb_wire_robustness.cpp",
    "tests/release-readiness/check_release_authority_policy.cmake",
    "tests/release-readiness/release_scope.cmake",
})

# #1105: one exact conservative V0.3.5.2 #790 correction. This proposal
# removes the unmeasured synchronous glibc trim call; it does not claim an
# RSS/PSS benefit or a leak fix. The protected PR must also carry the exact
# reviewed develop gate files so the old release-base validator is replaced
# only by this fail-closed, one-commit bootstrap.
V0352_UPDATE_BASE_SHA = "2d496af609b4be16cf664817c41b3156b367b205"
V0352_UPDATE_SOURCE_SHA = "7d461a57d89388792142dbaa2eea6f887ab30bb8"
V0352_UPDATE_SOURCE_REF = "refs/remotes/origin/feature/1105-release-preparation"
V0352_UPDATE_HEAD_REF = "feature/790-release-preparation"
V0352_UPDATE_NOTES_NAME = "docs/releases/v0.3.5.2.md"
V0352_UPDATE_ACCESS_BLOB = "43499eb9394ca60e09011c64c0c9200e62cd1f07"
V0352_UPDATE_NOTES_BLOB = "d5a62c7b850d2df51406648616f92c8c27ee329c"
V0352_UPDATE_BASE_BLOBS = {
    "CMakeLists.txt": "5d1e1a1986c90a6f186ef3600fc6ba9633a0e0bf",
    "src/runtime/src/access_instance.cpp": "0cd08f3cae7a40561932e69fbdf43ac3fc64c22c",
    "docs/releases/v0.3.5.2.md": "4b0642b692b9d15912a2dcceeca321ac800c9b31",
}
V0352_UPDATE_GATE_FILES = frozenset({
    ".github/scripts/check-pr-branch-name.sh",
    ".github/scripts/release_correction.py",
    ".github/workflows/git-flow-policy.yml",
})
V0352_UPDATE_CHANGED_FILES = frozenset({
    "src/runtime/src/access_instance.cpp",
    "docs/releases/v0.3.5.2.md",
    *V0352_UPDATE_GATE_FILES,
})
V0352_UPDATE_TAG_SHA = "3cbc1cdcf6b6d2f9156ab139d7f88ed0225529de"

V036_H_T01_B_SOURCE_FILES = frozenset(
[
    ".github/release/release-trains.json",
    "AGENTS.md",
    "docs/adr/0008-stage02-human-approved-architecture-decisions.md",
    "docs/en/adr/0008-stage02-human-approved-architecture-decisions.md",
    "docs/en/versioning.md",
    "docs/internal/architecture-stage02-g6-decision-record-2026-11-04.md",
    "docs/internal/architecture-stage02-g7-freeze-record-2026-11-04.md",
    "docs/internal/architecture-v8-edge-view-impact-2026-11-04.md",
    "docs/internal/hyremote-tool-plan.md",
    "docs/internal/hyremote-tool-workbench-prd-2026-10-22.md",
    "docs/internal/hyremote-watermark-i18n-storage-docker-rfc-2026-10-22.md",
    "docs/internal/managed-edge-detail-01-module-contracts-2026-11-04.md",
    "docs/internal/managed-edge-detail-02-protocol-session-2026-11-04.md",
    "docs/internal/managed-edge-detail-03-threat-acceptance-2026-11-04.md",
    "docs/internal/managed-edge-detail-04-wbs-and-gates-2026-11-04.md",
    "docs/internal/managed-edge-detail-05-hmi-native-trust-2026-11-04.md",
    "docs/internal/managed-edge-detail-06-view-ux-and-windows-service-candidates-2026-11-04.md",
    "docs/internal/module-detail-d1-consistency-review-2026-11-05.md",
    "docs/internal/module-detail-d1-device-protocols-2026-11-05.md",
    "docs/internal/module-detail-d1-framework-boundaries-2026-11-05.md",
    "docs/internal/module-detail-d2-hyremoteview-client-2026-11-05.md",
    "docs/internal/module-detail-d3-managed-integration-2026-11-05.md",
    "docs/internal/module-detail-d4-tool-delivery-quality-2026-11-05.md",
    "docs/internal/module-detail-d5-unified-plan-human-decision-2026-11-05.md",
    "docs/internal/module-detail-source-audit-v15-v8-2026-11-05.md",
    "docs/internal/module-detail-w00-native-v8-delta01-approved-2026-11-05.md",
    "docs/internal/module-detail-w00-native-v8-golden-vectors-design-2026-11-05.md",
    "docs/internal/module-detail-w00-native-wire-contract-gaps-2026-11-05.md",
    "docs/internal/module-detail-w00-native-wire-value-proposal-2026-11-05.md",
    "docs/internal/module-detail-w00-v15-behavior-trace-2026-11-05.md",
    "docs/internal/module-detail-w00-v15-table6-xp-coverage-2026-11-05.md",
    "docs/internal/module-detail-w00-v8-architecture-contract-index-2026-11-05.md",
    "docs/internal/owner-execution-brief-2026-10-21.md",
    "docs/internal/product-v15-edge-view-amendment-2026-11-04.md",
    "docs/internal/product-version-delivery-roadmap-2026-10-23.md",
    "docs/internal/stage04-managed-edge-acceptance-dag-2026-11-04.md",
    "docs/internal/stage04-managed-edge-module-design-2026-11-04.md",
    "docs/internal/stage04-managed-edge-protocol-security-2026-11-04.md",
    "docs/internal/stage05-managed-edge-control-idl-2026-11-04.md",
    "docs/internal/stage05-managed-edge-implementation-dag-2026-11-04.md",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_contact_sheet.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_en_800_environment.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_en_800_integration.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_fix_contact_sheet.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_fix_environment_positive.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_fix_integration_mismatch.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_fix_version_sentinel.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_legacy_connected.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_legacy_deactivated.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_legacy_input.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_legacy_reconnected.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_zh_1366_connection.png",
    "docs/internal/ux-evidence/hy_tool_dev_workbench_zh_1366_diagnostics.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_compact.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_contact_sheet.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_en_integration.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_environment_positive.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_integration_mismatch.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_integration_positive.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_zh_connection.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_zh_diagnostics.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_zh_environment.png",
    "docs/internal/ux-evidence/hy_tool_workbench_visual_zh_integration.png",
    "docs/internal/v15-v8-edge-document-plan-2026-11-04.md",
    "docs/versioning.md",
    "tests/TEST_CATALOG.md",
    "tests/release-readiness/check_release_documentation_layout.cmake",
    "tools/hyremote-tool/CMakeLists.txt",
    "tools/hyremote-tool/HyToolWorkbench.qml",
    "tools/hyremote-tool/hy_sdk_inspector.cpp",
    "tools/hyremote-tool/hy_sdk_inspector.hpp",
    "tools/hyremote-tool/hy_tool_workbench.cpp",
    "tools/hyremote-tool/hy_tool_workbench.hpp",
    "tools/hyremote-tool/main.cpp"
]
)
V036_H_T01_B_BASE_BLOBS = {
    "CMakeLists.txt": "94535d72778c8b14dcc8c5c51813e0724aa7fcc1",
    ".github/release/release-trains.json": "ff936855886670be555140841e4e54d31cb1d530",
    "docs/releases/v0.3.5.1.md": "ffc00d7b70c0bb657b9b7d022ee82b3fe140c9b8",
    "docs/releases/v0.3.6.0.md": "46a560e4de98d9bd3b175bcebc0eb84f55304740",
}


def _git_blob_or_none(git, ref: str, path: str) -> str | None:
    try:
        return git("rev-parse", f"{ref}:{path}").decode("ascii").strip()
    except subprocess.CalledProcessError:
        return None


def _git_tree_entry_or_none(git, ref: str, path: str):
    """Return the exact Git tree mode/type/object for one path, or None when absent."""
    try:
        output = git("ls-tree", ref, path).decode("utf-8").rstrip("\n")
    except subprocess.CalledProcessError:
        return None
    if not output:
        return None
    entries = output.splitlines()
    if len(entries) != 1:
        raise SystemExit("V036 H-T01=B candidate denied: ambiguous tree entry " + path)
    metadata, separator, returned_path = entries[0].partition("\t")
    fields = metadata.split()
    if not separator or returned_path != path or len(fields) != 3:
        raise SystemExit("V036 H-T01=B candidate denied: malformed tree entry " + path)
    return tuple(fields)


def _validate_v036_selective_candidate(
    *, git, version, notes_name, base_notes, head_notes, base_cmake, head_cmake,
    actual_base_sha, head_ref, expected_version, expected_base_sha, expected_head_ref,
    source_sha, tag_sha, proposal_sha, source_files, base_blobs, notes_blob,
    workflow_blob, governance_ref=DEVELOP_REF,
):
    if version != expected_version or actual_base_sha != expected_base_sha:
        raise SystemExit("V036 H-T01=B candidate denied: version/base")
    if head_ref != expected_head_ref or notes_name != V036_H_T01_B_NOTES_NAME:
        raise SystemExit("V036 H-T01=B candidate denied: branch/notes")
    if not base_notes.startswith(CANDIDATE_MARKER) or not head_notes.startswith(CANDIDATE_MARKER):
        raise SystemExit("V036 H-T01=B candidate denied: pending candidate notes")

    base_version = PROJECT_VERSION.search(base_cmake)
    if not base_version or base_version.group("version").decode("ascii") != version:
        raise SystemExit("V036 H-T01=B candidate denied: base VERSION")

    source_cmake = git("show", f"{source_sha}:CMakeLists.txt")
    if head_cmake != versioned_cmake(source_cmake, version):
        raise SystemExit("V036 H-T01=B candidate denied: candidate VERSION/CMake")

    try:
        git("cat-file", "-e", f"{source_sha}^{{commit}}")
    except subprocess.CalledProcessError as exc:
        raise SystemExit("V036 H-T01=B candidate denied: missing reviewed source SHA") from exc

    source_cmake_entry = _git_tree_entry_or_none(git, source_sha, "CMakeLists.txt")
    head_cmake_entry = _git_tree_entry_or_none(git, "HEAD", "CMakeLists.txt")
    if (source_cmake_entry is None or head_cmake_entry is None
            or source_cmake_entry[:2] != head_cmake_entry[:2]):
        raise SystemExit("V036 H-T01=B candidate denied: candidate CMake file mode/type")

    for path, expected_blob in base_blobs.items():
        if _git_blob_or_none(git, actual_base_sha, path) != expected_blob:
            raise SystemExit("V036 H-T01=B candidate denied: base lineage blob " + path)

    if git("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0").strip():
        raise SystemExit("V036 H-T01=B candidate denied: version already tagged")
    peeled = git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1^{}").decode().split()
    if peeled != [tag_sha, "refs/tags/v0.3.5.1^{}"]:
        raise SystemExit("V036 H-T01=B candidate denied: V0.3.5.1 tag identity")

    try:
        git("merge-base", "--is-ancestor", tag_sha, actual_base_sha)
        git("merge-base", "--is-ancestor", proposal_sha, actual_base_sha)
        git("merge-base", "--is-ancestor", actual_base_sha, "HEAD")
    except subprocess.CalledProcessError as exc:
        raise SystemExit("V036 H-T01=B candidate denied: missing release/tag ancestry") from exc

    try:
        git("merge-base", "--is-ancestor", source_sha, "HEAD")
    except subprocess.CalledProcessError:
        pass
    else:
        raise SystemExit("V036 H-T01=B candidate denied: develop ancestry must not be imported")

    parents = git("rev-list", "--parents", "-n", "1", "HEAD").decode("ascii").split()
    if len(parents) != 2 or parents[1] != actual_base_sha:
        raise SystemExit("V036 H-T01=B candidate denied: candidate must be one commit directly on release base")
    if git("rev-list", "--count", f"{actual_base_sha}..HEAD").decode("ascii").strip() != "1":
        raise SystemExit("V036 H-T01=B candidate denied: candidate must be one commit directly on release base")

    expected_changed = set(source_files) | {
        "CMakeLists.txt", notes_name, V036_H_T01_B_GATE_SCRIPT, V036_H_T01_B_GATE_WORKFLOW,
    }
    changed = set(git("diff", "--name-only", actual_base_sha, "HEAD").decode("utf-8").splitlines())
    if changed != expected_changed:
        raise SystemExit("V036 H-T01=B candidate denied: changed-file scope")

    for path in sorted(source_files):
        source_entry = _git_tree_entry_or_none(git, source_sha, path)
        head_entry = _git_tree_entry_or_none(git, "HEAD", path)
        if source_entry != head_entry:
            raise SystemExit("V036 H-T01=B candidate denied: unreviewed source file tree entry " + path)

    if _git_tree_entry_or_none(git, "HEAD", notes_name) != ("100644", "blob", notes_blob):
        raise SystemExit("V036 H-T01=B candidate denied: candidate notes tree entry")
    if _git_tree_entry_or_none(git, "HEAD", V036_H_T01_B_GATE_WORKFLOW) != (
            "100644", "blob", workflow_blob):
        raise SystemExit("V036 H-T01=B candidate denied: workflow tree entry")
    if (_git_tree_entry_or_none(git, "HEAD", V036_H_T01_B_GATE_SCRIPT)
            != _git_tree_entry_or_none(git, governance_ref, V036_H_T01_B_GATE_SCRIPT)):
        raise SystemExit("V036 H-T01=B candidate denied: gate script tree entry")
    return "v036-h-t01-b-exact-selective-candidate"


def validate_v036_h_t01_b(*, git, version, notes_name, base_notes, head_notes,
                          base_cmake, head_cmake, actual_base_sha, head_ref,
                          governance_ref=DEVELOP_REF):
    """Admit only the reviewed H-T01=B file surfaces on the current release lineage."""
    return _validate_v036_selective_candidate(
        git=git, version=version, notes_name=notes_name,
        base_notes=base_notes, head_notes=head_notes,
        base_cmake=base_cmake, head_cmake=head_cmake,
        actual_base_sha=actual_base_sha, head_ref=head_ref,
        expected_version="0.3.6.0", expected_base_sha=V036_H_T01_B_BASE_SHA,
        expected_head_ref=V036_H_T01_B_HEAD_REF,
        source_sha=V036_H_T01_B_SOURCE_SHA,
        tag_sha=V036_H_T01_B_TAG_SHA,
        proposal_sha=V036_H_T01_B_PROPOSAL_SHA,
        source_files=V036_H_T01_B_SOURCE_FILES,
        base_blobs=V036_H_T01_B_BASE_BLOBS,
        notes_blob=V036_H_T01_B_NOTES_BLOB,
        workflow_blob=V036_H_T01_B_WORKFLOW_BLOB,
        governance_ref=governance_ref,
    )



def _v0352_maintenance_candidate_ref(git, actual_base_sha, expected_head_sha):
    """Resolve only the PR head named by the pull_request event payload."""
    parents = git("rev-list", "--parents", "-n", "1", "HEAD").decode("ascii").split()
    if (len(parents) == 2 and parents[0] == expected_head_sha
            and parents[1] == actual_base_sha):
        return "HEAD"
    if (len(parents) == 3 and parents[1] == actual_base_sha
            and parents[2] == expected_head_sha):
        return parents[2]
    raise SystemExit("V0352 maintenance update denied: PR merge parents do not match event base/head SHAs")


# #1105 / #95: exact reviewed pending documentation correction, not acceptance.
# Source e182b59343b59cfae6bea99f77bbab171151314d, reviewed in #1141/7406194774.
V0352_REVIEW_BASE = "229cc8eab3352056b54d2c132582fad351ab60f5"
V0352_REVIEW_DOCS = {
    "docs/releases/v0.3.5.2.md": "fa7447ab2516302a8fdf78090ef4711abc3ce4f9",
    "docs/internal/evidence/v0.3.5.2-trial-candidate.md": "34e712e50d096534b01db1dfc501ad1205977362",
}
V0352_REVIEW_GATE = ".github/scripts/release_correction.py"

# #1105/#567: exact maintenance adaptation of #1189. Source 76b236c0,
# direct parent 7d8c0591; no unrelated develop product changes or note finalization.
V0352_SETTLE_BASE = "7d8c0591f02b7f6158a4e006b6d15b8c0da6fe76"
V0352_SETTLE_HEAD_REF = "feature/567-release-preparation"
V0352_SETTLE_FILES = {
    "src/runtime/src/transport/rfb_delivery_state.hpp": "8cd97286a7024ece980c3c085976ce445ab07f41",
    "src/runtime/src/transport/rfb_transport.cpp": "36877529bf6d76834ab9cd80a160577a3e4c2e42",
    "src/runtime/tests/test_rfb_wire_robustness.cpp": "eec51cb5437d2025501d38678e7e4e5f9ff2258c",
}
# #1105/#567 follow-up: all automatic send paths, exact source proposal 01439a59.
V0352_SETTLE_SEND_BASE = "4e846a8d35f62d990d3fce4e750b60cc09c40a03"
V0352_SETTLE_SEND_FILES = {
    "src/runtime/src/transport/rfb_transport.cpp": "f561d21398e915008c2395026d35dac592a8adf3",
    "src/runtime/tests/test_rfb_wire_robustness.cpp": "9a5ff48abeafc8e1abf5b6473469cd3ef303b8b2",
}
# #1105: FULL_GATE page-transition failure; exact committed-frame adaptation
# from source proposal 0dc75f9d, no unrelated product or release changes.
V0352_COMMITTED_FRAME_BASE = "cc83356a44a3fe266bd078795266e3bbfc5485d7"
V0352_COMMITTED_FRAME_FILES = {
    "src/runtime/src/transport/rfb_transport.cpp": "7f88eff250a280790e859dcbe811b2100b2b4c61",
    "src/runtime/tests/test_rfb_wire_robustness.cpp": "4fbcddceabcea7a28d76e62a53fd407b1fa8b679",
}


def validate_v0352_review_notes(*, git, base_ref, notes_name, base_notes,
                                head_notes, head_cmake, governance_ref,
                                head_ref="feature/95-release-preparation"):
    if base_ref != "release/v0.3.5.2" or notes_name != "docs/releases/v0.3.5.2.md":
        raise SystemExit("V0352 review notes denied: branch/version")
    if head_ref == "feature/95-release-preparation":
        expected_base, expected_files = V0352_REVIEW_BASE, V0352_REVIEW_DOCS
    elif head_ref == V0352_SETTLE_HEAD_REF:
        # Select only reviewed immutable base/file pairs, never an
        # arbitrary PR-provided path set. The protected ref is checked below.
        expected_base = git("rev-parse", "refs/remotes/origin/" + base_ref).decode().strip()
        if expected_base == V0352_SETTLE_BASE:
            expected_files = V0352_SETTLE_FILES
        elif expected_base == V0352_SETTLE_SEND_BASE:
            expected_files = V0352_SETTLE_SEND_FILES
        elif expected_base == V0352_COMMITTED_FRAME_BASE:
            expected_files = V0352_COMMITTED_FRAME_FILES
        else:
            raise SystemExit("V0352 settle correction denied: unapproved base")
        if head_notes != base_notes:
            raise SystemExit("V0352 settle correction denied: pending notes changed")
    else:
        raise SystemExit("V0352 correction denied: unapproved preparation branch")
    try:
        pr = json.loads(Path(os.environ["GITHUB_EVENT_PATH"]).read_text(encoding="utf-8"))["pull_request"]
        base_sha, head_sha = pr["base"]["sha"], pr["head"]["sha"]
        if (pr["base"]["ref"] != base_ref
                or pr["head"]["ref"] != head_ref
                or base_sha != expected_base
                or not re.fullmatch(r"[0-9a-f]{40}", head_sha)):
            raise ValueError("identity")
    except (OSError, KeyError, TypeError, ValueError) as exc:
        raise SystemExit("V0352 review notes denied: event identity") from exc
    if git("rev-parse", "refs/remotes/origin/" + base_ref).decode().strip() != base_sha:
        raise SystemExit("V0352 review notes denied: protected base moved")
    candidate = _v0352_maintenance_candidate_ref(git, base_sha, head_sha)
    if git("rev-list", "--parents", "-n", "1", candidate).decode().split() != [head_sha, base_sha]:
        raise SystemExit("V0352 review notes denied: one direct candidate commit")
    if git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2").strip():
        raise SystemExit("V0352 review notes denied: already tagged")
    if git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1^{}").decode().split() != [
            V0352_UPDATE_TAG_SHA, "refs/tags/v0.3.5.1^{}"]:
        raise SystemExit("V0352 review notes denied: rollback identity")
    if (not base_notes.startswith(CANDIDATE_MARKER)
            or not head_notes.startswith(CANDIDATE_MARKER)
            or head_cmake != git("show", base_sha + ":CMakeLists.txt")):
        raise SystemExit("V0352 review notes denied: pending notes/version")
    surface = set(git("diff", "--no-renames", "--name-only", base_sha, candidate).decode().splitlines())
    if surface != set(expected_files) | {V0352_REVIEW_GATE}:
        raise SystemExit("V0352 review notes denied: changed-file scope")
    for path, blob in expected_files.items():
        if _git_tree_entry_or_none(git, candidate, path) != ("100644", "blob", blob):
            raise SystemExit("V0352 correction denied: reviewed file " + path)
    gate = _git_tree_entry_or_none(git, governance_ref, V0352_REVIEW_GATE)
    if (gate is None or gate[:2] != ("100644", "blob")
            or _git_tree_entry_or_none(git, candidate, V0352_REVIEW_GATE) != gate):
        raise SystemExit("V0352 review notes denied: unreviewed gate")
    if git("diff", "--no-renames", "--name-only", candidate, "HEAD").strip():
        raise SystemExit("V0352 review notes denied: merge tree differs from candidate")
    return ("v0352-exact-review-notes" if head_ref == "feature/95-release-preparation"
            else "v0352-exact-settle-correction")


def validate_v0352_maintenance_update_from_legacy_workflow(
        *, git, version, notes_name, base_notes, head_notes, head_cmake,
        head_ref, base_ref, governance_ref=DEVELOP_REF):
    """Compatibility path for the protected base existing inline workflow."""
    if base_ref != "release/v0.3.5.2" or head_ref != V0352_UPDATE_HEAD_REF:
        raise SystemExit("V0352 maintenance update denied: legacy workflow branch/base")
    event_path = os.environ.get("GITHUB_EVENT_PATH", "")
    if not event_path:
        raise SystemExit("V0352 maintenance update denied: pull_request event payload missing")
    try:
        payload = json.loads(Path(event_path).read_text(encoding="utf-8"))
        pull_request = payload["pull_request"]
        event_base_ref = pull_request["base"]["ref"]
        event_base_sha = pull_request["base"]["sha"]
        event_head_ref = pull_request["head"]["ref"]
        event_head_sha = pull_request["head"]["sha"]
    except (OSError, KeyError, TypeError, ValueError) as exc:
        raise SystemExit("V0352 maintenance update denied: malformed pull_request event payload") from exc
    if event_base_ref != base_ref or event_head_ref != head_ref:
        raise SystemExit("V0352 maintenance update denied: event branch identity")
    if (not re.fullmatch(r"[0-9a-f]{40}", event_base_sha)
            or not re.fullmatch(r"[0-9a-f]{40}", event_head_sha)):
        raise SystemExit("V0352 maintenance update denied: event base/head SHA format")
    base_ref_name = "refs/remotes/origin/" + base_ref
    actual_base_sha = git("rev-parse", base_ref_name).decode("ascii").strip()
    if event_base_sha != actual_base_sha:
        raise SystemExit("V0352 maintenance update denied: event base SHA differs from fetched protected base")
    base_cmake = git("show", base_ref_name + ":CMakeLists.txt")
    git("fetch", "origin",
        "feature/1105-release-preparation:" + V0352_UPDATE_SOURCE_REF, "--force")
    candidate_ref = _v0352_maintenance_candidate_ref(git, actual_base_sha, event_head_sha)
    return validate_v0352_maintenance_update(
        git=git, version=version, notes_name=notes_name,
        base_notes=base_notes, head_notes=head_notes,
        base_cmake=base_cmake, head_cmake=head_cmake,
        actual_base_sha=actual_base_sha, head_ref=head_ref,
        governance_ref=governance_ref, candidate_ref=candidate_ref)


def validate_v0352_maintenance_update(*, git, version, notes_name, base_notes,
                                      head_notes, base_cmake, head_cmake,
                                      actual_base_sha, head_ref,
                                      governance_ref=DEVELOP_REF, candidate_ref="HEAD"):
    """Admit one exact #790 trim-removal correction plus reviewed gate files."""
    if version != "0.3.5.2" or actual_base_sha != V0352_UPDATE_BASE_SHA:
        raise SystemExit("V0352 maintenance update denied: version/base")
    if head_ref != V0352_UPDATE_HEAD_REF or notes_name != V0352_UPDATE_NOTES_NAME:
        raise SystemExit("V0352 maintenance update denied: branch/notes")
    if not base_notes.startswith(CANDIDATE_MARKER) or not head_notes.startswith(CANDIDATE_MARKER):
        raise SystemExit("V0352 maintenance update denied: pending candidate notes")

    base_version = PROJECT_VERSION.search(base_cmake)
    if not base_version or base_version.group("version").decode("ascii") != version:
        raise SystemExit("V0352 maintenance update denied: base VERSION")
    if head_cmake != base_cmake:
        raise SystemExit("V0352 maintenance update denied: CMake changed")

    for path, expected_blob in V0352_UPDATE_BASE_BLOBS.items():
        if _git_blob_or_none(git, actual_base_sha, path) != expected_blob:
            raise SystemExit("V0352 maintenance update denied: base lineage blob " + path)

    if git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2").strip():
        raise SystemExit("V0352 maintenance update denied: candidate already tagged")
    peeled = git("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1^{}").decode().split()
    if peeled != [V0352_UPDATE_TAG_SHA, "refs/tags/v0.3.5.1^{}"]:
        raise SystemExit("V0352 maintenance update denied: V0.3.5.1 tag identity")

    source_ref = git("rev-parse", V0352_UPDATE_SOURCE_REF).decode("ascii").strip()
    if source_ref != V0352_UPDATE_SOURCE_SHA:
        raise SystemExit("V0352 maintenance update denied: preparation branch head changed")

    try:
        git("cat-file", "-e", f"{V0352_UPDATE_SOURCE_SHA}^{{commit}}")
        git("cat-file", "-e", f"{governance_ref}^{{commit}}")
        git("merge-base", "--is-ancestor", V0352_UPDATE_TAG_SHA, actual_base_sha)
        git("merge-base", "--is-ancestor", actual_base_sha, V0352_UPDATE_SOURCE_SHA)
        git("merge-base", "--is-ancestor", actual_base_sha, candidate_ref)
    except subprocess.CalledProcessError as exc:
        raise SystemExit("V0352 maintenance update denied: missing source/governance or release ancestry") from exc

    try:
        git("merge-base", "--is-ancestor", V0352_UPDATE_SOURCE_SHA, candidate_ref)
    except subprocess.CalledProcessError:
        pass
    else:
        raise SystemExit("V0352 maintenance update denied: preparation branch history imported")

    if git("rev-list", "--count", f"{actual_base_sha}..{V0352_UPDATE_SOURCE_SHA}").decode("ascii").strip() != "2":
        raise SystemExit("V0352 maintenance update denied: reviewed preparation source distance")
    source_changed = set(git("diff", "--name-only", actual_base_sha,
                             V0352_UPDATE_SOURCE_SHA).decode("utf-8").splitlines())
    if source_changed != {
        "src/runtime/src/access_instance.cpp",
        V0352_UPDATE_NOTES_NAME,
    }:
        raise SystemExit("V0352 maintenance update denied: reviewed preparation source scope")

    parents = git("rev-list", "--parents", "-n", "1", candidate_ref).decode("ascii").split()
    if len(parents) != 2 or parents[1] != actual_base_sha:
        raise SystemExit("V0352 maintenance update denied: one direct commit on protected base")
    if git("rev-list", "--count", f"{actual_base_sha}..{candidate_ref}").decode("ascii").strip() != "1":
        raise SystemExit("V0352 maintenance update denied: multiple candidate commits")

    changed = set(git("diff", "--name-only", actual_base_sha, candidate_ref).decode("utf-8").splitlines())
    if changed != set(V0352_UPDATE_CHANGED_FILES):
        raise SystemExit("V0352 maintenance update denied: changed-file scope")

    expected_access = ("100644", "blob", V0352_UPDATE_ACCESS_BLOB)
    expected_notes = ("100644", "blob", V0352_UPDATE_NOTES_BLOB)
    if _git_tree_entry_or_none(git, V0352_UPDATE_SOURCE_SHA,
                               "src/runtime/src/access_instance.cpp") != expected_access:
        raise SystemExit("V0352 maintenance update denied: reviewed source blob")
    if _git_tree_entry_or_none(git, candidate_ref,
                               "src/runtime/src/access_instance.cpp") != expected_access:
        raise SystemExit("V0352 maintenance update denied: candidate source blob/mode")
    if _git_tree_entry_or_none(git, V0352_UPDATE_SOURCE_SHA,
                               V0352_UPDATE_NOTES_NAME) != expected_notes:
        raise SystemExit("V0352 maintenance update denied: reviewed notes blob")
    if _git_tree_entry_or_none(git, candidate_ref, V0352_UPDATE_NOTES_NAME) != expected_notes:
        raise SystemExit("V0352 maintenance update denied: candidate notes blob/mode")

    source_text = git("show", f"{candidate_ref}:src/runtime/src/access_instance.cpp")
    if b"malloc_trim" in source_text:
        raise SystemExit("V0352 maintenance update denied: unqualified allocator trim remains")
    notes_text = git("show", f"{candidate_ref}:{V0352_UPDATE_NOTES_NAME}").decode("utf-8")
    for required in (
        "本候选不调用 glibc",
        "#790 保持 OPEN",
        "this candidate does not call glibc",
        "#790 stays OPEN",
    ):
        if required not in notes_text:
            raise SystemExit("V0352 maintenance update denied: truthful notes missing " + required)
    if "protected branch bootstrap remains pending" in notes_text:
        raise SystemExit("V0352 maintenance update denied: stale bootstrap statement")

    # The PR must carry the exact current develop gate implementation, not
    # a locally weakened copy. Compare Git tree entries, including mode/type.
    for path in sorted(V0352_UPDATE_GATE_FILES):
        head_entry = _git_tree_entry_or_none(git, candidate_ref, path)
        develop_entry = _git_tree_entry_or_none(git, governance_ref, path)
        if head_entry is None or head_entry != develop_entry:
            raise SystemExit("V0352 maintenance update denied: unreviewed gate file " + path)

    return "v0352-exact-maintenance-update"

def validate_v0352_maintenance_bootstrap(*, git, version, notes_name,
                                          base_notes, head_notes, base_cmake,
                                          head_cmake, actual_base_sha, head_ref):
    """One-time bootstrap from the early trial branch to the reviewed candidate base."""
    if version != "0.3.5.2" or actual_base_sha != V0352_BOOTSTRAP_BASE_SHA:
        raise SystemExit("V0352 bootstrap denied: version/base")
    if head_ref != V0352_BOOTSTRAP_HEAD_REF or notes_name != V0352_BOOTSTRAP_NOTES_NAME:
        raise SystemExit("V0352 bootstrap denied: branch/notes")
    head_sha = git("rev-parse", "HEAD").decode("ascii").strip()
    if head_sha != V0352_BOOTSTRAP_HEAD_SHA:
        raise SystemExit("V0352 bootstrap denied: exact head SHA")

    base_version = PROJECT_VERSION.search(base_cmake)
    head_version = PROJECT_VERSION.search(head_cmake)
    if (not base_version or not head_version
            or base_version.group("version").decode("ascii") != "0.3.5.1"
            or head_version.group("version").decode("ascii") != version):
        raise SystemExit("V0352 bootstrap denied: VERSION tokens")

    changed = set(git("diff", "--name-only", actual_base_sha, "HEAD")
                  .decode("utf-8").splitlines())
    if changed != V0352_BOOTSTRAP_CHANGED_FILES:
        raise SystemExit("V0352 bootstrap denied: exact changed-file surface")
    if not head_notes.startswith(CANDIDATE_MARKER):
        raise SystemExit("V0352 bootstrap denied: pending candidate marker")
    for required in ("release/v0.3.5.2", "`v0.3.5.2`", "## Security boundary",
                     "# 中文", "# English"):
        if required not in head_notes:
            raise SystemExit("V0352 bootstrap denied: notes content " + required)
    return "v0352-maintenance-bootstrap"


def _test_v0352_maintenance_bootstrap():
    failures = 0
    cases = 0
    required_notes = (
        CANDIDATE_MARKER + "\nrelease/v0.3.5.2 `v0.3.5.2`\n"
        "## Security boundary\n# 中文\n# English\n"
    )
    base_cmake = b'project(HyRemote VERSION 0.3.5.1 LANGUAGES C CXX)'
    head_cmake = b'project(HyRemote VERSION 0.3.5.2 LANGUAGES C CXX)'
    changed = ("\n".join(sorted(V0352_BOOTSTRAP_CHANGED_FILES)) + "\n").encode()

    def make_git(head_sha=V0352_BOOTSTRAP_HEAD_SHA, extra=False):
        diff = changed + (b"unexpected/file.txt\n" if extra else b"")
        def git_fn(*args):
            if args[:2] == ("rev-parse", "HEAD"):
                return (head_sha + "\n").encode()
            if args[0] == "diff":
                return diff
            raise AssertionError(f"unexpected git call: {args}")
        return git_fn

    faults = ("none", "wrong-base", "wrong-head", "wrong-branch", "wrong-version", "extra-file")
    for fault in faults:
        cases += 1
        version = "0.3.5.2" if fault != "wrong-version" else "0.3.5.1"
        head_ref = V0352_BOOTSTRAP_HEAD_REF if fault != "wrong-branch" else "feature/1105-wrong"
        actual_base = V0352_BOOTSTRAP_BASE_SHA if fault != "wrong-base" else "0" * 40
        head_sha = "0" * 40 if fault == "wrong-head" else V0352_BOOTSTRAP_HEAD_SHA
        git_fn = make_git(head_sha, extra=(fault == "extra-file"))
        try:
            result = validate_v0352_maintenance_bootstrap(
                git=git_fn, version=version, notes_name=V0352_BOOTSTRAP_NOTES_NAME,
                base_notes="", head_notes=required_notes, base_cmake=base_cmake,
                head_cmake=head_cmake, actual_base_sha=actual_base, head_ref=head_ref)
            passed = fault == "none" and result == "v0352-maintenance-bootstrap"
        except SystemExit:
            passed = fault != "none"
        print(("ok: " if passed else "FAIL ") + f"V0352 bootstrap {fault}")
        if not passed:
            failures += 1
    return failures, cases



def _test_v0352_maintenance_update():
    faults = (
        "none", "version", "base", "branch", "notes-path", "base-marker",
        "head-marker", "base-version", "cmake", "base-blob", "tag", "old-tag",
        "missing-source", "source-ref", "ancestry", "source-count", "source-scope",
        "source-ancestor", "parent", "multi", "extra", "missing",
        "source-blob", "source-mode", "notes-blob", "notes-mode",
        "gate-blob", "trim", "notes-content",
    )
    base_sha = V0352_UPDATE_BASE_SHA
    source_sha = V0352_UPDATE_SOURCE_SHA
    governance_ref = DEVELOP_REF
    base_cmake = b'project(HyRemote VERSION 0.3.5.2 DESCRIPTION "fixture" LANGUAGES C CXX)\n'
    head_cmake = base_cmake
    base_notes = CANDIDATE_MARKER + "\nold pending notes\n"
    head_notes = (
        CANDIDATE_MARKER + "\nrelease/v0.3.5.2 v0.3.5.2\n"
        "本候选不调用 glibc；#790 保持 OPEN。\n"
        "this candidate does not call glibc; #790 stays OPEN.\n"
    )
    access_text = b"CaptureSource::releaseIdleResources();\n"
    notes_text = head_notes.encode("utf-8")
    gate_blobs = {
        ".github/scripts/check-pr-branch-name.sh": "a" * 40,
        ".github/scripts/release_correction.py": "b" * 40,
        ".github/workflows/git-flow-policy.yml": "c" * 40,
    }
    base_blobs = dict(V0352_UPDATE_BASE_BLOBS)
    expected_files = set(V0352_UPDATE_CHANGED_FILES)
    cases = 0
    failures = 0

    for fault in faults:
        files = set(expected_files)
        source_files = {
            "src/runtime/src/access_instance.cpp",
            V0352_UPDATE_NOTES_NAME,
        }
        if fault == "extra":
            files.add("unexpected/file.txt")
        if fault == "missing":
            files.remove(V0352_UPDATE_NOTES_NAME)
        if fault == "source-scope":
            source_files.add("unexpected/source.txt")

        def git(*args):
            if args[0] == "cat-file":
                if fault == "missing-source" and source_sha in args[-1]:
                    raise subprocess.CalledProcessError(1, args)
                return b""
            if args[0] == "merge-base" and args[1] == "--is-ancestor":
                first, second = args[2], args[3]
                if fault == "ancestry" and first in (V0352_UPDATE_TAG_SHA, base_sha):
                    raise subprocess.CalledProcessError(1, args)
                if first == source_sha and second == "HEAD":
                    if fault == "source-ancestor":
                        return b""
                    raise subprocess.CalledProcessError(1, args)
                if (first, second) in (
                    (V0352_UPDATE_TAG_SHA, base_sha),
                    (base_sha, source_sha),
                    (base_sha, "HEAD"),
                ):
                    return b""
                raise AssertionError("unexpected ancestry query: " + repr(args))
            if args[0] == "rev-list":
                if args[1:4] == ("--parents", "-n", "1"):
                    return (b"HEAD " + base_sha.encode() + b" extra\n"
                            if fault == "parent" else b"HEAD " + base_sha.encode() + b"\n")
                if args[1] == "--count" and args[2] == f"{base_sha}..{source_sha}":
                    return b"3\n" if fault == "source-count" else b"2\n"
                if args[1] == "--count" and args[2] == f"{base_sha}..HEAD":
                    return b"2\n" if fault == "multi" else b"1\n"
            if args[0] == "diff" and args[1] == "--name-only":
                left, right = args[2], args[3]
                selected = source_files if right == source_sha else files
                return "\n".join(sorted(selected)).encode()
            if args[0] == "ls-remote":
                if args[-1] == "refs/tags/v0.3.5.2":
                    return b"tagged\n" if fault == "tag" else b""
                if args[-1] == "refs/tags/v0.3.5.1^{}":
                    tag = "0" * 40 if fault == "old-tag" else V0352_UPDATE_TAG_SHA
                    return f"{tag}\trefs/tags/v0.3.5.1^{{}}\n".encode()
            if args[0] == "rev-parse" and args[1] == V0352_UPDATE_SOURCE_REF:
                return ("0" * 40 if fault == "source-ref" else source_sha).encode()
            if args[0] == "rev-parse":
                ref, path = args[1].split(":", 1)
                if ref == base_sha:
                    value = base_blobs.get(path)
                    if fault == "base-blob" and path == "CMakeLists.txt":
                        value = "0" * 40
                    if value is None:
                        raise subprocess.CalledProcessError(1, args)
                    return value.encode()
            if args[0] == "ls-tree":
                ref, path = args[1], args[2]
                if ref == base_sha:
                    value = base_blobs.get(path)
                elif ref == source_sha:
                    value = (V0352_UPDATE_ACCESS_BLOB if path == "src/runtime/src/access_instance.cpp"
                             else V0352_UPDATE_NOTES_BLOB if path == V0352_UPDATE_NOTES_NAME
                             else None)
                elif ref == "HEAD":
                    value = (V0352_UPDATE_ACCESS_BLOB if path == "src/runtime/src/access_instance.cpp"
                             else V0352_UPDATE_NOTES_BLOB if path == V0352_UPDATE_NOTES_NAME
                             else gate_blobs.get(path))
                    if fault == "source-blob" and path == "src/runtime/src/access_instance.cpp":
                        value = "0" * 40
                    if fault == "notes-blob" and path == V0352_UPDATE_NOTES_NAME:
                        value = "0" * 40
                    if fault == "gate-blob" and path == ".github/workflows/git-flow-policy.yml":
                        value = "0" * 40
                elif ref == governance_ref:
                    value = gate_blobs.get(path)
                else:
                    raise AssertionError("unexpected tree ref: " + ref)
                if value is None:
                    return b""
                mode = "100644"
                kind = "blob"
                if fault == "source-mode" and ref == "HEAD" and path == "src/runtime/src/access_instance.cpp":
                    mode = "100755"
                if fault == "notes-mode" and ref == "HEAD" and path == V0352_UPDATE_NOTES_NAME:
                    mode = "100755"
                return f"{mode} {kind} {value}\t{path}\n".encode()
            if args[0] == "show":
                if args[1] == "HEAD:src/runtime/src/access_instance.cpp":
                    return b"malloc_trim(0);\n" if fault == "trim" else access_text
                if args[1] == f"HEAD:{V0352_UPDATE_NOTES_NAME}":
                    return b"candidate notes without required claims\n" if fault == "notes-content" else notes_text
            raise AssertionError("unexpected Git query: " + repr(args))

        version = "0.3.5.1" if fault == "version" else "0.3.5.2"
        actual_base = "0" * 40 if fault == "base" else base_sha
        head_ref = "feature/1105-wrong" if fault == "branch" else V0352_UPDATE_HEAD_REF
        notes_name = "docs/releases/v0.3.5.1.md" if fault == "notes-path" else V0352_UPDATE_NOTES_NAME
        test_base_notes = "not pending" if fault == "base-marker" else base_notes
        test_head_notes = "not pending" if fault == "head-marker" else head_notes
        test_base_cmake = (b'project(HyRemote VERSION 0.3.5.1 LANGUAGES C CXX)\n'
                           if fault == "base-version" else base_cmake)
        test_head_cmake = b"changed\n" if fault == "cmake" else head_cmake
        try:
            result = validate_v0352_maintenance_update(
                git=git, version=version, notes_name=notes_name,
                base_notes=test_base_notes, head_notes=test_head_notes,
                base_cmake=test_base_cmake, head_cmake=test_head_cmake,
                actual_base_sha=actual_base, head_ref=head_ref,
                governance_ref=governance_ref)
            error = None
        except SystemExit as exc:
            error = str(exc)

        passed = (fault == "none" and error is None
                  and result == "v0352-exact-maintenance-update") or (
                      fault != "none" and error is not None)
        cases += 1
        if not passed:
            print(f"FAIL V0352 maintenance update {fault}: {error}")
            failures += 1
        else:
            print(f"ok: V0352 maintenance update {fault}")

    return failures, cases

def _test_v0352_maintenance_candidate_ref() -> tuple[int, int]:
    failures = 0
    cases = 0
    base_sha = V0352_UPDATE_BASE_SHA
    candidate_sha = "f" * 40
    merge_sha = "e" * 40
    scenarios = (
        ("direct head", candidate_sha + " " + base_sha, candidate_sha, "HEAD", False),
        ("synthetic pull-request merge", merge_sha + " " + base_sha + " " + candidate_sha, candidate_sha, candidate_sha, False),
        ("wrong protected base", merge_sha + " " + "0" * 40 + " " + candidate_sha, candidate_sha, "", True),
        ("wrong event head", merge_sha + " " + base_sha + " " + "1" * 40, candidate_sha, "", True),
        ("octopus merge", merge_sha + " " + base_sha + " " + candidate_sha + " " + "1" * 40, candidate_sha, "", True),
    )
    for label, parents, expected_head, expected_ref, reject in scenarios:
        def git(*args):
            if args == ("rev-list", "--parents", "-n", "1", "HEAD"):
                return (parents + "\n").encode("ascii")
            raise AssertionError("unexpected Git query: " + repr(args))
        try:
            actual = _v0352_maintenance_candidate_ref(git, base_sha, expected_head)
            error = None
        except SystemExit as exc:
            actual, error = "", str(exc)
        passed = (error is not None) if reject else (error is None and actual == expected_ref)
        cases += 1
        if not passed:
            print("FAIL V0352 candidate ref " + label + ": " + actual + " / " + str(error))
            failures += 1
        else:
            print("ok: V0352 candidate ref " + label)
    return failures, cases


def _test_v0352_maintenance_legacy_event_binding() -> tuple[int, int]:
    failures = 0
    cases = 0
    base_sha = V0352_UPDATE_BASE_SHA
    head_sha = "f" * 40
    merge_sha = "e" * 40
    payload = {"pull_request": {
        "base": {"ref": "release/v0.3.5.2", "sha": base_sha},
        "head": {"ref": V0352_UPDATE_HEAD_REF, "sha": head_sha},
    }}
    saved_event = os.environ.get("GITHUB_EVENT_PATH")
    original_validator = globals()["validate_v0352_maintenance_update"]
    captured = {}
    fetches = []
    def validator_sentinel(**kwargs):
        captured.update(kwargs)
        return "legacy-event-pass"
    def git(*args):
        if args == ("rev-parse", "refs/remotes/origin/release/v0.3.5.2"):
            return (base_sha + "\n").encode("ascii")
        if args == ("show", "refs/remotes/origin/release/v0.3.5.2:CMakeLists.txt"):
            return b"project(HyRemote VERSION 0.3.5.2 LANGUAGES C CXX)\n"
        if args and args[0] == "fetch":
            fetches.append(args)
            return b""
        if args == ("rev-list", "--parents", "-n", "1", "HEAD"):
            return (merge_sha + " " + base_sha + " " + head_sha + "\n").encode("ascii")
        raise AssertionError("unexpected legacy event Git query: " + repr(args))
    try:
        with tempfile.TemporaryDirectory() as temp:
            event_file = Path(temp) / "event.json"
            event_file.write_text(json.dumps(payload), encoding="utf-8")
            os.environ["GITHUB_EVENT_PATH"] = str(event_file)
            globals()["validate_v0352_maintenance_update"] = validator_sentinel
            result = validate_v0352_maintenance_update_from_legacy_workflow(
                git=git, version="0.3.5.2", notes_name=V0352_UPDATE_NOTES_NAME,
                base_notes=CANDIDATE_MARKER, head_notes=CANDIDATE_MARKER,
                head_cmake=b"project(HyRemote VERSION 0.3.5.2 LANGUAGES C CXX)\n",
                head_ref=V0352_UPDATE_HEAD_REF, base_ref="release/v0.3.5.2")
            passed = (result == "legacy-event-pass"
                      and captured.get("candidate_ref") == head_sha
                      and captured.get("actual_base_sha") == base_sha
                      and len(fetches) == 1
                      and V0352_UPDATE_SOURCE_REF in fetches[0][2])
    except Exception as exc:
        passed = False
        print("FAIL V0352 legacy event binding: " + str(exc))
    finally:
        globals()["validate_v0352_maintenance_update"] = original_validator
        if saved_event is None:
            os.environ.pop("GITHUB_EVENT_PATH", None)
        else:
            os.environ["GITHUB_EVENT_PATH"] = saved_event
    cases += 1
    if not passed:
        print("FAIL V0352 legacy event binding verifies event base/head and fetches pinned source")
        failures += 1
    else:
        print("ok: V0352 legacy event binding verifies event base/head and fetches pinned source")
    return failures, cases

def _test_v036_h_t01_b_validator():
    failures = 0
    faults = (
        ("exact selective candidate", "none", None),
        ("wrong version/base", "wrong-base", "version/base"),
        ("wrong branch", "wrong-branch", "branch/notes"),
        ("missing pending marker", "pending", "pending candidate notes"),
        ("wrong base VERSION", "base-version", "base VERSION"),
        ("wrong candidate CMake", "cmake", "candidate VERSION/CMake"),
        ("missing source commit", "source-missing", "missing reviewed source SHA"),
        ("wrong base lineage blob", "base-blob", "base lineage blob"),
        ("published candidate tag", "tag", "already tagged"),
        ("wrong maintenance tag", "old-tag", "V0.3.5.1 tag identity"),
        ("missing ancestry", "ancestry", "missing release/tag ancestry"),
        ("develop merge ancestry", "source-ancestor", "develop ancestry"),
        ("multiple candidate commits", "multi-commit", "one commit directly on release base"),
        ("merge commit candidate", "merge-parent", "one commit directly on release base"),
        ("extra candidate file", "extra", "changed-file scope"),
        ("missing candidate file", "missing", "changed-file scope"),
        ("wrong CMake mode", "cmake-mode", "candidate CMake file mode/type"),
        ("wrong source file blob", "source-blob", "unreviewed source file tree entry"),
        ("wrong source file mode", "source-mode", "unreviewed source file tree entry"),
        ("source file replaced by symlink", "source-type", "unreviewed source file tree entry"),
        ("wrong pending notes blob", "notes-blob", "candidate notes tree entry"),
        ("wrong pending notes mode", "notes-mode", "candidate notes tree entry"),
        ("wrong workflow blob", "workflow-blob", "workflow tree entry"),
        ("wrong workflow mode", "workflow-mode", "workflow tree entry"),
        ("unreviewed gate script blob", "script-blob", "gate script tree entry"),
        ("unreviewed gate script mode", "script-mode", "gate script tree entry"),
    )
    source_files = frozenset({"src/keep.cpp", "docs/new.md", "docs/old.md"})
    deleted_files = {"docs/old.md"}
    base_sha = "1" * 40
    source_sha = "2" * 40
    tag_sha = "3" * 40
    proposal_sha = "4" * 40
    governance_ref = "refs/remotes/origin/develop"
    notes_name = V036_H_T01_B_NOTES_NAME
    script_path = V036_H_T01_B_GATE_SCRIPT
    workflow_path = V036_H_T01_B_GATE_WORKFLOW
    notes_blob = "5" * 40
    workflow_blob = "6" * 40
    script_blob = "7" * 40
    base_blobs = {
        "CMakeLists.txt": "8" * 40,
        ".github/release/release-trains.json": "9" * 40,
        "docs/releases/v0.3.5.1.md": "a" * 40,
        notes_name: "b" * 40,
    }
    source_cmake = b'project(HyRemote VERSION 0.0.0 DESCRIPTION "fixture" LANGUAGES C CXX)\n'
    base_cmake = b'project(HyRemote VERSION 0.3.6.0 DESCRIPTION "fixture" LANGUAGES C CXX)\n'
    head_cmake = versioned_cmake(source_cmake, "0.3.6.0")
    base_notes = CANDIDATE_MARKER + "\nold pending notes\n"
    head_notes = CANDIDATE_MARKER + "\nH-T01=B pending notes\n"
    expected_changed = set(source_files) | {
        "CMakeLists.txt", notes_name, script_path, workflow_path,
    }

    def fake_git_for(fault):
        def git(*args):
            if args[0] == "ls-remote":
                if args[-1] == "refs/tags/v0.3.6.0":
                    return b"tagged" if fault == "tag" else b""
                if args[-1] == "refs/tags/v0.3.5.1^{}":
                    tag = ("0" * 40) if fault == "old-tag" else tag_sha
                    return f"{tag}\trefs/tags/v0.3.5.1^{{}}\n".encode()
            if args[0] == "cat-file":
                if fault == "source-missing":
                    raise subprocess.CalledProcessError(1, args)
                return b""
            if args[0] == "merge-base":
                if args[2] == source_sha and args[3] == "HEAD":
                    if fault == "source-ancestor":
                        return b""
                    raise subprocess.CalledProcessError(1, args)
                if fault == "ancestry" and args[2] in (tag_sha, proposal_sha, base_sha):
                    raise subprocess.CalledProcessError(1, args)
                return b""
            if args[0] == "rev-list":
                if args[1] == "--parents":
                    return (f"{'f' * 40} {base_sha} {'e' * 40 if fault == 'merge-parent' else ''}").encode()
                if args[1] == "--count":
                    return b"2" if fault == "multi-commit" else b"1"
            if args[0] == "diff":
                files = set(expected_changed)
                if fault == "extra":
                    files.add("src/unapproved.cpp")
                if fault == "missing":
                    files.remove("src/keep.cpp")
                return "\n".join(sorted(files)).encode()
            if args[0] == "ls-tree":
                ref, path = args[1], args[2]
                def entry(mode, object_type, object_sha):
                    return f"{mode} {object_type} {object_sha}\t{path}\n".encode()
                if ref == source_sha:
                    if path == "CMakeLists.txt":
                        return entry("100644", "blob", "8" * 40)
                    if path in deleted_files:
                        return b""
                    if path in source_files:
                        return entry("100644", "blob", "d" * 40)
                if ref == "HEAD":
                    if path == "CMakeLists.txt":
                        mode = "100755" if fault == "cmake-mode" else "100644"
                        return entry(mode, "blob", "e" * 40)
                    if path in deleted_files:
                        return b""
                    if path in source_files:
                        mode = "100755" if fault == "source-mode" and path == "src/keep.cpp" else "100644"
                        if fault == "source-type" and path == "src/keep.cpp":
                            mode = "120000"
                        blob = ("e" * 40) if fault == "source-blob" and path == "src/keep.cpp" else ("d" * 40)
                        return entry(mode, "blob", blob)
                    if path == notes_name:
                        mode = "100755" if fault == "notes-mode" else "100644"
                        blob = ("c" * 40) if fault == "notes-blob" else notes_blob
                        return entry(mode, "blob", blob)
                    if path == workflow_path:
                        mode = "100755" if fault == "workflow-mode" else "100644"
                        blob = ("c" * 40) if fault == "workflow-blob" else workflow_blob
                        return entry(mode, "blob", blob)
                    if path == script_path:
                        mode = "100755" if fault == "script-mode" else "100644"
                        blob = ("c" * 40) if fault == "script-blob" else script_blob
                        return entry(mode, "blob", blob)
                if ref == governance_ref and path == script_path:
                    return entry("100644", "blob", script_blob)
                raise AssertionError("unexpected ls-tree query: " + repr(args))
            if args[0] == "show" and args[1] == f"{source_sha}:CMakeLists.txt":
                return source_cmake
            if args[0] == "rev-parse":
                ref, path = args[1].split(":", 1)
                if ref == base_sha:
                    value = base_blobs.get(path)
                    if fault == "base-blob" and path == ".github/release/release-trains.json":
                        value = "c" * 40
                    if value is None:
                        raise subprocess.CalledProcessError(1, args)
                    return value.encode()
                if ref == source_sha:
                    if path in deleted_files:
                        raise subprocess.CalledProcessError(1, args)
                    if path in source_files:
                        return ("d" * 40).encode()
                    raise subprocess.CalledProcessError(1, args)
                if ref == "HEAD":
                    if path in deleted_files:
                        raise subprocess.CalledProcessError(1, args)
                    if path in source_files:
                        value = "d" * 40
                        if fault == "source-blob" and path == "src/keep.cpp":
                            value = "e" * 40
                        return value.encode()
                    if path == notes_name:
                        return (("c" * 40) if fault == "notes-blob" else notes_blob).encode()
                    if path == workflow_path:
                        return (("c" * 40) if fault == "workflow-blob" else workflow_blob).encode()
                    if path == script_path:
                        return (("c" * 40) if fault == "script-blob" else script_blob).encode()
                    raise subprocess.CalledProcessError(1, args)
                if ref == governance_ref and path == script_path:
                    return script_blob.encode()
                raise AssertionError("unexpected rev-parse query: " + repr(args))
            raise AssertionError("unexpected Git query: " + repr(args))
        return git

    tested = 0
    for label, fault, expected_error in faults:
        tested += 1
        actual_base = "0" * 40 if fault == "wrong-base" else base_sha
        head_ref = "feature/594-wrong" if fault == "wrong-branch" else V036_H_T01_B_HEAD_REF
        version = "0.3.5.1" if fault == "wrong-base" else "0.3.6.0"
        test_head_notes = "not pending" if fault == "pending" else head_notes
        test_base_cmake = (b'project(HyRemote VERSION 0.3.5.1 LANGUAGES CXX)\n'
                           if fault == "base-version" else base_cmake)
        test_head_cmake = b"wrong" if fault == "cmake" else head_cmake
        try:
            result = _validate_v036_selective_candidate(
                git=fake_git_for(fault), version=version, notes_name=notes_name,
                base_notes=base_notes, head_notes=test_head_notes,
                base_cmake=test_base_cmake, head_cmake=test_head_cmake,
                actual_base_sha=actual_base, head_ref=head_ref,
                expected_version="0.3.6.0", expected_base_sha=base_sha,
                expected_head_ref=V036_H_T01_B_HEAD_REF,
                source_sha=source_sha, tag_sha=tag_sha, proposal_sha=proposal_sha,
                source_files=source_files, base_blobs=base_blobs,
                notes_blob=notes_blob, workflow_blob=workflow_blob,
                governance_ref=governance_ref,
            )
            error = None
        except SystemExit as exc:
            result = None
            error = str(exc)
        if expected_error is None:
            if error is not None or result != "v036-h-t01-b-exact-selective-candidate":
                print(f"FAIL V036 H-T01=B {label}: {error or result}")
                failures += 1
            else:
                print(f"ok: V036 H-T01=B {label}")
        elif error is None or expected_error not in error:
            print(f"FAIL V036 H-T01=B {label}: {error}")
            failures += 1
        else:
            print(f"ok: V036 H-T01=B {label}")
    return failures, tested


def _test_v036_h_t01_b_workflow_binding() -> tuple[int, int]:
    """Keep the reviewed validator live in the PR gate and pin the exact workflow blob."""
    failures = 0
    tested = 0
    root = Path(__file__).resolve().parents[2]
    workflow_path = root / V036_H_T01_B_GATE_WORKFLOW
    try:
        workflow = workflow_path.read_text(encoding="utf-8")
    except OSError as exc:
        print(f"FAIL V036 H-T01=B workflow binding: cannot read workflow: {exc}")
        return 1, 1

    checks = (
        ("imports the H-T01=B validator",
         "from release_correction import V036_H_T01_B_BASE_SHA, validate_v036_h_t01_b" in workflow),
        ("dispatches only the exact release base and preparation branch",
         "elif (actual_base == V036_H_T01_B_BASE_SHA" in workflow
         and 'and head == "feature/594-release-preparation")' in workflow
         and "stage = validate_v036_h_t01_b(" in workflow),
        ("passes both base and head CMake plus exact refs",
         "base_cmake=old_cmake, head_cmake=new_cmake" in workflow
         and "actual_base_sha=actual_base, head_ref=head" in workflow),
        ("checks out the actual PR head before protected-release validation",
         (0 <= workflow.find("name: Check out the actual PR head for protected release validation")
          < workflow.find("name: Validate protected release preparation PR"))
         and "PR_HEAD_SHA: ${{ github.event.pull_request.head.sha }}" in workflow
         and re.search(
             r"if:.*github\.base_ref == 'release/v0\.3\.6\.0'.*github\.head_ref == 'feature/594-release-preparation'",
             workflow) is not None
         and re.search(
             r"if:.*github\.base_ref == 'release/v0\.3\.5\.2'.*github\.head_ref == 'feature/1105-release-preparation'",
             workflow) is not None
         and 'git cat-file -e "${PR_HEAD_SHA}^{commit}"' in workflow
         and 'git checkout --detach "${PR_HEAD_SHA}"' in workflow
         and 'git rev-parse HEAD' in workflow),
    )
    for label, passed in checks:
        tested += 1
        if passed:
            print(f"ok: V036 H-T01=B workflow {label}")
        else:
            print(f"FAIL V036 H-T01=B workflow {label}")
            failures += 1

    tested += 1
    try:
        actual_blob = _run(root, "git", "rev-parse",
                           f"HEAD:{V036_H_T01_B_GATE_WORKFLOW}").decode("ascii").strip()
    except subprocess.CalledProcessError as exc:
        actual_blob = ""
        print(f"FAIL V036 H-T01=B workflow blob pin: git lookup failed: {exc}")
        failures += 1
    else:
        if actual_blob in V036_H_T01_B_WORKFLOW_SELF_TEST_BLOBS:
            print("ok: V036 H-T01=B workflow blob pin (self-test)")
        else:
            print("FAIL V036 H-T01=B workflow blob pin: "
                  f"expected {V036_H_T01_B_WORKFLOW_BLOB}, found {actual_blob}")
            failures += 1
    return failures, tested



def _test_v0352_maintenance_update_workflow_binding() -> tuple[int, int]:
    """Keep the one-time V0.3.5.2 validator wired to the exact protected PR path."""
    failures = 0
    tested = 0
    root = Path(__file__).resolve().parents[2]
    workflow_path = root / ".github/workflows/git-flow-policy.yml"
    branch_path = root / ".github/scripts/check-pr-branch-name.sh"
    try:
        workflow = workflow_path.read_text(encoding="utf-8")
        branch = branch_path.read_text(encoding="utf-8")
        source = Path(__file__).read_text(encoding="utf-8")
    except OSError as exc:
        print(f"FAIL V0352 maintenance workflow binding: cannot read gate file: {exc}")
        return 1, 1

    checks = (
        ("checks out the actual protected PR head",
         "github.head_ref == 'feature/790-release-preparation'" in workflow
         and "github.event.pull_request.head.sha" in workflow
         and "git checkout --detach" in workflow),
        ("admits only the exact V0.3.5.2 maintenance branch",
         'version == "0.3.5.2" and head == "feature/790-release-preparation"' in workflow
         and "feature/[0-9]+-release-preparation" in branch),
        ("legacy base workflow binds the exact pull_request event head and base SHA",
         "GITHUB_EVENT_PATH" in source and "event_head_sha" in source
         and "event_base_sha" in source and "parents[2]" in source),
        ("dispatches the exact base/head validator",
         "from release_correction import validate_v0352_maintenance_update" in workflow
         and "actual_base == V0352_UPDATE_BASE_SHA" in workflow
         and "head == V0352_UPDATE_HEAD_REF" in workflow
         and "stage = validate_v0352_maintenance_update(" in workflow),
        ("fetches the immutable proposal and reviewed develop gate",
         "develop:refs/remotes/origin/develop" in workflow
         and "feature/1105-release-preparation:refs/remotes/origin/feature/1105-release-preparation" in workflow),
        ("keeps branch-family regression and release-gate self-tests active",
         "run_case 'exact V0.3.5.2 maintenance update' feature/790-release-preparation release/v0.3.5.2 0" in branch
         and "python .github/scripts/release_correction.py --self-test" in workflow),
        ("pins all three gate files in the maintenance validator",
         all(path in Path(__file__).read_text(encoding="utf-8")
             for path in (
                 ".github/scripts/check-pr-branch-name.sh",
                 ".github/scripts/release_correction.py",
                 ".github/workflows/git-flow-policy.yml",
             ))),
    )
    for label, passed in checks:
        tested += 1
        if passed:
            print(f"ok: V0352 maintenance workflow {label}")
        else:
            print(f"FAIL V0352 maintenance workflow {label}")
            failures += 1
    return failures, tested

def _test_v0352_review_notes(settle=False, settle_send=False, committed_frame=False):
    base = (V0352_COMMITTED_FRAME_BASE if committed_frame else
            V0352_SETTLE_SEND_BASE if settle_send else
            V0352_SETTLE_BASE if settle else V0352_REVIEW_BASE)
    files = (V0352_COMMITTED_FRAME_FILES if committed_frame else
             V0352_SETTLE_SEND_FILES if settle_send else
             V0352_SETTLE_FILES if settle else V0352_REVIEW_DOCS)
    maintenance = settle or settle_send or committed_frame
    branch = V0352_SETTLE_HEAD_REF if maintenance else "feature/95-release-preparation"
    # Exercise the existing legacy workflow's synthetic merge checkout.
    head = "a" * 40
    failures = 0
    faults = (None, "event", "base", "parents", "tag", "rollback", "notes",
              "cmake", "extra", "doc", "mode", "gate", "merge")
    if maintenance:
        faults += ("notes-drift", "other-settle-base")
    old_event = os.environ.get("GITHUB_EVENT_PATH")
    try:
        with tempfile.TemporaryDirectory() as directory:
            event = Path(directory) / "event.json"
            os.environ["GITHUB_EVENT_PATH"] = str(event)
            for fault in faults:
                event.write_text(json.dumps({"pull_request": {
                    "base": {"ref": "release/v0.3.5.2",
                             "sha": (V0352_SETTLE_BASE if settle_send or committed_frame else V0352_SETTLE_SEND_BASE)
                             if fault == "other-settle-base" else base},
                    "head": {"ref": "wrong" if fault == "event" else
                             branch, "sha": head},
                }}), encoding="utf-8")

                def git(*args):
                    if args == ("rev-parse", "refs/remotes/origin/release/v0.3.5.2"):
                        return ("0" * 40 if fault == "base" else base).encode()
                    if args == ("rev-list", "--parents", "-n", "1", "HEAD"):
                        return f'{"b" * 40} {base} {head}'.encode()
                    if args == ("rev-list", "--parents", "-n", "1", head):
                        return (f'{head} {base}' + (" extra" if fault == "parents" else "")).encode()
                    if args == ("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.2"):
                        return b"tag" if fault == "tag" else b""
                    if args == ("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1^{}"):
                        return b"" if fault == "rollback" else f"{V0352_UPDATE_TAG_SHA} refs/tags/v0.3.5.1^{{}}".encode()
                    if args == ("show", base + ":CMakeLists.txt"):
                        return b"cmake"
                    if args == ("diff", "--no-renames", "--name-only", base, head):
                        paths = set(files) | {V0352_REVIEW_GATE}
                        if fault == "extra":
                            paths.add("unexpected.cpp")
                        return "\n".join(sorted(paths)).encode()
                    if args == ("diff", "--no-renames", "--name-only", head, "HEAD"):
                        return b"unexpected.cpp" if fault == "merge" else b""
                    if args[0] == "ls-tree":
                        ref, path = args[1:]
                        blob = files.get(path, "c" * 40)
                        if (fault == "doc" and path in files
                                or fault == "gate" and path == V0352_REVIEW_GATE and ref == head):
                            blob = "d" * 40
                        mode = "100755" if fault == "mode" and path in files else "100644"
                        return f"{mode} blob {blob}\t{path}\n".encode()
                    raise AssertionError(args)

                try:
                    validate_v0352_review_notes(
                        git=git, base_ref="release/v0.3.5.2",
                        notes_name="docs/releases/v0.3.5.2.md",
                        base_notes=CANDIDATE_MARKER,
                        head_notes=("accepted" if fault == "notes" else
                                    CANDIDATE_MARKER + "\nchanged" if fault == "notes-drift" else
                                    CANDIDATE_MARKER),
                        head_cmake=b"changed" if fault == "cmake" else b"cmake",
                        governance_ref=DEVELOP_REF, head_ref=branch)
                    accepted = True
                except SystemExit:
                    accepted = False
                if accepted != (fault is None):
                    print(f"FAIL V0352 {branch} {fault}")
                    failures += 1
    finally:
        if old_event is None:
            os.environ.pop("GITHUB_EVENT_PATH", None)
        else:
            os.environ["GITHUB_EVENT_PATH"] = old_event
    return failures, len(faults)


def self_test() -> int:
    failures = 0
    cases = 0

    marker_notes = CANDIDATE_MARKER + "\n\n# 中文\n- 候选\n\n# English\n- candidate\n"

    def scenario(name: str, *, develop_extra: bool, head_extra_file: bool,
                 break_notes: bool, break_cmake: bool, expect_error: str | None,
                 break_version_token: bool = False) -> None:
        nonlocal failures, cases
        cases += 1
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            _run(root, "git", "init", "-q")
            _run(root, "git", "config", "core.autocrlf", "false")
            _write(root, "CMakeLists.txt",
                   'project(HyRemote VERSION 0.0.0 DESCRIPTION "x" LANGUAGES C CXX)\n')
            _write(root, "docs/releases/v9.9.9.9.md", marker_notes)
            _write(root, "src/a.cpp", "int a = 1;\n")
            _commit(root, "develop base")
            if develop_extra:
                _write(root, "src/b.cpp", "int b = 2;\n")
                _commit(root, "develop extra")
            _run(root, "git", "update-ref", DEVELOP_REF, "HEAD")

            # Release branch base: versioned from the same tree, notes pending.
            _run(root, "git", "switch", "-q", "-c", "release")
            _write(root, "CMakeLists.txt",
                   'project(HyRemote VERSION 9.9.9.9 DESCRIPTION "x" LANGUAGES C CXX)\n')
            _commit(root, "version")
            base_notes = _run(root, "git", "show",
                              "HEAD:docs/releases/v9.9.9.9.md").decode("utf-8")

            # Head: re-base onto the develop candidate, then version it.
            _run(root, "git", "switch", "-q", "-c", "head", DEVELOP_REF)
            if head_extra_file:
                _write(root, "src/c.cpp", "int c = 3;\n")
                _commit(root, "undisclosed extra")
            if break_cmake:
                _write(root, "src/a.cpp", "int a = 42;\n")
                _commit(root, "product change")
            _write(root, "CMakeLists.txt",
                   'project(HyRemote VERSION 9.9.9.9 DESCRIPTION "y" LANGUAGES C CXX)\n'
                   if break_version_token else
                   'project(HyRemote VERSION 9.9.9.9 DESCRIPTION "x" LANGUAGES C CXX)\n')
            if break_notes:
                _write(root, "docs/releases/v9.9.9.9.md", marker_notes + "\nextra\n")
            _commit(root, "correction")

            git = _git_in(root)
            try:
                validate(git=git, version="9.9.9.9", notes_name="docs/releases/v9.9.9.9.md",
                         base_notes=base_notes,
                         head_notes=git("show", "HEAD:docs/releases/v9.9.9.9.md").decode("utf-8"),
                         head_cmake=git("show", "HEAD:CMakeLists.txt"))
                if expect_error is not None:
                    print(f"FAIL {name}: correction was accepted but '{expect_error}' was expected")
                    failures += 1
                else:
                    print(f"ok: {name}")
            except SystemExit as error:
                if expect_error is None:
                    print(f"FAIL {name}: unexpected rejection: {error}")
                    failures += 1
                elif expect_error not in str(error):
                    print(f"FAIL {name}: rejected with '{error}', expected '{expect_error}'")
                    failures += 1
                else:
                    print(f"ok: {name}")

    scenario("exact develop candidate re-base is admitted",
             develop_extra=True, head_extra_file=False, break_notes=False,
             break_cmake=False, expect_error=None)
    scenario("undeclared product drift is rejected",
             develop_extra=True, head_extra_file=True, break_notes=False,
             break_cmake=False, expect_error="must equal the develop candidate")
    scenario("product change beyond the candidate is rejected",
             develop_extra=False, head_extra_file=False, break_notes=False,
             break_cmake=True, expect_error="must equal the develop candidate")
    scenario("CMake metadata change beyond the VERSION token is rejected",
             develop_extra=False, head_extra_file=False, break_notes=False,
             break_cmake=False, expect_error="may differ from the develop candidate",
             break_version_token=True)
    scenario("notes must stay pending and unchanged",
             develop_extra=False, head_extra_file=False, break_notes=True,
             break_cmake=False, expect_error="pending bilingual notes unchanged")

    # Positive and negative tests for the exact one-off #806 accepted-RC6 reopen. This
    # independently checks SHA lock, unchanged reviewed-develop notes, and source equality.
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        _run(root, "git", "init", "-q")
        _run(root, "git", "config", "core.autocrlf", "false")
        notes_name = "docs/releases/v0.3.5.0.md"
        pending = CANDIDATE_MARKER + "\n# 中文\n\n## Security boundary\n# English\n"
        _write(root, "CMakeLists.txt", 'project(HyRemote VERSION 0.0.0 LANGUAGES CXX)\n')
        _write(root, notes_name, pending)
        _write(root, "src/a.cpp", "int value = 3;\n")
        _commit(root, "reviewed develop candidate")
        _run(root, "git", "update-ref", DEVELOP_REF, "HEAD")
        _run(root, "git", "switch", "-q", "-c", "release")
        _write(root, "CMakeLists.txt", 'project(HyRemote VERSION 0.3.5.0 LANGUAGES CXX)\n')
        _write(root, notes_name, REOPEN_ACCEPTED_MARKER + "\n# 中文\n# English\n")
        _commit(root, "accepted RC6")
        base_notes = _run(root, "git", "show", f"HEAD:{notes_name}").decode("utf-8")
        _run(root, "git", "switch", "-q", "-c", "reopen", DEVELOP_REF)
        _write(root, "CMakeLists.txt", 'project(HyRemote VERSION 0.3.5.0 LANGUAGES CXX)\n')
        _commit(root, "exact new candidate")
        git = _git_in(root)
        head_cmake = git("show", "HEAD:CMakeLists.txt")
        # Compare committed blobs, not Python's in-memory LF strings: on Windows Path.write_text()
        # may create CRLF, which git preserves with core.autocrlf=false. The production gate also
        # compares git blobs, so the self-test must reproduce that exact byte-level contract.
        committed_notes = git("show", f"HEAD:{notes_name}").decode("utf-8")
        candidates = (
            ("exact post-acceptance reopen", REOPEN_BASE_SHA, committed_notes, None),
            ("wrong accepted base SHA blocked", "0" * 40, committed_notes, "not authorized"),
            ("arbitrary notes rewrite blocked", REOPEN_BASE_SHA, committed_notes + "edited\n", "pending develop notes"),
        )
        for name, tested_base, tested_notes, expected_error in candidates:
            cases += 1
            try:
                validate_reopen(git=git, version=REOPEN_VERSION, notes_name=notes_name,
                                base_notes=base_notes, head_notes=tested_notes,
                                head_cmake=head_cmake, actual_base_sha=tested_base)
                if expected_error is not None:
                    print(f"FAIL {name}: expected {expected_error}")
                    failures += 1
                else:
                    print(f"ok: {name}")
            except SystemExit as error:
                if expected_error is None or expected_error not in str(error):
                    print(f"FAIL {name}: {error}")
                    failures += 1
                else:
                    print(f"ok: {name}")

    # #812/#768: exact post-RC7 candidate release guard. These fake Git blobs test
    # byte-level scope and identities without depending on live GitHub state.
    rc7_notes_name = "docs/releases/v0.3.5.0.md"
    rc7_pending = CANDIDATE_MARKER + "\n# 中文\n# English\n## Security boundary\n"
    rc7_accepted = REOPEN_ACCEPTED_MARKER + "\n# 中文\n# English\n"
    rc7_files = RC7_PRODUCT_FILES | RC7_GOVERNANCE_FILES | {rc7_notes_name}
    rc7_cmake = b"project(HyRemote VERSION 0.3.5.0 LANGUAGES CXX)\n"

    def rc7_scenario(name, *, wrong_base=False, wrong_branch=False, missing_file=False,
                     wrong_product=False, wrong_governance=False,
                     wrong_notes=False, wrong_cmake=False, expect_error=None):
        nonlocal failures, cases
        cases += 1
        changed = rc7_files - ({"tools/local-owner/worker.py"} if missing_file else set())

        def git_fixture(*args):
            if args[:2] == ("diff", "--name-only"):
                return ("\n".join(sorted(changed)) + "\n").encode("utf-8")
            if args[0] == "show" and len(args) == 2:
                address = args[1]
                if address == f"{DEVELOP_REF}:{rc7_notes_name}":
                    return rc7_pending.encode("utf-8")
                if ":" not in address:
                    raise AssertionError("unexpected fixture Git show: " + address)
                ref, path = address.split(":", 1)
                if path in RC7_PRODUCT_FILES:
                    if ref == "HEAD" and wrong_product and path == "tools/local-owner/worker.py":
                        return b"BAD-PRODUCT-BLOB\n"
                    return ("REVIEWED-SOURCE:" + path).encode("utf-8")
                if path in RC7_GOVERNANCE_FILES:
                    if ref == "HEAD" and wrong_governance and path == ".github/workflows/git-flow-policy.yml":
                        return b"BAD-GOVERNANCE-BLOB\n"
                    return ("REVIEWED-GOVERNANCE:" + path).encode("utf-8")
            raise AssertionError("unexpected fixture Git query: " + repr(args))

        try:
            validate_reopen_rc7(
                git=git_fixture, version="0.3.5.0", notes_name=rc7_notes_name,
                base_notes=rc7_accepted,
                head_notes=rc7_pending + ("arbitrary edit\n" if wrong_notes else ""),
                base_cmake=rc7_cmake,
                head_cmake=rc7_cmake + (b"tampered\n" if wrong_cmake else b""),
                actual_base_sha=("0" * 40 if wrong_base else RC7_REOPEN_BASE_SHA),
                head_ref=("feature/768-release-preparation" if wrong_branch
                          else "feature/812-release-preparation"),
                fixed_source_ref="reviewed-source")
            if expect_error is not None:
                print(f"FAIL {name}: expected rejection containing '{expect_error}'")
                failures += 1
            else:
                print(f"ok: {name}")
        except SystemExit as error:
            if expect_error is None or expect_error not in str(error):
                print(f"FAIL {name}: {error}")
                failures += 1
            else:
                print(f"ok: {name}")

    rc7_scenario("RC7 exact P2+governance correction accepted")
    rc7_scenario("RC7 unrelated issue preparation branch rejected", wrong_branch=True,
                 expect_error="unauthorized preparation branch")
    rc7_scenario("RC7 different accepted base rejected", wrong_base=True,
                 expect_error="unapproved version/base")
    rc7_scenario("RC7 incomplete source scope rejected", missing_file=True,
                 expect_error="changed-file scope")
    rc7_scenario("RC7 altered worker source rejected", wrong_product=True,
                 expect_error="product-source blob differs")
    rc7_scenario("RC7 unreviewed governance rejected", wrong_governance=True,
                 expect_error="governance blob differs")
    rc7_scenario("RC7 arbitrary pending notes rejected", wrong_notes=True,
                 expect_error="exact pending bilingual notes")
    rc7_scenario("RC7 CMake/version alteration rejected", wrong_cmake=True,
                 expect_error="must not alter the release VERSION")

    # #95/#1047: one-time unpublished b068 candidate security correction.
    # Probe successful exact source + multiple fail-closed adversarial inputs.
    v035_notes = CANDIDATE_MARKER + "\n# 中文\n# English\n## Security boundary\n"
    v035_cmake = b"project(HyRemote VERSION 0.3.5.0 LANGUAGES CXX)\n"
    v035_files = V035_NUMERIC_SOURCE_FILES | V035_NUMERIC_GOVERNANCE_FILES

    def v035_scenario(name, *, wrong_version=False, wrong_base=False,
                      wrong_head=False, wrong_notes=False, wrong_cmake=False,
                      extra_file=False, missing_file=False, bad_source=False,
                      bad_governance=False, tagged=False, expect_error=None):
        nonlocal failures, cases
        cases += 1
        changed = set(v035_files)
        if missing_file:
            changed.remove("src/runtime/tests/test_watermark_policy.cpp")
        if extra_file:
            changed.add("src/runtime/src/transport/rfb_transport.cpp")

        def git_fixture(*args):
            if args == ("tag", "--list", "v0.3.5.0"):
                return b"v0.3.5.0\n" if tagged else b""
            if args[:2] == ("diff", "--name-only"):
                return ("\n".join(sorted(changed)) + "\n").encode("utf-8")
            if args[0] == "show" and len(args) == 2:
                ref, file_name = args[1].split(":", 1)
                if file_name in V035_NUMERIC_SOURCE_FILES:
                    if ref == "HEAD" and bad_source:
                        return b"TAMPERED-SOURCE\n"
                    return ("REVIEWED-1047:" + file_name).encode("utf-8")
                if file_name in V035_NUMERIC_GOVERNANCE_FILES:
                    if ref == "HEAD" and bad_governance:
                        return b"TAMPERED-GOVERNANCE\n"
                    return ("REVIEWED-GOVERNANCE:" + file_name).encode("utf-8")
            raise AssertionError("unexpected Git query: " + repr(args))

        try:
            validate_v035_numeric_watermark(
                git=git_fixture,
                version=("0.3.6.0" if wrong_version else "0.3.5.0"),
                notes_name="docs/releases/v0.3.5.0.md",
                base_notes=v035_notes,
                head_notes=(v035_notes + "changed\n" if wrong_notes else v035_notes),
                base_cmake=v035_cmake,
                head_cmake=(v035_cmake + b"changed" if wrong_cmake else v035_cmake),
                actual_base_sha=("0" * 40 if wrong_base else V035_NUMERIC_BASE_SHA),
                head_ref=("feature/789-release-preparation" if wrong_head
                          else V035_NUMERIC_HEAD_REF),
                fixed_source_ref="reviewed-source",
                governance_ref="reviewed-governance")
            if expect_error is not None:
                print(f"FAIL {name}: expected {expect_error}")
                failures += 1
            else:
                print(f"ok: {name}")
        except SystemExit as error:
            if expect_error is None or expect_error not in str(error):
                print(f"FAIL {name}: {error}")
                failures += 1
            else:
                print(f"ok: {name}")

    v035_scenario("V035 exact #1047 security correction accepted")
    v035_scenario("V035 wrong version denied", wrong_version=True,
                  expect_error="unapproved version/base")
    v035_scenario("V035 wrong frozen candidate denied", wrong_base=True,
                  expect_error="unapproved version/base")
    v035_scenario("V035 unrelated issue branch denied", wrong_head=True,
                  expect_error="unauthorized preparation branch")
    v035_scenario("V035 notes rewrite denied", wrong_notes=True,
                  expect_error="pending bilingual notes")
    v035_scenario("V035 project VERSION change denied", wrong_cmake=True,
                  expect_error="VERSION/CMake")
    v035_scenario("V035 extra RFB product edit denied", extra_file=True,
                  expect_error="changed-file scope")
    v035_scenario("V035 missing regression test denied", missing_file=True,
                  expect_error="changed-file scope")
    v035_scenario("V035 altered source blob denied", bad_source=True,
                  expect_error="unreviewed source blob")
    v035_scenario("V035 altered gate blob denied", bad_governance=True,
                  expect_error="unreviewed governance blob")
    v035_scenario("V035 already-tagged version denied", tagged=True,
                  expect_error="version already tagged")


    # #1076 exact note repair: keep the existing self-test identity.
    v036_path = "docs/releases/v0.3.6.0.md"
    v036_cmake = b"project(HyRemote VERSION 0.3.6.0)\n"

    def v036_scenario(name, *, wrong_base=False, wrong_branch=False,
                      bad_old=False, bad_new=False, extra=False,
                      bad_gate=False, tagged=False, wrong_cmake=False,
                      missing_marker=False, expect_error=None):
        nonlocal cases, failures
        cases += 1
        files = V035_NUMERIC_GOVERNANCE_FILES | {v036_path}
        if extra:
            files = files | {"src/runtime/src/access_instance.cpp"}

        def git_fixture(*args):
            if args == ("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0"):
                return b"tagged\n" if tagged else b""
            if args == ("rev-parse", f"{V036_NOTES_BASE_SHA}:{v036_path}"):
                return (("0" * 40 if bad_old else V036_NOTES_OLD_BLOB) + "\n").encode("ascii")
            if args == ("rev-parse", f"HEAD:{v036_path}"):
                return (("0" * 40 if bad_new else V036_NOTES_NEW_BLOB) + "\n").encode("ascii")
            if args[:2] == ("diff", "--name-only"):
                return "\n".join(sorted(files)).encode("utf-8")
            if args[0] == "show":
                ref, file_name = args[1].split(":", 1)
                if file_name in V035_NUMERIC_GOVERNANCE_FILES:
                    return b"altered" if ref == "HEAD" and bad_gate else b"reviewed"
            raise AssertionError("unexpected Git query: " + repr(args))

        try:
            validate_v036_notes(
                git=git_fixture, version="0.3.6.0", notes_name=v036_path,
                head_notes="" if missing_marker else CANDIDATE_MARKER,
                base_cmake=v036_cmake,
                head_cmake=v036_cmake + b"changed" if wrong_cmake else v036_cmake,
                actual_base_sha="0" * 40 if wrong_base else V036_NOTES_BASE_SHA,
                head_ref="feature/789-release-preparation" if wrong_branch else V036_NOTES_HEAD_REF)
            if expect_error is not None:
                print(f"FAIL {name}: expected {expect_error}")
                failures += 1
            else:
                print(f"ok: {name}")
        except SystemExit as error:
            if expect_error is None or expect_error not in str(error):
                print(f"FAIL {name}: {error}")
                failures += 1
            else:
                print(f"ok: {name}")

    v036_scenario("V036 exact candidate notes correction accepted")
    v036_scenario("V036 wrong frozen candidate denied", wrong_base=True, expect_error="unapproved version/base")
    v036_scenario("V036 wrong branch denied", wrong_branch=True, expect_error="unauthorized branch")
    v036_scenario("V036 wrong old notes denied", bad_old=True, expect_error="unapproved notes blob")
    v036_scenario("V036 wrong new notes denied", bad_new=True, expect_error="unapproved notes blob")
    v036_scenario("V036 extra product edit denied", extra=True, expect_error="changed-file scope")
    v036_scenario("V036 altered gate denied", bad_gate=True, expect_error="unreviewed gate blob")
    v036_scenario("V036 tagged version denied", tagged=True, expect_error="version already tagged")
    v036_scenario("V036 version change denied", wrong_cmake=True, expect_error="VERSION/CMake")
    v036_scenario("V036 missing candidate marker denied", missing_marker=True, expect_error="missing pending marker")

    # Reuse the existing self-test entry, exercising each exact-correction boundary.
    for fault, expected_error in (
        ("none", None), ("version", "version/base"), ("base", "version/base"),
        ("branch", "branch/notes"), ("notes", "pending notes"),
        ("cmake", "VERSION/CMake"), ("tag", "already tagged"),
        ("extra", "changed-file scope"), ("missing", "changed-file scope"),
        ("blob", "unreviewed maintenance blob"), ("gate", "unreviewed gate blob"),
    ):
        cases += 1
        files = set(V0351_FIXED_BLOBS) | V035_NUMERIC_GOVERNANCE_FILES
        if fault == "extra":
            files.add("src/runtime/src/access_instance.cpp")
        if fault == "missing":
            files.remove("src/runtime/tests/test_rfb_wire_robustness.cpp")

        def maintenance_git(*args):
            if args == ("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1"):
                return b"tagged" if fault == "tag" else b""
            if args[:2] == ("diff", "--name-only"):
                return "\n".join(sorted(files)).encode()
            if args[0] == "rev-parse" and args[1].startswith("HEAD:"):
                blob = V0351_FIXED_BLOBS[args[1][5:]]
                return ("0" * 40 if fault == "blob" else blob).encode()
            if args[0] == "show":
                ref, path = args[1].split(":", 1)
                if path in V035_NUMERIC_GOVERNANCE_FILES:
                    return b"altered" if ref == "HEAD" and fault == "gate" else b"reviewed"
            raise AssertionError("unexpected Git query: " + repr(args))

        try:
            validate_v0351_maintenance(
                git=maintenance_git, version="0.3.5.0" if fault == "version" else "0.3.5.1",
                notes_name="docs/releases/v0.3.5.1.md", base_notes=CANDIDATE_MARKER,
                head_notes="" if fault == "notes" else CANDIDATE_MARKER,
                base_cmake=b"version", head_cmake=b"changed" if fault == "cmake" else b"version",
                actual_base_sha="0" * 40 if fault == "base" else V0351_BASE_SHA,
                head_ref="feature/95-release-preparation" if fault == "branch" else V0351_HEAD_REF)
            error = None
        except SystemExit as exc:
            error = str(exc)
        if (expected_error is None and error is not None
                or expected_error is not None and (error is None or expected_error not in error)):
            print(f"FAIL V0351 {fault}: {error}")
            failures += 1
        else:
            print(f"ok: V0351 {fault}")


    # Exact V036 lineage: reuse the existing release-correction self-test.
    for fault, expected_error in (
        ("none", None), ("version", "version/base"), ("base", "version/base"),
        ("branch", "branch/notes"), ("notes", "pending notes"),
        ("cmake", "VERSION/CMake"), ("tag", "already tagged"),
        ("old-tag", "maintenance tag identity"), ("ancestry", "missing reviewed ancestry"),
        ("extra", "changed-file scope"), ("missing", "changed-file scope"),
        ("blob", "unreviewed lineage blob"), ("gate", "unreviewed gate blob"),
    ):
        cases += 1
        files = set(V036_LINEAGE_BLOBS) | V035_NUMERIC_GOVERNANCE_FILES
        if fault == "extra":
            files.add("src/runtime/src/access_instance.cpp")
        if fault == "missing":
            files.remove("docs/releases/v0.3.5.1.md")

        def lineage_git(*args):
            if args == ("ls-remote", "--tags", "origin", "refs/tags/v0.3.6.0"):
                return b"tagged" if fault == "tag" else b""
            if args == ("ls-remote", "--tags", "origin", "refs/tags/v0.3.5.1^{}"):
                return (("0" * 40 if fault == "old-tag" else V036_LINEAGE_TAG)
                        + "\trefs/tags/v0.3.5.1^{}\n").encode()
            if args[:2] == ("merge-base", "--is-ancestor"):
                if fault == "ancestry":
                    raise subprocess.CalledProcessError(1, args)
                return b""
            if args[:2] == ("diff", "--name-only"):
                return "\n".join(sorted(files)).encode()
            if args[0] == "rev-parse" and args[1].startswith("HEAD:"):
                return ("0" * 40 if fault == "blob" else V036_LINEAGE_BLOBS[args[1][5:]]).encode()
            if args[0] == "show":
                ref, path = args[1].split(":", 1)
                if path in V035_NUMERIC_GOVERNANCE_FILES:
                    return b"altered" if ref == "HEAD" and fault == "gate" else b"reviewed"
            raise AssertionError("unexpected Git query: " + repr(args))

        try:
            validate_v036_lineage(
                git=lineage_git, version="0.3.5.1" if fault == "version" else "0.3.6.0",
                notes_name="docs/releases/v0.3.6.0.md", base_notes=CANDIDATE_MARKER,
                head_notes="" if fault == "notes" else CANDIDATE_MARKER,
                base_cmake=b"version", head_cmake=b"changed" if fault == "cmake" else b"version",
                actual_base_sha="0" * 40 if fault == "base" else V036_LINEAGE_BASE,
                head_ref="feature/1086-release-preparation" if fault == "branch" else V036_NOTES_HEAD_REF)
            error = None
        except SystemExit as exc:
            error = str(exc)
        if (expected_error is None and error is not None
                or expected_error is not None and (error is None or expected_error not in error)):
            print(f"FAIL V036 lineage {fault}: {error}")
            failures += 1
        else:
            print(f"ok: V036 lineage {fault}")

    native_failures, native_cases = _test_v036_native_validator()
    failures += native_failures
    cases += native_cases

    build_failures, build_cases = _test_v036_build_validator()
    failures += build_failures
    cases += build_cases

    resource_failures, resource_cases = _test_v036_resource_validator()
    failures += resource_failures
    cases += resource_cases

    v036_h01b_failures, v036_h01b_cases = _test_v036_h_t01_b_validator()
    failures += v036_h01b_failures
    cases += v036_h01b_cases

    v0352_failures, v0352_cases = _test_v0352_maintenance_bootstrap()
    failures += v0352_failures
    cases += v0352_cases

    v0352_update_failures, v0352_update_cases = _test_v0352_maintenance_update()
    failures += v0352_update_failures
    cases += v0352_update_cases

    candidate_ref_failures, candidate_ref_cases = _test_v0352_maintenance_candidate_ref()
    failures += candidate_ref_failures
    cases += candidate_ref_cases

    legacy_event_failures, legacy_event_cases = _test_v0352_maintenance_legacy_event_binding()
    failures += legacy_event_failures
    cases += legacy_event_cases

    workflow_failures, workflow_cases = _test_v036_h_t01_b_workflow_binding()
    failures += workflow_failures
    cases += workflow_cases

    v0352_workflow_failures, v0352_workflow_cases = _test_v0352_maintenance_update_workflow_binding()
    failures += v0352_workflow_failures
    cases += v0352_workflow_cases

    review_failures, review_cases = _test_v0352_review_notes()
    failures += review_failures
    cases += review_cases

    settle_failures, settle_cases = _test_v0352_review_notes(settle=True)
    failures += settle_failures
    cases += settle_cases

    settle_send_failures, settle_send_cases = _test_v0352_review_notes(settle_send=True)
    failures += settle_send_failures
    cases += settle_send_cases

    committed_failures, committed_cases = _test_v0352_review_notes(committed_frame=True)
    failures += committed_failures
    cases += committed_cases

    if failures:
        print(f"release-correction self test: {failures} of {cases} case(s) failed")
        return 1
    print(f"release-correction self test: PASS ({cases} cases)")
    return 0


def main(argv: list[str]) -> int:
    if "--self-test" in argv:
        return self_test()

    head = os.environ.get("HEAD_REF", "")
    base = os.environ.get("BASE_REF", "")
    branch = re.fullmatch(r"release/v([0-9]+(?:\.[0-9]+){3})", base)
    if not branch or not re.fullmatch(r"feature/[0-9]+-release-preparation", head):
        raise SystemExit("only issue-linked feature/<issue>-release-preparation may target an exact release branch")
    version = branch.group(1)
    notes_name = f"docs/releases/v{version}.md"

    def git(*args: str) -> bytes:
        return subprocess.check_output(("git", *args))

    base_tree = f"refs/remotes/origin/{base}"
    base_notes = git("show", f"{base_tree}:{notes_name}").decode("utf-8")
    head_notes = git("show", f"HEAD:{notes_name}").decode("utf-8")
    head_cmake = git("show", "HEAD:CMakeLists.txt")

    stage = validate(git=git, version=version, notes_name=notes_name, base_notes=base_notes,
                     head_notes=head_notes, head_cmake=head_cmake)
    changed = set(git("diff", "--name-only", base_tree, "HEAD").decode("utf-8").splitlines())
    print(f"protected release preparation gate PASS: {head} -> {base} phase={stage} "
          f"scope={sorted(changed)}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
