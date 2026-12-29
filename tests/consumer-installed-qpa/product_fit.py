#!/usr/bin/env python3
"""Installed-SDK Transparent QPA deployment product-fit."""

from __future__ import annotations

import argparse
import os
import socket
import subprocess
import sys
import threading
import time
from pathlib import Path


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def collect_output(process: subprocess.Popen[str], lines: list[str]) -> threading.Thread:
    """Drain the child's output continuously.

    Waiting for RFB without reading the pipe could only report a return code or a socket error, which is
    what made the Linux abort and the Windows "alive but never ready" case opaque; it also risks blocking
    the child once the pipe buffer fills.
    """

    def run() -> None:
        if process.stdout is None:
            return
        for line in process.stdout:
            lines.append(line.rstrip("\r\n"))

    thread = threading.Thread(target=run, daemon=True)
    thread.start()
    return thread


def captured(lines: list[str]) -> str:
    return "\n".join(lines) if lines else "<no child output captured>"


def diagnostic_value(output: str, key: str) -> str:
    prefix = f"{key}="
    values = [line[len(prefix):].strip() for line in output.splitlines() if line.startswith(prefix)]
    require(values, f"diagnostic report is missing {key}:\n{output}")
    unique_values = set(values)
    require(len(unique_values) == 1, f"diagnostic report disagrees on {key}: {values!r}\n{output}")
    return values[0]


def read_rfb_banner(sock: socket.socket, deadline: float) -> bytes:
    banner = bytearray()
    while len(banner) < 12:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError(f"RFB banner timed out after {len(banner)}/12 bytes")
        sock.settimeout(remaining)
        try:
            chunk = sock.recv(12 - len(banner))
        except socket.timeout as error:
            raise TimeoutError(f"RFB banner timed out after {len(banner)}/12 bytes") from error
        if not chunk:
            raise RuntimeError(f"RFB peer closed after {len(banner)}/12 banner bytes")
        banner.extend(chunk)
    return bytes(banner)


def identities_correlate(build: str, deployment: str) -> bool:
    return bool(build and deployment and build != "unknown" and deployment != "unknown"
                and build == deployment)


def wait_for_rfb(port: int, process: subprocess.Popen[str], lines: list[str]) -> bytes:
    deadline = time.monotonic() + 8.0
    last_error: Exception | None = None
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(
                "consumer exited before RFB listener became ready: "
                f"{process.returncode}\n{captured(lines)}"
            )
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=min(0.5, remaining)) as sock:
                return read_rfb_banner(sock, min(deadline, time.monotonic() + 1.0))
        except RuntimeError as error:
            raise RuntimeError(f"{error}\n{captured(lines)}") from error
        except OSError as error:
            last_error = error
            time.sleep(max(0.0, min(0.05, deadline - time.monotonic())))
    raise RuntimeError(f"deployed QPA listener did not become ready: {last_error}\n{captured(lines)}")


def require_native_platform_plugin(app: Path) -> Path:
    prefix = app.parent.parent
    plugin_name = "qwindows.dll" if os.name == "nt" else "libqxcb.so"
    plugin = prefix / "plugins" / "platforms" / plugin_name
    require(plugin.is_file(), f"deployed native QPA delegate is missing: {plugin}")
    return plugin


def verify_linux_dependency_origins(app: Path, native_platform_plugin: Path) -> None:
    if os.name == "nt":
        return

    prefix = app.parent.parent
    qpa_plugins = sorted((prefix / "plugins" / "platforms").glob("*qhyremote*.so*"))
    require(len(qpa_plugins) == 1, f"expected one deployed qhyremote ELF under {prefix}, got {qpa_plugins}")

    artifacts = [app, qpa_plugins[0], native_platform_plugin]
    qml_dir = prefix / "qml" / "HyRemote"
    if qml_dir.is_dir():
        artifacts.extend(sorted(path for path in qml_dir.glob("*.so*") if path.is_file()))

    verifier = Path(__file__).resolve().parents[1] / "release-readiness" / "verify_linux_dependency_origin.py"
    require(verifier.is_file(), f"Linux dependency-origin verifier is missing: {verifier}")

    command = [sys.executable, str(verifier), "--prefix", str(prefix)]
    for artifact in artifacts:
        command.extend(["--artifact", str(artifact)])

    env = os.environ.copy()
    env.pop("LD_LIBRARY_PATH", None)
    result = subprocess.run(command, check=False, text=True, capture_output=True, env=env)
    if result.returncode != 0:
        raise RuntimeError(
            "deployed Linux dependency-origin verification failed:\n"
            + result.stdout
            + result.stderr
        )
    print(result.stdout, end="" if result.stdout.endswith("\n") else "\n")


def self_test() -> int:
    from unittest.mock import Mock

    sock = Mock(spec=socket.socket)
    sock.recv.side_effect = [b"RFB ", b"003.", b"008\n"]
    require(read_rfb_banner(sock, time.monotonic() + 1.0) == b"RFB 003.008\n",
            "fragmented banner did not reconstruct")
    require([call.args[0] for call in sock.recv.call_args_list] == [12, 8, 4],
            "reader did not request exactly the remaining bytes")
    for outcome, expected in ((b"", "peer closed"), (socket.timeout(), "timed out")):
        sock = Mock(spec=socket.socket)
        sock.recv.side_effect = [b"RFB ", outcome]
        try:
            read_rfb_banner(sock, time.monotonic() + 1.0)
        except (RuntimeError, TimeoutError) as error:
            require(expected in str(error) and "4/12" in str(error), str(error))
        else:
            raise RuntimeError(f"unexpected success: {expected}")
    for build, deployment, expected in (
        ("id", "id", True), ("", "", False), ("", "id", False),
        ("id", "", False), ("unknown", "unknown", False), ("id", "other", False),
    ):
        require(identities_correlate(build, deployment) == expected,
                f"incorrect identity verdict: {build!r}, {deployment!r}")
    print("PASS: QPA banner fragmentation, EOF, timeout and identity checks")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--self-test", action="store_true")
    parser.add_argument("--app", type=Path)
    parser.add_argument("--port", type=int, default=5992)
    parser.add_argument(
        "--expect-deployment-identity",
        choices=("correlated", "unknown"),
        default=None,
    )
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    if args.app is None:
        parser.error("--app is required unless --self-test is specified")

    app = args.app.resolve()
    require(app.exists(), f"deployed consumer not found: {app}")
    native_platform_plugin = require_native_platform_plugin(app)
    verify_linux_dependency_origins(app, native_platform_plugin)

    env = os.environ.copy()
    # Product-fit must prove the deployed tree is self-contained with respect to HyRemote/Qt SDK
    # lookup. Plugin/runtime/QML overrides are removed before the application process is created so
    # this same harness can validate both the ordinary E4 executable and the combined QML+QPA
    # deployment without relying on caller-shell cleanup.
    for variable in (
        "QT_PLUGIN_PATH",
        "QT_QPA_PLATFORM_PLUGIN_PATH",
        "QT_QPA_PLATFORM",
        "QML2_IMPORT_PATH",
        "QML_IMPORT_PATH",
        "LD_LIBRARY_PATH",
    ):
        env.pop(variable, None)

    if os.name == "nt":
        # Do not let an aqt/Visual Studio build-step PATH accidentally supply Qt or HyRemote DLLs.
        # Windows still searches the executable directory and normal system directories.
        system_root = Path(os.environ.get("SystemRoot", r"C:\Windows"))
        env["PATH"] = os.pathsep.join(
            [str(app.parent), str(system_root / "System32"), str(system_root)]
        )

    # Observability for this diagnostic, not a change to what is being proven: the deployed tree is still
    # exercised with every HyRemote/Qt lookup override removed above. Qt plugin debug output is what shows
    # whether the hyremote platform plugin was activated at all, and on Windows a Qt GUI application logs
    # to the debugger rather than the inherited pipe, so both flags are needed for the capture to be useful.
    env["QT_DEBUG_PLUGINS"] = "1"
    env["QT_FORCE_STDERR_LOGGING"] = "1"

    process = subprocess.Popen(
        [
            str(app),
            "--test-seconds", "6",
            "-platform", f"hyremote:hyremote-address=127.0.0.1:hyremote-port={args.port}",
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        # Keep the process working directory inside the deployment tree as well. On Windows this
        # closes the current-directory DLL search path; on Linux it prevents relative application
        # behavior from accidentally reaching the source/build workspace.
        cwd=str(app.parent),
        env=env,
    )

    lines: list[str] = []
    reader = collect_output(process, lines)

    try:
        first_banner = wait_for_rfb(args.port, process, lines)
        require(
            first_banner == b"RFB 003.008\n",
            f"unexpected first RFB banner: {first_banner!r}\n{captured(lines)}",
        )

        second_banner = wait_for_rfb(args.port, process, lines)
        require(
            second_banner == b"RFB 003.008\n",
            f"unexpected reconnect banner: {second_banner!r}\n{captured(lines)}",
        )

        result = process.wait(timeout=10)
        reader.join(timeout=1.0)
        output = captured(lines)
        require(result == 0, f"deployed QPA consumer exited with {result}:\n{output}")
        for required in (
            "INTEGRATION_ROUTE=qpa",
            "UI_FAMILY=widgets",
            "STATE=Running",
        ):
            require(required in output, f"deployed QPA diagnostic report is missing {required}:\n{output}")
        build_identity = diagnostic_value(output, "BUILD_IDENTITY")
        deployment_identity = diagnostic_value(output, "DEPLOYMENT_IDENTITY")
        if args.expect_deployment_identity == "correlated":
            require(
                identities_correlate(build_identity, deployment_identity),
                "installed QPA build/deployment identities do not correlate: "
                f"build={build_identity!r} deployment={deployment_identity!r}\n{output}",
            )
        elif args.expect_deployment_identity == "unknown":
            require(
                deployment_identity == "unknown",
                f"source QPA diagnostic report unexpectedly resolved deployment identity:\n{output}",
            )
        print(
            "PASS: deployed consumer -> qhyremote + native QPA delegate + shared RemoteAccess -> "
            "RFB reconnect + shared diagnostic report without SDK/plugin/QML/runtime-path overrides"
        )
        return 0
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
