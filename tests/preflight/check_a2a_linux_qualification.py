#!/usr/bin/env python3
"""Explicit actual-Kit developer qualification, not a default CI hardware test."""
import argparse
from pathlib import Path
import subprocess

def main():
    p = argparse.ArgumentParser()
    p.add_argument("--source", type=Path, required=True)
    p.add_argument("--qt-prefix", type=Path, required=True)
    p.add_argument("--work-dir", type=Path, required=True)
    p.add_argument("--include-path", default="")
    p.add_argument("--library-path", default="")
    p.add_argument("--sdk-prefix", type=Path)
    p.add_argument("--installed-only", action="store_true")
    args = p.parse_args()
    if args.installed_only and not args.sdk_prefix:
        p.error("--installed-only requires --sdk-prefix")
    source, kit = args.source.resolve(), args.qt_prefix.resolve()
    root = args.work_dir.resolve()
    root.mkdir(parents=True, exist_ok=False)
    base = ["-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_PREFIX_PATH={kit}",
            f"-DCMAKE_INCLUDE_PATH={args.include_path}", f"-DCMAKE_LIBRARY_PATH={args.library_path}"]
    a2 = "-DHYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX:BOOL=ON"
    gl = "-DHYREMOTE_EXPERIMENTAL_QUICK_GL_PBO:BOOL=ON"
    def check(name, flags, expected=None, src=source):
        r = subprocess.run(["cmake", "-S", str(src), "-B", str(root/name), *base, *flags],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        (root/(name+".log")).write_text(r.stdout)
        ok = r.returncode == 0 if expected is None else r.returncode != 0 and expected in r.stdout
        print(name, "PASS" if ok else "FAIL", "rc", r.returncode, flush=True)
        if not ok:
            raise RuntimeError(r.stdout[-2500:])
    if not args.installed_only:
        check("default-public", [])
        cache = (root/"default-public"/"CMakeCache.txt").read_text()
        assert "HYREMOTE_QUICK_GL_PBO_QUALIFY_6121_LINUX:BOOL=OFF" in cache
        assert "HYREMOTE_EXPERIMENTAL_QUICK_GL_PBO:BOOL=OFF" in cache
        check("exact-on", [a2, gl])
        # Configuration tests use actual product source and actual Qt Kit; no
        # modified Kit or user prefix. Foreign target injected only into isolated
        # configure (the file exists and has the same bytes but another root).
        check("bool-one", [a2.replace("=ON", "=1"), gl], "canonical BOOL")
        check("wrong-type", [a2.replace(":BOOL", ":STRING"), gl], "canonical BOOL")
        check("no-explicit-gl", [a2], "requires explicit HYREMOTE_EXPERIMENTAL")
        check("ordinary-explicit-gl", [gl], "requires exact Qt6.8.3")
        check("a0-conflict", [a2, gl, "-DHYREMOTE_QPA_QUALIFY_6121=ON"], "QPA qualification")
        check("activity-conflict", [a2, gl, "-DHYREMOTE_EXPERIMENTAL_QUICK_ACTIVITY_WAKE=ON"], "dedicated development")
        check("d3d-conflict", [a2, gl, "-DHYREMOTE_EXPERIMENTAL_QUICK_D3D11_STAGING=ON"], "dedicated development")
        check("debug", [a2, gl, "-DCMAKE_BUILD_TYPE=Debug"], "single-config Release")
        check("missing-private", [a2, gl, "-DCMAKE_DISABLE_FIND_PACKAGE_Qt6QuickPrivate=ON"], "QuickPrivate")
    import shutil
    shadow = root/"foreign-qt"
    shadow.mkdir()
    shutil.copy2(kit/"lib/libQt6Quick.so.6.12.1", shadow/"libQt6Quick.so.6.12.1")
    if not args.installed_only:
        wrapper = root/"foreign-source"
        wrapper.mkdir()
        (wrapper/"CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.21)
    project(A2aForeign LANGUAGES C CXX)
    find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Core Gui Quick)
    set_target_properties(Qt6::Quick PROPERTIES IMPORTED_LOCATION_RELEASE "{shadow}/libQt6Quick.so.6.12.1")
    add_subdirectory("{source}" product)
    ''')
        check("foreign-qt-binary", [a2, gl], "foreign or unqualified Kit payload", wrapper)
        wrapper2 = root/"foreign-private-source"
        wrapper2.mkdir()
        (wrapper2/"CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.21)
    project(A2aForeignPrivate LANGUAGES C CXX)
    find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Core Gui Quick CorePrivate GuiPrivate QuickPrivate)
    set_property(TARGET Qt6::QuickPrivate APPEND PROPERTY INTERFACE_INCLUDE_DIRECTORIES "{shadow}")
    add_subdirectory("{source}" product)
    ''')
        check("foreign-private-header", [a2, gl], "foreign private include/link interface", wrapper2)
    if args.sdk_prefix:
        consumer = root/"consumer-source"
        consumer.mkdir()
        (consumer/"CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.21)
project(A2aConsumer LANGUAGES CXX)
find_package(HyRemote CONFIG REQUIRED PATHS "{args.sdk_prefix.resolve()}" NO_DEFAULT_PATH)
if(NOT HyRemote_QUICK_GL_A2_QUALIFICATION_ONLY OR TARGET Qt6::QuickPrivate)
  message(FATAL_ERROR "A2a installed consumer metadata/private isolation")
endif()
''')
        check("installed-same-kit", [], src=consumer)
        wrong = root/"consumer-wrong-source"
        wrong.mkdir()
        (wrong/"CMakeLists.txt").write_text(f'''cmake_minimum_required(VERSION 3.21)
project(A2aWrongConsumer LANGUAGES CXX)
find_package(Qt6 6.12.1 EXACT REQUIRED COMPONENTS Core Gui Quick)
set_target_properties(Qt6::Quick PROPERTIES IMPORTED_LOCATION_RELEASE "{shadow}/libQt6Quick.so.6.12.1")
find_package(HyRemote CONFIG REQUIRED PATHS "{args.sdk_prefix.resolve()}" NO_DEFAULT_PATH)
''')
        check("installed-foreign-kit", [], "foreign or unqualified Kit payload", wrong)
    print("A2A_QUALIFICATION_CONFIG_PASS")
if __name__ == "__main__":
    main()
