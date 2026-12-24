"""Verify the native Qt5/qmake installed C++ SDK and authenticated RFB loopback.

Only runner-owned output is used; never import the source SDK into the consumer.
The test password is generated in an isolated temporary fixture, not logged.
This is installed SDK evidence, not physical Viewer or release qualification.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import secrets
import shutil
import socket
import subprocess
import tempfile
import time

from PIL import Image
from vncdotool import api


def run(args, cwd, env):
    subprocess.run([str(x) for x in args], cwd=cwd, env=env, check=True)


def native_msvc_environment(env, qt_bin, crypto_bin):
    # Git Bash prepends its own usr/bin, which contains POSIX link.exe. qmake's
    # generated MSVC Makefile dispatches plain `link`, so rely on the selected
    # vcvars toolset rather than whichever executable happens to be first.
    # Windows os.environ uppercases keys; copy() returns an ordinary case-sensitive dict.
    value = env.get('VCTOOLSINSTALLDIR')
    if not value or env.get('VSCMD_ARG_TGT_ARCH', '').lower() != 'x64':
        raise RuntimeError('The x64 MSVC developer environment is not initialized')
    toolset = Path(value).resolve()
    tool_bin = toolset / 'bin/Hostx64/x64'
    tools = {name: tool_bin / (name + '.exe') for name in ('cl', 'nmake', 'link')}
    if not all(path.is_file() for path in tools.values()):
        raise RuntimeError('Selected x64 MSVC toolset is incomplete')
    env['PATH'] = os.pathsep.join(map(str, (tool_bin, qt_bin, crypto_bin, env.get('PATH', ''))))
    for name, expected in tools.items():
        resolved = shutil.which(name + '.exe', path=env['PATH'])
        if not resolved or Path(resolved).resolve() != expected.resolve():
            raise RuntimeError(f'MSVC {name}.exe would be resolved from a different toolset')
    print(f'MSVC_TOOLSET={toolset.name}; cl/nmake/link from one native x64 toolset', flush=True)
    return tools['nmake']


def verify_frame(path):
    # Fixture has a 480x320 client surface: dominant #c0392b red with white label text.
    # A PNG container, black frame or wrong window is not product evidence.
    with Image.open(path) as image:
        if image.size != (480, 320):
            raise RuntimeError(f'Unexpected fixture framebuffer size: {image.size}')
        pixels = image.convert('RGB').getdata()
        red = white = 0
        for r, g, b in pixels:
            red += int(r >= 160 and g <= 100 and b <= 100 and r >= g + 60)
            white += int(r >= 220 and g >= 220 and b >= 220)
        if red < 480 * 320 * 0.6 or white < 30:
            raise RuntimeError('Authenticated RFB frame did not contain the expected fixture background and text')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--qt-prefix', type=Path, required=True)
    parser.add_argument('--openssl-prefix', type=Path, required=True)
    parser.add_argument('--work-root', type=Path, required=True)
    parser.add_argument('--source-sha', required=True)
    args = parser.parse_args()
    if os.name != 'nt':
        raise RuntimeError('This evidence requires Windows MSVC, not a simulated Qt5 environment')
    repo = Path(__file__).resolve().parents[2]
    qt = args.qt_prefix.resolve()
    openssl = args.openssl_prefix.resolve()
    actual_sha = subprocess.check_output(['git', '-C', str(repo), 'rev-parse', 'HEAD'], text=True).strip()
    if actual_sha != args.source_sha:
        raise RuntimeError('Source SHA mismatch')
    bin_dir = qt / 'bin'
    qmake = bin_dir / 'qmake.exe'
    qt_version = subprocess.check_output([str(qmake), '-query', 'QT_VERSION'], text=True).strip()
    if qt_version != '5.15.2' or not (openssl / 'include/openssl/evp.h').is_file() or not (openssl / 'lib/libcrypto.lib').is_file():
        raise RuntimeError('Exact Qt5.15.2 Kit and matching OpenSSL development files required')
    base = args.work_root.resolve()
    base.mkdir(parents=True, exist_ok=False)
    prefix = base / 'sdk'
    sdk_build = base / 'sdk-build'
    consumer_src = base / 'consumer-src'
    consumer_build = base / 'consumer-build'
    deploy = base / 'deployed'
    for directory in (sdk_build, consumer_src, consumer_build, deploy):
        directory.mkdir()
    env = os.environ.copy()
    env.update(HYREMOTE_PREFIX=str(prefix), HYREMOTE_SOURCE_SHA=actual_sha,
               HYREMOTE_WITH_TRANSPORT_SECURITY='1', OPENSSL_ROOT=str(openssl))
    nmake = native_msvc_environment(env, bin_dir, openssl / 'bin')
    run([qmake, repo / 'hyremote.pro', 'CONFIG+=release', 'CONFIG-=debug'], sdk_build, env)
    run([nmake], sdk_build, env)
    run([nmake, 'install'], sdk_build, env)
    for relative in ('include/HyRemote/RemoteAccess.h', 'include/HyRemote/RemoteAccessExport.h',
                     'lib/HyRemoteRemoteAccess.lib', 'lib/HyRemoteRemoteAccess.dll',
                     'lib/cmake/HyRemote/hyremote.pri'):
        if not (prefix / relative).is_file():
            raise RuntimeError(f'Installed SDK file missing: {relative}')
    if (prefix / 'HYREMOTE-MANIFEST.txt').exists():
        raise RuntimeError('Native qmake prefix must not masquerade as a CMake SDK manifest')
    for filename in ('main.cpp', 'app.pro'):
        shutil.copy2(Path(__file__).with_name(filename), consumer_src / filename)
    # These are independent application sources and an independently installed prefix.
    run([qmake, consumer_src / 'app.pro', 'CONFIG+=release', 'CONFIG-=debug'], consumer_build, env)
    run([nmake], consumer_build, env)
    exe = deploy / 'hyremote-qmake-consumer.exe'
    shutil.copy2(consumer_build / 'release' / exe.name, exe)
    shutil.copy2(prefix / 'lib/HyRemoteRemoteAccess.dll', deploy)
    crypto = list((openssl / 'bin').glob('libcrypto*.dll'))
    if len(crypto) != 1:
        raise RuntimeError('Expected one matching dynamic Crypto runtime')
    run([bin_dir / 'windeployqt.exe', '--release', '--no-translations', exe], deploy, env)
    shutil.copy2(crypto[0], deploy)  # retain the exact Crypto DLL after deployment
    if not (deploy / 'platforms/qwindows.dll').is_file():
        raise RuntimeError('Installed consumer lacks the deployed Windows Qt platform plugin')
    clean = os.environ.copy()
    for key in list(clean):
        if key.upper().startswith(('QT_', 'QML_', 'QML2_', 'HYREMOTE_')):
            clean.pop(key)
    root = Path(os.environ['SYSTEMROOT'])
    if not root.is_absolute() or not (root / 'System32').is_dir():
        raise RuntimeError('Invalid Windows SystemRoot')
    clean['PATH'] = os.pathsep.join(map(str, (deploy, root / 'System32', root)))
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as reserved:
        reserved.bind(('127.0.0.1', 0))
        port = reserved.getsockname()[1]
    with tempfile.TemporaryDirectory(prefix='hyremote-qmake-auth-', dir=base) as temp:
        auth = Path(temp)
        password = secrets.token_hex(4)
        (auth / 'password.txt').write_text(password + '\n', encoding='ascii')
        config = auth / 'security.conf'
        config.write_text('version=1\ncredentialId=ci-test\npasswordFile=password.txt\n', encoding='ascii')
        clean.update(HYREMOTE_QMAKE_CONSUMER_PORT=str(port), HYREMOTE_QMAKE_EXPECTED_SOURCE_SHA=actual_sha,
                     HYREMOTE_QMAKE_SECURITY_CONFIG=str(config), HYREMOTE_QMAKE_CONSUMER_WAIT_MS='15000',
                     HYREMOTE_QMAKE_CONSUMER_HOLD_MS='2000', HYREMOTE_STATE_DIR=str(auth / 'state'))
        (auth / 'state').mkdir()
        process = subprocess.Popen([str(exe)], cwd=deploy, env=clean,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        try:
            deadline = time.monotonic() + 12
            while True:
                try:
                    peer = socket.create_connection(('127.0.0.1', port), timeout=0.2)
                    break
                except OSError:
                    if process.poll() is not None:
                        output, _ = process.communicate(timeout=2)
                        raise RuntimeError('Deployed authenticated consumer exited before listening:\n' + output.replace(password, '<redacted>'))
                    if time.monotonic() >= deadline:
                        raise RuntimeError('Deployed authenticated consumer did not open its listener')
                    time.sleep(0.05)
            # Read the server's actual security offer, not merely SECURITY_ENABLED text.
            # The authenticated fixture must never advertise SecurityType None.
            with peer:
                peer.settimeout(2)
                with peer.makefile('rb') as wire:
                    if wire.read(12) != b'RFB 003.008\n':
                        raise RuntimeError('Unexpected RFB server version')
                    peer.sendall(b'RFB 003.008\n')
                    count = wire.read(1)
                    if count != b'\x01' or wire.read(1) != b'\x02':
                        raise RuntimeError('Authenticated listener did not offer exclusively VNC Authentication')
            # An independent standard VNC client must authenticate and read a real framebuffer.
            try:
                with api.connect(f'127.0.0.1::{port}', password=password, timeout=6) as client:
                    frame = auth / 'frame.png'
                    client.captureScreen(str(frame))
                    verify_frame(frame)
                    time.sleep(0.2)
            finally:
                # Disconnect alone does not stop vncdotool's Twisted reactor/thread pool.
                # Match the existing product-fit driver's official cleanup on success and failure.
                print('VNC_CLIENT_REACTOR_SHUTDOWN=BEGIN', flush=True)
                api.shutdown()
            print('VNC_CLIENT_REACTOR_SHUTDOWN=PASS', flush=True)
            output, _ = process.communicate(timeout=10)
            requirements = ('HYREMOTE_QMAKE_CONSUMER_START=Running',
                            'HYREMOTE_QMAKE_CONSUMER_STATUS_SUBSCRIPTION=PASS',
                            'HYREMOTE_QMAKE_CONSUMER_SAW_CLIENT=1',
                            'HYREMOTE_QMAKE_CONSUMER_STOP=Stopped',
                            'HYREMOTE_QMAKE_CONSUMER_QT_VERSION=5.15.2', actual_sha)
            if process.returncode != 0 or not all(x in output for x in requirements):
                raise RuntimeError('Installed qmake consumer lifecycle/status evidence failed:\n' + output.replace(password, '<redacted>'))
            # Never preserve password/config/frame or raw error text from the auth fixture.
            markers = ('HYREMOTE_QMAKE_CONSUMER_START=', 'HYREMOTE_QMAKE_CONSUMER_BUILD_IDENTITY=',
                       'HYREMOTE_QMAKE_CONSUMER_BUILD_SOURCE_ORIGIN=', 'HYREMOTE_QMAKE_CONSUMER_QT_VERSION=',
                       'HYREMOTE_QMAKE_CONSUMER_PLATFORM=', 'HYREMOTE_QMAKE_CONSUMER_PORT=',
                       'HYREMOTE_QMAKE_CONSUMER_STATUS_SUBSCRIPTION=', 'HYREMOTE_QMAKE_CONSUMER_CLIENTS_ON_CONNECT=',
                       'HYREMOTE_QMAKE_CONSUMER_SAW_CLIENT=', 'HYREMOTE_QMAKE_CONSUMER_CLIENTS_AT_END=',
                       'HYREMOTE_QMAKE_CONSUMER_STOP=')
            public_output = '\n'.join(line for line in output.splitlines() if line.startswith(markers))
            result = (f'SOURCE_SHA={actual_sha}\nQT_VERSION={qt_version}\n'
                      'NATIVE_QMAKE_INSTALL=PASS\nINDEPENDENT_QMAKE_CONSUMER=PASS\n'
                      'RFB_SECURITY_VNC_ONLY=PASS\nAUTHENTICATED_RFB_FRAME=PASS\n'
                      'FRAMEBUFFER_SIZE=480x320\nVNC_CLIENT_REACTOR_SHUTDOWN=PASS\n'
                      'PHYSICAL_VIEWER=NOT_VERIFIED\n' + public_output + '\n')
            if password in result:
                raise RuntimeError('Secret appeared in evidence; suppress output')
            (base / 'evidence.txt').write_text(result, encoding='utf-8')
            print(result)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)


if __name__ == '__main__':
    main()
