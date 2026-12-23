#!/usr/bin/env python3
"""Advisory source naming audit for HyRemote.

Checks the documented rules in docs/internal/naming-conventions.md and
docs/internal/repository-layout.md. It does not rename or reformat anything.

Usage:
  python3 .github/scripts/check_source_naming.py --repo .
  python3 .github/scripts/check_source_naming.py --self-test
"""

from __future__ import annotations

import argparse
import re
import sys
import tempfile
from pathlib import Path

LOWERCASE_SOURCE = re.compile(r"^hy[a-z0-9]+(?:_[a-z0-9]+)*$")
PUBLIC_HEADER = re.compile(r"^[A-Z][A-Za-z0-9]*\.h$")
HEADER_GUARD = re.compile(
    r"^\s*#\s*ifndef[ \t]+([A-Za-z_]\w*)[ \t]*\r?\n"
    r"\s*#\s*define[ \t]+\1[ \t]*$",
    re.MULTILINE,
)
HEADER_GUARD_END = re.compile(r"^\s*#\s*endif\b[^\n]*\s*\Z", re.MULTILINE)

# Existing QML registration paths and Core interface paths are compatibility exceptions.
# They are exact paths, not permission to add new exceptions.
GRANDFATHERED = {
    "src/integrations/qml/QmlRemoteAccess.cpp",
    "src/integrations/qml/QmlRemoteAccess.h",
    "src/integrations/qml/QmlRemoteAccessDiagnostics.cpp",
}

CORE_INTERFACE_HEADERS = {
    "src/core/include/hyremote/core/" + name + ".hpp"
    for name in ("capabilities", "capture_source", "frame", "hyremote_core",
                 "input", "session", "storage", "transport", "types")
}
PUBLIC_HEADER_ROOT = "src/integrations/cpp/include/HyRemote/"
FIXED_SOURCE_NAMES = {"main.cpp"}
PRIVATE_LIBRARY_ROOTS = (
    "src/core/src/", "src/runtime/src/", "src/integrations/cpp/src/",
    "src/integrations/generic/", "src/integrations/qpa/",
)


def is_private_library_header(relative: str) -> bool:
    return relative.startswith(PRIVATE_LIBRARY_ROOTS) and "/tests/" not in relative


def is_public_header(relative: str) -> bool:
    return relative.startswith(PUBLIC_HEADER_ROOT)


def should_check_source(relative: str) -> bool:
    return (
        relative.startswith("src/")
        or relative.startswith("tests/")
        or relative.startswith("tools/")
        or relative.startswith("examples/")
        or "/tests/" in relative
    )


def check_repo(root: Path, added_files: set[str] | None = None) -> list[str]:
    findings: list[str] = []
    for path in sorted(root.rglob("*")):
        if not path.is_file():
            continue
        relative = path.relative_to(root).as_posix()
        top = relative.split("/", 1)[0]
        if top == "build" or top.startswith("build-") or "/build/" in relative:
            continue
        suffix = path.suffix
        if suffix not in {".cpp", ".hpp", ".h"}:
            continue

        compatibility_path = relative in GRANDFATHERED or relative in CORE_INTERFACE_HEADERS
        # Keep the added-files input for the existing CI entry; migrated files
        # must also be audited because Git reports renames separately from additions.
        if added_files is not None and relative in added_files:
            compatibility_path = False
        private_header = suffix in {".hpp", ".h"} and is_private_library_header(relative)
        if is_public_header(relative):
            if not PUBLIC_HEADER.match(path.name):
                findings.append(
                    f"{relative}: public header must be PascalCase .h "
                    f"(for example RemoteAccess.h)"
                )
        elif should_check_source(relative) and not compatibility_path:
            if path.name not in FIXED_SOURCE_NAMES and (
                not LOWERCASE_SOURCE.match(path.stem)
            ):
                findings.append(f"{relative}: project-owned source/test file must use lowercase hy naming")
            if private_header and not path.name.endswith("_p.h"):
                findings.append(f"{relative}: private library header must use _p.h")

        if suffix in {".hpp", ".h"}:
            text = path.read_text(encoding="utf-8", errors="replace")
            guard = HEADER_GUARD.search(text)
            has_guard = bool(guard and HEADER_GUARD_END.search(text, guard.end()))
            if private_header and not compatibility_path:
                if not has_guard:
                    findings.append(f"{relative}: private library header must use an include guard")
            elif "#pragma once" not in text and not has_guard:
                findings.append(f"{relative}: header must use #pragma once or an include guard")
    return findings


def self_test() -> int:
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        files = {
            "src/runtime/src/transport/hygood.cpp": "",
            "src/runtime/src/transport/hygood_win.cpp": "",
            "src/runtime/src/transport/legacy_file.cpp": "",
            "src/runtime/src/transport/hy_bad.cpp": "",
            "src/runtime/src/transport/BadFile.cpp": "",
            "src/runtime/src/transport/hyold.hpp": "#pragma once\n",
            "src/runtime/src/transport/hymissingguard_p.h": "#ifndef X\n",
            "src/integrations/qml/QmlRemoteAccess.cpp": "",
            "src/core/include/hyremote/core/frame.hpp": "#pragma once\n",
            "src/core/include/hyremote/core/new_interface.hpp": "#pragma once\n",
            "src/integrations/cpp/include/HyRemote/RemoteAccess.h": "#pragma once\n",
            "src/integrations/cpp/include/HyRemote/remote_access.h": "#pragma once\n",
            "src/runtime/src/transport/hygood_p.h": "#ifndef HYGOOD_P_H\n#define HYGOOD_P_H\n#endif // HYGOOD_P_H\n",
            "src/runtime/src/transport/hybad_p.h": "#ifndef HYBAD_P_H\n#define OTHER\n#endif\n",
            "tests/hygoodtest.cpp": "",
            "tests/BadTest.cpp": "",
            "tests/hytestsupport.h": "#pragma once\n",
            "examples/main.cpp": "",
            "tools/hyremote-tool/new_tool_file.cpp": "",
            "tools/hyremote-tool/hytool.h": "#pragma once\n",
        }
        for relative, text in files.items():
            target = root / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text, encoding="utf-8")

        added_files = {"tools/hyremote-tool/new_tool_file.cpp"}
        findings = check_repo(root, added_files)
        expected = {
            "src/runtime/src/transport/legacy_file.cpp",
            "src/runtime/src/transport/hy_bad.cpp",
            "src/runtime/src/transport/BadFile.cpp",
            "src/runtime/src/transport/hyold.hpp",
            "src/runtime/src/transport/hymissingguard_p.h",
            "src/core/include/hyremote/core/new_interface.hpp",
            "src/integrations/cpp/include/HyRemote/remote_access.h",
            "src/runtime/src/transport/hybad_p.h",
            "tests/BadTest.cpp",
            "tools/hyremote-tool/new_tool_file.cpp",
        }
        actual = {finding.split(":", 1)[0] for finding in findings}
        if actual != expected:
            print("SELF_TEST=FAIL")
            print("EXPECTED=" + ",".join(sorted(expected)))
            print("ACTUAL=" + ",".join(sorted(actual)))
            return 1
        print("SELF_TEST=PASS")
        return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo", type=Path)
    parser.add_argument("--added-files", type=Path,
                        help="file containing repo-relative paths added by this change")
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return self_test()
    if not args.repo:
        parser.error("--repo or --self-test is required")
    if not args.repo.is_dir():
        parser.error(f"not a directory: {args.repo}")

    added_files: set[str] | None = None
    if args.added_files:
        if not args.added_files.is_file():
            parser.error(f"not a file: {args.added_files}")
        added_files = {
            line.strip()
            for line in args.added_files.read_text(encoding="utf-8").splitlines()
            if line.strip()
        }

    findings = check_repo(args.repo, added_files)
    print(f"FINDINGS={len(findings)}")
    for finding in findings:
        print(f"  {finding}")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
