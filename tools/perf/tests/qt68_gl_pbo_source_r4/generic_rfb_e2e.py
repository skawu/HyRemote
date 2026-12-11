#!/usr/bin/env python3
"""R4 NON-PRODUCT Linux Generic/OpenGL-RHI source→Session→RFB full-pixel smoke.

Starts an ordinary Qt-only QQuickView via the real deployed Generic plugin and
reads a real RFB 3.8 framebuffer using the maintained vncdotool Viewer library.
This is a virtual desktop/Xvfb CI test, NOT physical RealVNC or EGLFS proof.
"""
from __future__ import annotations
import argparse
import json
import os
from pathlib import Path
import socket
import statistics
import subprocess
import sys
import tempfile
import time

from PIL import Image
from vncdotool import api


def require(ok, msg):
    if not ok:
        raise RuntimeError(msg)


def free_port():
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return int(sock.getsockname()[1])


def wait_listener(proc, port, deadline):
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"Qt host quit before RFB listen; exit={proc.returncode}")
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                return
        except OSError:
            time.sleep(0.1)
    raise RuntimeError("Qt Generic RFB listener did not become reachable")


def sample(path):
    with Image.open(path) as im:
        rgb = im.convert("RGB")
        return rgb.size, rgb.getpixel((8, 8)), rgb.getpixel((rgb.width - 9, rgb.height - 9))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--arm", choices=["OFF", "ON"], required=True)
    parser.add_argument("--scale-factor", type=float, default=1.0)
    args = parser.parse_args()
    require(args.scale_factor in (1.0, 1.5),
            "supported deterministic DPR fixture scale factors are 1.0 and 1.5")

    require(args.exe.is_file(), f"installed Qt-only app missing: {args.exe}")
    args.out.parent.mkdir(parents=True, exist_ok=True)
    port = free_port()
    env = os.environ.copy()
    env["QT_SCALE_FACTOR"] = str(args.scale_factor)
    env["HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF"] = "1"
    require(env.get("QSG_RHI_BACKEND") == "opengl",
            "This test qualifies only exact Qt6.8.3 OpenGL RHI")
    cmd = [str(args.exe.resolve()), "-plugin", f"hyremote:port={port}", "--test-seconds", "30"]
    harness_started = time.monotonic()
    with tempfile.TemporaryDirectory(prefix="hyremote-r4-generic-") as temp:
        logpath = args.out.parent / f"generic-{args.arm.lower()}-host.log"
        with logpath.open("w", encoding="utf-8") as log:
            proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT,
                                    env=env, text=True, start_new_session=True)
            try:
                wait_listener(proc, port, time.monotonic() + 12)
                # The app must render while the listener is bootstrapping. A
                # bounded startup settlement is allowed, not an A/B sampling
                # workaround or arbitrary retries until color happens to pass.
                time.sleep(0.5)
                png = Path(temp) / "viewer-frame.png"
                colors = set()
                frames_observed = 0
                initial_frame_started = time.monotonic()
                with api.connect(f"127.0.0.1::{port}", password=None, timeout=12) as viewer:
                    # One real framebuffer frame first, then repeatedly sample
                    # *the same connected RFB client* as ordinary QML Timer
                    # drives new Scene Graph pixels. Do not infer all source
                    # events were seen: this is a bounded delivery smoke.
                    viewer.captureScreen(str(png))
                    # Includes TCP/RFB connect, handshake, the complete framebuffer
                    # update, decode and PNG write. It is not physical display paint.
                    initial_connect_to_frame_png_s = time.monotonic() - initial_frame_started
                    for index in range(12):
                        if index:
                            time.sleep(0.3)
                        current = Path(temp) / f"dynamic-{index}.png"
                        viewer.captureScreen(str(current))
                        with Image.open(current) as frame:
                            rgb = frame.convert("RGB")
                            # Generic/Automatic Composite is frozen at one
                            # output pixel per logical canvas unit (#806).
                            # Its source child may render at DPR>1, but final
                            # framebuffer and marker coordinates remain 1x.
                            marker_point = (245, 140)
                            require(marker_point[0] < rgb.width
                                    and marker_point[1] < rgb.height,
                                    f"DPR capture produced undersized RFB image: "
                                    f"scale={args.scale_factor} frame={rgb.size} "
                                    f"expected=(460,190) under #806 logical composite contract "
                                    f"marker={marker_point}")
                            marker = rgb.getpixel(marker_point)
                        red = (0xdf, 0x25, 0x34)
                        green = (0x25, 0xd2, 0x42)
                        if all(abs(x-y) <= 8 for x, y in zip(marker, red)):
                            colors.add("red")
                        elif all(abs(x-y) <= 8 for x, y in zip(marker, green)):
                            colors.add("green")
                        else:
                            raise RuntimeError(
                                f"RFB dynamic marker has unexpected pixel {marker} at sample {index}")
                        frames_observed += 1
                shape, top_left, bottom_right = sample(png)
                require(colors == {"red", "green"},
                        f"Real VNC did not display both independent QML source states: {colors}")
                expected_size = (460, 190)  # approved Generic/QPA composite pixel grid #806
                require(shape == expected_size,
                        f"incorrect RFB logical composite framebuffer size at screen DPR={args.scale_factor}: "
                        f"actual={shape} expected={expected_size}")
                reconnect_connect_to_frame_png_s = None
                if args.scale_factor != 1.0:
                    # The reported Windows DPR failure also closed the listener
                    # after the original RFB session reset. Exercise a NEW
                    # connection to the same still-alive Host in the same run.
                    reconnect_frame_started = time.monotonic()
                    with api.connect(f"127.0.0.1::{port}", password=None, timeout=12) as reconnect:
                        reconnect_png = Path(temp) / "reconnected-dpr.png"
                        reconnect.captureScreen(str(reconnect_png))
                        # Includes the new TCP/RFB connection and its first complete
                        # framebuffer PNG, not the preceding dynamic-sampling phase.
                        reconnect_connect_to_frame_png_s = time.monotonic() - reconnect_frame_started
                        reconnect_size, _, _ = sample(reconnect_png)
                        require(reconnect_size == expected_size,
                                f"DPR reconnect pixel size changed: {reconnect_size}")
                expected = (0x20, 0x27, 0x33)
                require(all(abs(a - b) <= 3 for a,b in zip(top_left, expected)),
                        f"actual RFB pixel mismatch top-left={top_left}, expected={expected}")
                require(all(abs(a - b) <= 3 for a,b in zip(bottom_right, expected)),
                        f"actual RFB pixel mismatch bottom-right={bottom_right}, expected={expected}")
                harness_total_elapsed_s = time.monotonic() - harness_started
                log.flush()
                trace = logpath.read_text(encoding="utf-8")
                require("APP_READY" in trace and "PLATFORM_NAME=xcb" in trace,
                        "Generic activation did not preserve the original xcb platform")
                require(trace.count("HYREMOTE_R4_QML_SOURCE_PHASE=") >= 2,
                        "Qt QML independent source Timer did not produce two real changes")
                if args.scale_factor == 1.5:
                    require("HYREMOTE_R4_QML_SCREEN_DPR=1.5" in trace,
                            "Qt Quick test Screen did not report requested 1.5 DPR; "
                            "cannot claim high-DPI coverage")
                native_accepted = trace.count("HYREMOTE_QUICK_ACCEPTED_FRAME=NATIVE")
                public_accepted = trace.count("HYREMOTE_QUICK_ACCEPTED_FRAME=PUBLIC")
                if args.arm == "ON":
                    require("HYREMOTE_EXPERIMENTAL_QUICK_CAPTURE=GL_RHI_PBO_SOURCE" in trace,
                            "ON product did not select the real experimental PBO CaptureSource")
                    require(native_accepted >= 2 and public_accepted == 0,
                            f"ON RFB run did not prove exclusive successful PBO delivery: "
                            f"native={native_accepted}, public={public_accepted}")
                else:
                    require("HYREMOTE_EXPERIMENTAL_QUICK_CAPTURE=GL_RHI_PBO_SOURCE" not in trace,
                            "OFF product unexpectedly selected experimental PBO source")
                    require(native_accepted == 0, "OFF accepted experimental pixels")
                result = {
                    "schema": "hyremote-r4-generic-rfb-real-viewport/2",
                    "arm": args.arm,
                    "qt": "6.8.3",
                    "platform": "xcb",
                    "graphics_api": "OpenGL_RHI",
                    "pixel_size": list(shape),
                    "window_scale_factor": args.scale_factor,
                    "automatic_composite_logical_canvas_contract": shape == expected_size,
                    "reconnected_after_high_dpr": args.scale_factor != 1.0,
                    "top_left_rgb": top_left,
                    "bottom_right_rgb": bottom_right,
                    "source_route": "GlPboCaptureSource" if args.arm == "ON" else "PublicQtGrabToImage",
                    "accepted_native_frames": native_accepted,
                    "accepted_public_fallback_frames": public_accepted,
                    "actual_rfb_handshake_and_full_frame": True,
                    "dynamic_source_colors_visible_via_real_rfb": sorted(colors),
                    "dynamic_rfb_viewport_observations": frames_observed,
                    "dynamic_qml_timed_source_changes_minimum": 2,
                    "initial_rfb_connect_to_complete_frame_png_s": round(initial_connect_to_frame_png_s, 6),
                    "reconnect_rfb_connect_to_complete_frame_png_s": (
                        round(reconnect_connect_to_frame_png_s, 6)
                        if reconnect_connect_to_frame_png_s is not None else None
                    ),
                    "harness_total_elapsed_s": round(harness_total_elapsed_s, 6),
                    "frame_timing_semantics": "client TCP/RFB connect through complete framebuffer PNG; not physical Viewer paint",
                    "real_physical_viewer": False,
                    "full_dynamic_consistency_test": False,
                    "qualified_for_product": False,
                }
                args.out.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
                print("R4_GENERIC_RFB_PIXEL_E2E=PASS_SCOPED_VIRTUAL_VIEWER", json.dumps(result))
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait(timeout=5)


# Performance mode reuses the installed Qt-only fixture and maintained real
# RFB Viewer. It is scoped to the diagnostic branch and virtual ARM64 desktop.
# Fixed scenes keep an incremental request outstanding, rather than repeatedly
# requesting full refreshes. Host process samples exclude Viewer CPU.
def profile_viewer(port, out):
    out = Path(out)
    with api.connect(f"127.0.0.1::{port}", password=None, timeout=120) as viewer:
        for index in range(10000):
            t = time.monotonic_ns()
            viewer.captureScreen(str(out / "viewer.png"), incremental=index != 0)
            with Image.open(out / "viewer.png") as image:
                require(image.size == (1920, 1080), f"not 1080p: {image.size}")
                rgb = image.convert("RGB").getpixel((245, 140))
                colors = [(0xdf, 0x25, 0x34), (0x25, 0xd2, 0x42)]
                require(any(all(abs(a-b)<=8 for a,b in zip(rgb,c)) for c in colors),
                        f"unexpected marker: {rgb}")
            with (out / "viewer.jsonl").open("a") as f:
                f.write(json.dumps({"ns":time.monotonic_ns(),"request_ns":t,
                                    "rgb":rgb,"initial":index==0})+"\n")
            time.sleep(max(0, 0.25 - (time.monotonic_ns()-t)/1e9))


def tcp_connections(port):
    count = 0
    for path in ("/proc/net/tcp", "/proc/net/tcp6"):
        for line in Path(path).read_text().splitlines()[1:]:
            parts = line.split()
            if int(parts[1].rsplit(":", 1)[1], 16) == port and parts[3] == "01":
                count += 1
    return count


def host_sample(proc, port, expected):
    require(proc.poll() is None, f"host exited: {proc.returncode}")
    stat = Path(f"/proc/{proc.pid}/stat").read_text().rsplit(")",1)[1].split()
    mem = {}
    for line in Path(f"/proc/{proc.pid}/smaps_rollup").read_text().splitlines():
        key, sep, val = line.partition(":")
        if sep and key in ("Rss","Pss","Private_Dirty","Anonymous"):
            mem[key] = int(val.split()[0])
    require(len(mem)==4, f"missing memory fields: {mem}")
    connections = tcp_connections(port)
    require(connections==expected, f"unexpected Viewer count {connections}, expected {expected}")
    return {"ns":time.monotonic_ns(),"ticks":int(stat[11])+int(stat[12]),
            "viewers":connections, **mem}


def profile_window(proc, port, expected, seconds, path, viewer=None):
    rows = []
    t = time.monotonic()
    while True:
        if viewer is not None:
            require(viewer.poll() is None, f"Viewer exited: {viewer.returncode}")
        row = host_sample(proc, port, expected)
        rows.append(row)
        with path.open("a") as f:
            f.write(json.dumps(row)+"\n")
        if rows[-1]["ns"]-rows[0]["ns"] >= seconds*1e9:
            break
        t += 1
        time.sleep(max(0, t-time.monotonic()))
    rates = [100*(b["ticks"]-a["ticks"])/os.sysconf("SC_CLK_TCK")/
             ((b["ns"]-a["ns"])/1e9) for a,b in zip(rows,rows[1:])]
    require(len(rates)>=seconds-1 and max(b["ns"]-a["ns"] for a,b in zip(rows,rows[1:]))<=2e9,
            "incomplete external sample window")
    return {"bounds_ns":[rows[0]["ns"], rows[-1]["ns"]+1],
            "samples":len(rows), "cpu_mean":100*(rows[-1]["ticks"]-rows[0]["ticks"])/
            os.sysconf("SC_CLK_TCK")/((rows[-1]["ns"]-rows[0]["ns"])/1e9),
            "cpu_p95":sorted(rates)[max(0,(95*len(rates)+99)//100-1)],
            "pss_median_kib":statistics.median(r["Pss"] for r in rows),
            "pss_end_kib":rows[-1]["Pss"],"rss_end_kib":rows[-1]["Rss"],
            "pss_peak_kib":max(r["Pss"] for r in rows)}


def stop_child(proc):
    if proc is not None and proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)


def run_profile(exe, out, cycles, dynamic=False, native=False):
    out.mkdir(parents=True, exist_ok=False)
    port = free_port()
    env = os.environ.copy()
    env.update(HYREMOTE_PERF_DYNAMIC=str(int(dynamic)),
               HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF="1", QT_SCALE_FACTOR="1",
               QT_QPA_PLATFORM="xcb", HYREMOTE_CPU_PROBE_FILE=str(out/"probe.jsonl"))
    env.pop("HYREMOTE_FRAME_TRACE_FILE",None)
    env["LD_LIBRARY_PATH"] = ":".join([str(exe.parent),str(exe.parent.parent/"lib"),
                                      os.environ["QT_PREFIX"]+"/lib"])
    env["QT_PLUGIN_PATH"] = str(exe.parent.parent/"plugins")+":"+os.environ["QT_PREFIX"]+"/plugins"
    cmd = [str(exe), "--test-seconds", "600"]
    if not native:
        cmd += ["-plugin",f"hyremote:port={port}"]
    result = {"dynamic":dynamic,"native":native,"cycles":[]}
    with (out/"host.log").open("w") as log:
        proc = subprocess.Popen(cmd, stdout=log, stderr=subprocess.STDOUT, env=env)
        viewer = None
        try:
            if not native:
                wait_listener(proc,port,time.monotonic()+15)
            deadline = time.monotonic()+15
            while "APP_READY" not in (out/"host.log").read_text():
                require(proc.poll() is None and time.monotonic()<deadline,"host not ready")
                time.sleep(.1)
            time.sleep(2)
            result["idle"] = profile_window(proc,port,0,20,out/"idle.jsonl")
            maps = Path(f"/proc/{proc.pid}/maps").read_text()
            (out/"maps.txt").write_text(maps)
            if native:
                require("libHyRemoteRemoteAccess" not in maps and "libqhyremote" not in maps,
                        "native app loaded HyRemote")
            else:
                require("libHyRemoteRemoteAccess" in maps and "libqhyremote" in maps,
                        "Generic Runtime/plugin not mapped")
                for i in range(cycles):
                    c = out/f"cycle-{i+1}"
                    c.mkdir()
                    with (c/"viewer.log").open("w") as vlog:
                        viewer = subprocess.Popen([sys.executable, str(Path(__file__).resolve()),
                            "--profile-viewer", str(port),str(c)], stdout=vlog, stderr=subprocess.STDOUT)
                        deadline = time.monotonic()+20
                        while not (c/"viewer.jsonl").exists():
                            require(viewer.poll() is None and time.monotonic()<deadline,
                                    "Viewer did not validate first 1080p frame")
                            time.sleep(.1)
                        time.sleep(1)
                        active = profile_window(proc,port,1,30,c/"active.jsonl",viewer)
                        stop_child(viewer)
                        viewer = None
                    deadline = time.monotonic()+5
                    while tcp_connections(port):
                        require(time.monotonic()<deadline,"Viewer failed to disconnect")
                        time.sleep(.1)
                    idle = profile_window(proc,port,0,60 if not dynamic else 15,c/"idle.jsonl")
                    frames = [json.loads(x) for x in (c/"viewer.jsonl").read_text().splitlines()]
                    # Ignore any incomplete final line only by requiring valid JSON.
                    colors = {tuple(x["rgb"]) for x in frames}
                    require(len(colors)==(2 if dynamic else 1),f"wrong fixture colors: {colors}")
                    result["cycles"].append({"active":active,"idle":idle,"frames":len(frames),
                                             "colors":sorted(colors)})
                trace = (out/"host.log").read_text()
                require("PLATFORM_NAME=xcb" in trace and
                        "HYREMOTE_EXPERIMENTAL_QUICK_CAPTURE=GL_RHI_PBO_SOURCE" in trace and
                        trace.count("HYREMOTE_QUICK_ACCEPTED_FRAME=NATIVE")>=2 and
                        "HYREMOTE_QUICK_ACCEPTED_FRAME=PUBLIC" not in trace,
                        "not exclusively native GL PBO delivery")
        finally:
            stop_child(viewer)
            stop_child(proc)
    if not native:
        sys.path.insert(0,str(Path(__file__).resolve().parents[2]))
        import aggregate_cpu_probe as analyzer
        rows = analyzer.load(out/"probe.jsonl")
        analyzer.validate_field(rows)
        require(len(rows[0]["stages"])==49,"wrong probe schema")
        result["native_route_verified"] = True
        for cycle in result["cycles"]:
            for key in ("active","idle"):
                a,b = cycle[key]["bounds_ns"]
                selected = [r for r in rows if a<=r["monotonic_ns"]<b]
                require(len(selected)>=2 and selected[0]["monotonic_ns"]-a<=2e9
                        and b-selected[-1]["monotonic_ns"]<=2e9,"probe window truncated")
                first,last = selected[0],selected[-1]
                span = analyzer.measure_span(first,last,(last["monotonic_ns"]-first["monotonic_ns"])/1e9)
                cycle[key]["probe"] = span
                cycle[key]["gl_resources"] = last["gl_pbo_resources"]
                cycle[key]["backing_live_bytes"] = (last["stages"]["field_gl_cpu_allocated"]["bytes"]-
                                                   last["stages"]["field_gl_cpu_freed"]["bytes"])
                cycle[key]["mapped_live_bytes"] = (last["stages"]["field_gl_cpu_mapped"]["bytes"]-
                                                  last["stages"]["field_gl_cpu_unmapped"]["bytes"])
                cycle[key]["slot_live_bytes"] = (last["stages"]["field_gl_cpu_slot_retained"]["bytes"]-
                                                last["stages"]["field_gl_cpu_slot_dropped"]["bytes"])
    (out/"summary.json").write_text(json.dumps(result,indent=2)+"\n")
    return result


def performance_main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--performance-profile",action="store_true")
    parser.add_argument("--reference",type=Path,required=True)
    parser.add_argument("--candidate",type=Path,required=True)
    parser.add_argument("--out",type=Path,required=True)
    args = parser.parse_args()
    a,b,out = args.reference.resolve(),args.candidate.resolve(),args.out.resolve()
    out.mkdir(parents=True,exist_ok=True)
    report = {}
    for name,exe,cycles,dynamic,native in (
        ("R0",a,0,False,True),("A1",a,1,False,False),
        ("B",b,3,False,False),("A2",a,1,False,False),
        ("A_dynamic",a,1,True,False),("B_dynamic",b,1,True,False)):
        report[name] = run_profile(exe,out/name,cycles,dynamic,native)
        (out/"summary.json").write_text(json.dumps(report,indent=2)+"\n")
    print("ARM64_PERFORMANCE_EVIDENCE=COMPLETE_SCOPED; NOT_MALI_OR_EGLFS")
    for name,r in report.items():
        for i,c in enumerate(r["cycles"]):
            print(name,i+1,"CPU increment",round(c["active"]["cpu_mean"]-r["idle"]["cpu_mean"],2),
                  "PSS residue MiB",round((c["idle"]["pss_end_kib"]-r["idle"]["pss_end_kib"])/1024,2),
                  "frames",c["frames"])


if __name__ == "__main__":
    try:
        if "--profile-viewer" in sys.argv:
            profile_viewer(int(sys.argv[2]),sys.argv[3])
        elif "--performance-profile" in sys.argv:
            performance_main()
        else:
            main()
    except Exception as exc:
        print(f"R4_GENERIC_RFB_PIXEL_E2E=FAIL: {exc}", file=sys.stderr)
        raise
