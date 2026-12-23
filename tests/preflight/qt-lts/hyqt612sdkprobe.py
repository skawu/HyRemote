"""Qualify one installed Windows SDK consumer's real RFB handshake, not physical viewing."""

from __future__ import annotations

import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import time


def read_exact(peer: socket.socket, count: int) -> bytes:
    data = bytearray()
    while len(data) < count:
        part = peer.recv(count - len(data))
        if not part:
            raise RuntimeError("RFB peer closed during handshake")
        data.extend(part)
    return bytes(data)


def windows_runtime_root(env: dict[str, str]) -> Path:
    # Windows os.environ normalizes keys to uppercase; a plain copied dict is
    # case-sensitive. Never guess a drive or inherit an SDK search directory.
    names = {key.upper(): value for key, value in env.items()}
    value = names.get("SYSTEMROOT") or names.get("WINDIR")
    if not value:
        raise RuntimeError("Windows SystemRoot/windir is absent from the runner environment")
    root = Path(value)
    if not root.is_absolute() or not root.is_dir() or not (root / "System32").is_dir():
        raise RuntimeError("Windows SystemRoot/windir does not identify the real OS runtime directories")
    return root


def main() -> None:
    evidence = Path(sys.argv[1]).resolve()
    matches = list(evidence.glob("*/installed-cpp-widgets/deployed/bin/hyremote-cpp-widgets-consumer.exe"))
    if len(matches) != 1:
        raise RuntimeError(f"expected one clean deployed consumer, found {len(matches)}")
    exe = matches[0]
    # The existing release-evidence fixture's 1.2 s event loop starts only after its listener
    # is Running. Poll on loopback while the process starts and complete one bounded handshake.
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    env = os.environ.copy()
    for name in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QML_IMPORT_PATH",
                 "QML2_IMPORT_PATH", "LD_LIBRARY_PATH", "QT_QPA_PLATFORM"):
        env.pop(name, None)
    root = windows_runtime_root(env)
    env["PATH"] = os.pathsep.join(map(str, (exe.parent, root / "System32", root)))
    env["HYREMOTE_CPP_CONSUMER_PORT"] = str(port)
    process = subprocess.Popen([str(exe)], cwd=exe.parent, env=env,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    try:
        deadline = time.monotonic() + 10
        while True:
            try:
                peer = socket.create_connection(("127.0.0.1", port), timeout=0.2)
                break
            except OSError:
                if time.monotonic() >= deadline or process.poll() is not None:
                    raise RuntimeError("installed consumer did not open its listener")
                time.sleep(0.02)
        with peer:
            peer.settimeout(2)
            if read_exact(peer, 12) != b"RFB 003.008\n":
                raise RuntimeError("unexpected RFB version")
            peer.sendall(b"RFB 003.008\n")
            count = read_exact(peer, 1)[0]
            if not count or 1 not in read_exact(peer, count):
                raise RuntimeError("unexpected security choices for default isolated fixture")
            peer.sendall(b"\x01")
            if read_exact(peer, 4) != b"\x00\x00\x00\x00":
                raise RuntimeError("RFB SecurityResult was not OK")
            peer.sendall(b"\x01")
            init = read_exact(peer, 24)
            width, height = struct.unpack(">HH", init[:4])
            name_length = struct.unpack(">I", init[20:24])[0]
            if not width or not height or name_length > 65536:
                raise RuntimeError("invalid RFB ServerInit")
            read_exact(peer, name_length)
        output, _ = process.communicate(timeout=10)
        if process.returncode or "HYREMOTE_CPP_WIDGETS_START=Running" not in output or \
                "HYREMOTE_CPP_WIDGETS_STOP=Stopped" not in output:
            raise RuntimeError(f"installed SDK lifecycle failed: {output}")
        result = (f"RFB_3_8_SERVER_INIT=PASS\nFRAMEBUFFER_SIZE={width}x{height}\n"
                  f"DEPLOYED_CONSUMER_EXIT={process.returncode}\nPHYSICAL_VIEWER=NOT_VERIFIED\n")
        Path("qt612-installed-rfb.txt").write_text(result + output, encoding="utf-8")
        print(result + output)
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)


if __name__ == "__main__":
    main()
