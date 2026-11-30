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

SNAKE_CASE = re.compile(r"^[a-z0-9]+(?:_[a-z0-9]+)*$")
PUBLIC_HEADER = re.compile(r"^[A-Z][A-Za-z0-9]*\.h$")

# Existing V1 files that predate the snake_case rule. Do not use this list to
# approve new PascalCase files.
GRANDFATHERED = {
    "src/integrations/qml/QmlRemoteAccess.cpp",
    "src/integrations/qml/QmlRemoteAccess.h",
    "src/integrations/qml/QmlRemoteAccessDiagnostics.cpp",
}

PUBLIC_HEADER_ROOT = "src/integrations/cpp/include/HyRemote/"


def is_public_header(relative: str) -> bool:
    return relative.startswith(PUBLIC_HEADER_ROOT)


def should_check_source(relative: str) -> bool:
    return (
        relative.startswith("src/")
        or relative.startswith("tests/")
        or "/tests/" in relative
    )


def check_repo(root: Path) -> list[str]:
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

        if is_public_header(relative):
            if not PUBLIC_HEADER.match(path.name):
                findings.append(
                    f"{relative}: public header must be PascalCase .h "
                    f"(for example RemoteAccess.h)"
                )
        elif should_check_source(relative):
            if relative not in GRANDFATHERED and not SNAKE_CASE.match(path.stem):
                findings.append(
                    f"{relative}: new internal source/test file must be snake_case"
                )

        if suffix in {".hpp", ".h"}:
            text = path.read_text(encoding="utf-8", errors="replace")
            if "#pragma once" not in text:
                findings.append(f"{relative}: header must use #pragma once")
    return findings


def self_test() -> int:
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        files = {
            "src/runtime/src/transport/good_file.cpp": "",
            "src/runtime/src/transport/BadFile.cpp": "",
            "src/runtime/src/transport/good_header.hpp": "#pragma once\n",
            "src/runtime/src/transport/missing_guard.hpp": "#ifndef X\n",
            "src/integrations/qml/QmlRemoteAccess.cpp": "",
            "src/integrations/cpp/include/HyRemote/RemoteAccess.h": "#pragma once\n",
            "src/integrations/cpp/include/HyRemote/remote_access.h": "#pragma once\n",
            "tests/good_test.cpp": "",
            "tests/BadTest.cpp": "",
        }
        for relative, text in files.items():
            target = root / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text, encoding="utf-8")

        findings = check_repo(root)
        expected = {
            "src/runtime/src/transport/BadFile.cpp",
            "src/runtime/src/transport/missing_guard.hpp",
            "src/integrations/cpp/include/HyRemote/remote_access.h",
            "tests/BadTest.cpp",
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
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args()

    if args.self_test:
        return self_test()
    if not args.repo:
        parser.error("--repo or --self-test is required")
    if not args.repo.is_dir():
        parser.error(f"not a directory: {args.repo}")

    findings = check_repo(args.repo)
    print(f"FINDINGS={len(findings)}")
    for finding in findings:
        print(f"  {finding}")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
