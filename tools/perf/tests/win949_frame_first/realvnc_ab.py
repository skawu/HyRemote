"""TASK A one-shot A->B->A pre-acceptance with a real Windows VNC Viewer.

#967 Owner task (2026-11-14): a single, real-install-shaped qualification run
for the frozen product candidate `SOURCE_SHA=8105f1a0067865672747e2b3d5728bb87b98e063`
(arm B) against the user's previous package `b0680d5d` (arm A), including a
rollback rehearsal. Uses the registered Win949 Qt6 fixture as the application
host (Generic plugin route) and the machine's RealVNC Viewer as the real
Viewer — NOT the probe's internal RFB client.

Per segment the script measures:
- Host process CPU (single-core %) and resident memory (RSS) at 0/1/2 Viewers,
- Viewer window-observed marker latency (WIN949_MARK epoch timestamp ->
  first Viewer-window colour *transition* to the marker palette entry; an
  observation that already shows the target colour without a transition is
  ambiguous). Match marks to completed observations by source time, not
  stdout arrival order. This is not physical present P95,
- the product's diagnostic CPU-probe JSONL (stage counters, socket queue)
  which is archived per segment and never mixed with window-observed timings.

Install shape: the candidate is "installed" by materializing one dist tree
under an `active/` directory (PATH + QT_PLUGIN_PATH point there), then
"upgraded"/"rolled back" by re-materializing the other dist. Nothing else
differs between arms. Qt runtime, QPA generic plugin and HyRemoteRemoteAccess
all come from the same dist tree, so the file set exercises exactly what a
user would install.

Usage (from the repo root):
  python tools/perf/tests/win949_frame_first/realvnc_ab.py \
    --dist-a <dist-A> --dist-b <dist-B> \
    --fixture-exe <win949-frame-fixture.exe> \
    --qt-prefix C:/Qt/6.8.3/msvc2022_64 \
    --vncviewer "C:/Program Files/RealVNC/VNC Viewer/vncviewer.exe" \
    --outdir <outdir> --source-sha <exact-40-hex-source-sha>

`--source-sha` must appear in both distribution manifests; the summary is
bound to that exact SHA instead of historical task identities. Outputs
`result.json` plus per-segment probe JSONL and host logs. The explicit
`--product-resources` mode uses one installed tree, probe/trace/proof OFF,
matched A1/B/A2 durations and no window observer. It reports Host and
launched Viewer process resources and observed Host connection-count snapshots.
Coalesced diagnostic snapshots are not continuous session proof, and this
mode does not qualify pixel correctness, physical presentation or latency.
"""

from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes as wt
import hashlib
import json
import math
import os
import shutil
import socket
import statistics
import subprocess
import sys
import threading
import time
from pathlib import Path

import psutil
from PIL import Image

SPAWNED_PROCESSES = []

# Must match kMarkerPalette in app/hyfixturescene.h.
MARK_PALETTE = [(0, 0, 0), (255, 255, 255), (255, 0, 0), (0, 255, 0),
                (0, 0, 255), (255, 255, 0), (0, 255, 255), (255, 0, 255)]

# Colour tolerance: the fixture paints exact palette pixels, but a Viewer
# window that scales the framebuffer interpolates them. Match per channel.
COLOR_TOL = 24


def near(a, b):
    return a is not None and b is not None and all(
        abs(int(x) - int(y)) <= COLOR_TOL for x, y in zip(a, b))


class _BitmapInfoHeader(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG),
                ("biPlanes", wt.WORD), ("biBitCount", wt.WORD),
                ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
                ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG),
                ("biClrUsed", wt.DWORD), ("biClrImportant", wt.DWORD)]


def capture_viewer_window(hwnd):
    """Sample the Viewer window itself, never the shared desktop.

    Concurrent browser/automation windows cover the desktop between grabs,
    which previously produced all-white marker samples and 0 detections.
    Handles are restored and released in finally; GetDIBits is called only
    after the bitmap is deselected from the memory DC (Win32 contract).
    """
    user32, gdi32 = ctypes.windll.user32, ctypes.windll.gdi32
    ptr = ctypes.c_void_p
    user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
    user32.GetWindowRect.restype = wt.BOOL
    user32.GetWindowDC.argtypes = [wt.HWND]
    user32.GetWindowDC.restype = ptr
    user32.ReleaseDC.argtypes = [wt.HWND, ptr]
    user32.ReleaseDC.restype = ctypes.c_int
    user32.PrintWindow.argtypes = [wt.HWND, ptr, wt.UINT]
    user32.PrintWindow.restype = wt.BOOL
    gdi32.CreateCompatibleDC.argtypes = [ptr]
    gdi32.CreateCompatibleDC.restype = ptr
    gdi32.CreateCompatibleBitmap.argtypes = [ptr, ctypes.c_int, ctypes.c_int]
    gdi32.CreateCompatibleBitmap.restype = ptr
    gdi32.SelectObject.argtypes = [ptr, ptr]
    gdi32.SelectObject.restype = ptr
    gdi32.GetDIBits.argtypes = [ptr, ptr, wt.UINT, wt.UINT, ptr,
                                ctypes.POINTER(_BitmapInfoHeader), wt.UINT]
    gdi32.GetDIBits.restype = ctypes.c_int
    gdi32.DeleteObject.argtypes = [ptr]
    gdi32.DeleteObject.restype = wt.BOOL
    gdi32.DeleteDC.argtypes = [ptr]
    gdi32.DeleteDC.restype = wt.BOOL

    rect = wt.RECT()
    if not user32.GetWindowRect(hwnd, ctypes.byref(rect)):
        return None, None
    w, h = rect.right - rect.left, rect.bottom - rect.top
    if w <= 0 or h <= 0:
        return None, None

    hdc = memdc = bmp = old = None
    invalid = ptr(-1).value
    try:
        hdc = user32.GetWindowDC(hwnd)
        if not hdc:
            return None, None
        memdc = gdi32.CreateCompatibleDC(hdc)
        if not memdc:
            return None, None
        bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
        if not bmp:
            return None, None
        old = gdi32.SelectObject(memdc, bmp)
        if not old or old == invalid:
            return None, None
        if not user32.PrintWindow(hwnd, memdc, 2):
            return None, None
        gdi32.SelectObject(memdc, old)
        old = None
        bi = _BitmapInfoHeader()
        bi.biSize = ctypes.sizeof(bi)
        bi.biWidth, bi.biHeight, bi.biPlanes, bi.biBitCount = w, -h, 1, 32
        buf = ctypes.create_string_buffer(w * h * 4)
        got = gdi32.GetDIBits(memdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
        if got != h:
            return None, None
        return Image.frombuffer("RGB", (w, h), buf, "raw", "BGRX", 0, 1), (rect.left, rect.top)
    finally:
        if old:
            gdi32.SelectObject(memdc, old)
        if bmp:
            gdi32.DeleteObject(bmp)
        if memdc:
            gdi32.DeleteDC(memdc)
        if hdc:
            user32.ReleaseDC(hwnd, hdc)


def viewer_window_rect(viewer_pids, port):
    """Screen rect of the actual connection window: RealVNC Viewer titles it
    `<host>::<port> - RealVNC Viewer`. The viewer process also owns helper
    windows (File Browser 900x640, Chat, Encryption) that a largest-window
    heuristic would wrongly pick — this machine has several, hence the
    address-specific match. The window is raised top-most so concurrent
    automation on this desktop cannot cover the sampled region."""
    import ctypes
    import ctypes.wintypes as wt
    user32 = ctypes.windll.user32
    found = []
    pid_holder = ctypes.c_ulong()
    prefix = f"127.0.0.1::{port}"
    def cb(hwnd, lp):
        pid_holder.value = 0
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid_holder))
        buf = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, buf, 256)
        title = buf.value.strip()
        # Connected title: "127.0.0.1::<port> (<server-name>) - RealVNC Viewer"
        # where the server-name infix appears once RFB security is negotiated.
        if (pid_holder.value in viewer_pids and title.startswith(prefix)
                and "RealVNC Viewer" in title):
            rect = wt.RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(rect))
            found.append((hwnd, (rect.left, rect.top, rect.right, rect.bottom)))
            # TOPMOST without SWP_NOZORDER: this desktop runs concurrent
            # full-screen automation windows, and a z-order change is the
            # whole point (0x53 = NOSIZE|NOMOVE|NOACTIVATE|SHOWWINDOW).
            user32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x0053)
        return True
    CMPFUNC = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
    user32.EnumWindows(CMPFUNC(cb), None)
    return found[0] if found else None


def client_content_rect(hwnd):
    """Client-area origin/size in screen coordinates — the pure VNC content
    region of the viewer window (no title bar or frame)."""
    import ctypes
    import ctypes.wintypes as wt
    user32 = ctypes.windll.user32
    pt = wt.POINT(0, 0)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    cr = wt.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(cr))
    return ((pt.x, pt.y, pt.x + cr.right, pt.y + cr.bottom), cr.right, cr.bottom)


def log(msg: str) -> None:
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


def file_sha256(path: Path) -> str | None:
    try:
        digest = hashlib.sha256()
        with Path(path).open("rb") as handle:
            for chunk in iter(lambda: handle.read(1024 * 1024), b""):
                digest.update(chunk)
        return digest.hexdigest()
    except OSError:
        return None


def wait_ready(proc, reader, timeout=20.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"fixture exited rc={proc.returncode}")
        if reader.ready_line:
            return True
        time.sleep(0.1)
    raise RuntimeError("WIN949_READY never seen")


def wait_rfb(port, timeout=15.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.3):
                return True
        except OSError:
            time.sleep(0.1)
    raise RuntimeError("RFB listener never became reachable")


class StdoutReader(threading.Thread):
    def __init__(self, proc):
        super().__init__(daemon=True)
        self.proc = proc
        self.ready_line = None
        self.marks = []  # {"seq", "state", "t_ms", "recv_ms"}
        self.lines = []
        self.client_counts = []  # observed Runtime diagnostic snapshots, receipt epoch ms
        self.start()

    def run(self):
        for raw in self.proc.stdout:
            line = raw.strip()
            if not line:
                continue
            self.lines.append(line)
            count = diagnostic_client_count(line)
            if count is not None:
                self.client_counts.append({"t_ms": time.time() * 1000.0,
                                           "count": count})
            if line.startswith("WIN949_READY") and self.ready_line is None:
                self.ready_line = line
            elif line.startswith("WIN949_MARK"):
                fields = {}
                for tok in line.split()[1:]:
                    if "=" in tok:
                        k, v = tok.split("=", 1)
                        fields[k] = v
                if {"seq", "state", "t"}.issubset(fields):
                    self.marks.append({"seq": int(fields["seq"]),
                                       "state": int(fields["state"]),
                                       "t_ms": int(fields["t"]),
                                       "recv_ms": time.time() * 1000.0})


def match_observations(marks, samples, palette=MARK_PALETTE):
    """Join completed observations to source marks by time, not delivery order.

    detect_ms is the upper end of a window-observation interval, not present.
    An invalid sample or first sample establishes no transition. A repeating
    palette cannot distinguish multiple unresolved marks of the same colour.
    """
    pending = sorted(marks, key=lambda m: m["seq"])
    if any(b["seq"] <= a["seq"] or b["t_ms"] < a["t_ms"]
           for a, b in zip(pending, pending[1:])):
        raise ValueError("duplicate or nonmonotonic source mark")
    if any(s["end_ms"] < s["start_ms"] for s in samples) or any(
            b["start_ms"] < a["end_ms"] for a, b in zip(samples, samples[1:])):
        raise ValueError("nonmonotonic window observation clock")
    detected, ambiguous = [], []
    uncertain_states = set()
    previous = None
    for sample in samples:
        color = sample["color"]
        if color is None:
            previous = None
            continue
        matches = [m for m in pending
                   if m["t_ms"] <= sample["end_ms"]
                   and near(color, palette[m["state"] % len(palette)])]
        if matches:
            if len(matches) > 1:
                reason = "aliased-pending-cluster"
            elif previous is None:
                reason = "no-valid-transition-baseline"
            elif near(color, previous["color"]):
                reason = "target-already-on-screen"
            elif matches[0]["t_ms"] > sample["start_ms"]:
                # A sample spanning the source mark has uncertain pixel time.
                # Preserve that uncertainty instead of inventing a match.
                reason = "source-mark-inside-sample"
            elif matches[0]["state"] % len(palette) in uncertain_states:
                # An earlier ambiguous mark can still explain this colour.
                reason = "prior-ambiguous-palette-cycle"
            else:
                reason = None
            for mark in matches:
                pending.remove(mark)
                if reason:
                    uncertain_states.add(mark["state"] % len(palette))
                    ambiguous.append({"seq": mark["seq"], "note": reason})
                else:
                    detected.append({
                        "seq": mark["seq"],
                        "detect_ms": round(sample["end_ms"] - mark["t_ms"], 1),
                        "lower_ms": round(max(0, previous["start_ms"] - mark["t_ms"]), 1),
                        "first_color": color,
                        "sample_start_ms": sample["start_ms"],
                        "sample_end_ms": sample["end_ms"]})
        previous = sample
    return detected, ambiguous, pending


def observation_percentile(values, fraction, minimum):
    if len(values) < minimum:
        return None
    # Nearest-rank empirical percentile; do not label max of <20/100 P95/P99.
    return round(sorted(values)[-(-len(values) * int(fraction * 100) // 100) - 1], 1)


def right_censored_marks(pending, valid, start_ms, end_ms, phase_ms):
    if not valid or valid[-1]["end_ms"] <= start_ms:
        return []
    last_end = valid[-1]["end_ms"]
    if last_end < end_ms - phase_ms:
        return []
    return [m["seq"] for m in pending if m["t_ms"] + phase_ms > last_end
            and m["t_ms"] + phase_ms > end_ms]


def resource_summary(samples):
    """Report missing or invalid process samples as unmeasured, never zero."""
    valid = bool(samples) and all(
        math.isfinite(s[key]) and s[key] >= 0
        for s in samples for key in ("cpu_one_core_pct", "rss_mb"))
    if not valid:
        return {"resource_sample_status": "NOT_MEASURED",
                "resource_sample_count": len(samples),
                "cpu_one_core_pct_avg": None,
                "cpu_one_core_pct_p95": None,
                "rss_mb_max": None}
    cpu = sorted(s["cpu_one_core_pct"] for s in samples)
    return {"resource_sample_status": "SAMPLED",
            "resource_sample_count": len(samples),
            "cpu_one_core_pct_avg": round(statistics.mean(cpu), 2),
            "cpu_one_core_pct_p95": (round(cpu[int(len(cpu) * 0.95) - 1], 2)
                                     if len(cpu) > 20 else None),
            "rss_mb_max": round(max(s["rss_mb"] for s in samples), 1)}


def diagnostic_client_count(line):
    # Same stable diagnostic field already consumed by win949_probe.py.
    # Do not infer connection count from the number of spawned processes.
    prefix = "CONNECTED_CLIENTS="
    if line.startswith(prefix):
        value = line[len(prefix):]
        if value.isascii() and value.isdecimal():
            return int(value)
    return None


def connection_observation(counts, expected, start_ms, end_ms):
    before = [row for row in counts if row["t_ms"] <= start_ms]
    during = [row for row in counts if start_ms < row["t_ms"] <= end_ms]
    observed = before[-1:] + during
    if any(row["count"] != expected for row in observed):
        status = "MISMATCH"
    elif not before:
        status = "NOT_MEASURED"
    else:
        status = "OBSERVED_MATCH"
    return {"status": status, "expected": expected,
            "snapshot_scope": "coalesced_host_diagnostics_receipt_time",
            "continuous_connection_proof": False, "snapshots": observed}


def viewer_process_observation(records, expected, start_ms, end_ms):
    if not expected:
        return {"status": "NOT_APPLICABLE", "processes": []}
    processes = []
    valid = len(records) == expected
    for record in records:
        samples = record["samples"]
        summary = resource_summary(samples)
        # Retain the actual sampled interval; do not turn a prematurely
        # exited process or an incomplete sample into a zero-load result.
        first = samples[0]["t"] * 1000.0 if samples else None
        last = samples[-1]["t"] * 1000.0 if samples else None
        observed = (record["identity_matches"] and record["alive_at_end"]
                    and summary["resource_sample_status"] == "SAMPLED"
                    and first is not None and last is not None
                    and first <= start_ms + 1500.0
                    and last >= end_ms - 1500.0)
        valid = valid and observed
        processes.append({"pid": record["pid"],
                          "identity_matches": record["identity_matches"],
                          "alive_at_end": record["alive_at_end"],
                          "first_sample_ms": first, "last_sample_ms": last,
                          "status": "SAMPLED" if observed else "NOT_MEASURED",
                          "resources": summary if observed else resource_summary([]),
                          "samples": samples})
    return {"status": "SAMPLED" if valid else "NOT_MEASURED",
            "processes": processes}


def resource_plan(scope, product_resources):
    if scope == "one-viewer":
        return [("A1-1v", "A", 1, 20), ("B-1v", "B", 1, 20),
                ("A2-1v", "A", 1, 20)]
    if product_resources:
        return [(f"{label}-{n}v", arm, n, seconds)
                for label, arm in (("A1", "A"), ("B", "B"), ("A2", "A"))
                for n, seconds in ((0, 10), (1, 20), (2, 14))]
    return [("A-0v", "A", 0, 10), ("A-1v", "A", 1, 20),
            ("A-2v", "A", 2, 14), ("B-0v", "B", 0, 10),
            ("B-1v", "B", 1, 20), ("B-2v", "B", 2, 14),
            ("A-rollback-1v", "A", 1, 12)]


def configure_capture_env(env, label, product_resources, outdir):
    for name in ("HYREMOTE_QUICK_CAPTURE_BACKEND",
                 "HYREMOTE_QUICK_DISABLE_NATIVE_CAPTURE",
                 "HYREMOTE_QUICK_DISABLE_GL_PBO",
                 "HYREMOTE_QUICK_DISABLE_D3D11",
                 "HYREMOTE_QUICK_ACTIVITY_WAKE",
                 "HYREMOTE_CPU_PROBE_FILE",
                 "HYREMOTE_FRAME_TRACE_FILE",
                 "HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF"):
        env.pop(name, None)
    if label.startswith("A"):
        env["HYREMOTE_QUICK_CAPTURE_BACKEND"] = "public"
    if product_resources:
        return None, None
    probe = (outdir / f"{label}-probe.jsonl").resolve()
    trace = (outdir / f"{label}-frame-trace.jsonl").resolve()
    env["HYREMOTE_CPU_PROBE_FILE"] = str(probe)
    env["HYREMOTE_FRAME_TRACE_FILE"] = str(trace)
    env["HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF"] = "1"
    return probe, trace


def software_observations(marks, samples, start_ms, end_ms, phase_ms):
    """Conservative source-event -> Viewer content observation, not scanout.

    Require consecutive source marks and a complete ordered colour cycle before
    scoring. A repeating palette still has a whole-cycle alias assumption.
    Reject gaps, invalid samples and clock steps rather than hiding slow marks.
    """
    marks = sorted(marks, key=lambda m: m["seq"])
    reasons = []
    # The frozen fixture logs integer Windows wall-clock milliseconds.
    # Allow a conservative 20ms clock/granularity guard; no sub-ms claim.
    clock_guard_ms = 20
    if not marks or any(b["seq"] != a["seq"] + 1 or
                        b["state"] % len(MARK_PALETTE) !=
                        (a["state"] + 1) % len(MARK_PALETTE) or
                        b["t_ms"] <= a["t_ms"]
                        for a, b in zip(marks, marks[1:])):
        reasons.append("invalid-source-sequence")
    if not samples or any(x["color"] is None or
                          not any(near(x["color"], c) for c in MARK_PALETTE)
                          for x in samples):
        reasons.append("invalid-marker-sample")
    if any(abs((x["end_ms"] - x["start_ms"]) -
               (x["mono_end_ms"] - x["mono_start_ms"])) > clock_guard_ms
           for x in samples) or any(
               abs((b["start_ms"] - a["start_ms"]) -
                   (b["mono_start_ms"] - a["mono_start_ms"])) > clock_guard_ms or
               b["start_ms"] < a["end_ms"] or
               b["start_ms"] - a["end_ms"] >= phase_ms
               for a, b in zip(samples, samples[1:])):
        reasons.append("clock-step-or-observation-gap")
    if samples and any(abs((x["start_ms"] - samples[0]["start_ms"]) -
                           (x["mono_start_ms"] - samples[0]["mono_start_ms"])) >
                       clock_guard_ms for x in samples):
        reasons.append("cumulative-clock-drift")
    transitions = [(a, b) for a, b in zip(samples, samples[1:])
                   if a["color"] is not None and b["color"] is not None
                   and not near(a["color"], b["color"])]
    detected = []
    for i, mark in enumerate(marks[:-1]):
        # Tail is excluded prospectively, not based on observed latency.
        if mark["t_ms"] < start_ms - 12 * phase_ms or marks[i+1]["t_ms"] > end_ms:
            continue
        if not samples or mark["t_ms"] < samples[0]["end_ms"]:
            continue
        target = MARK_PALETTE[mark["state"] % len(MARK_PALETTE)]
        previous = MARK_PALETTE[(mark["state"] - 1) % len(MARK_PALETTE)]
        candidates = [(a, b) for a, b in transitions
                      if near(a["color"], previous) and near(b["color"], target)
                      and mark["t_ms"] <= b["end_ms"] < marks[i+1]["t_ms"]]
        if len(candidates) != 1:
            reasons.append(f"missing-or-ambiguous-transition:{mark['seq']}")
            continue
        a, b = candidates[0]
        detected.append({"seq": mark["seq"], "source_ms": mark["t_ms"],
                         "lower_ms": round(max(0, a["start_ms"] - mark["t_ms"] - clock_guard_ms), 1),
                         "detect_ms": round(b["end_ms"] - mark["t_ms"] + clock_guard_ms, 1)})
    warmup = [d for d in detected if d["source_ms"] < start_ms]
    measured = [d for d in detected if d["source_ms"] >= start_ms]
    if len(warmup) < len(MARK_PALETTE):
        reasons.append("insufficient-ordered-warmup")
    if len(measured) < 100:
        reasons.append("insufficient-complete-marks")
    if not samples or samples[-1]["end_ms"] < end_ms - phase_ms:
        reasons.append("early-observation-end")
    percentiles = {}
    for key in ("lower_ms", "detect_ms"):
        values = [d[key] for d in measured]
        percentiles[key] = {"p50": round(statistics.median(values), 1) if values else None,
                            "p95": observation_percentile(values, .95, 20),
                            "p99": observation_percentile(values, .99, 100)}
    return {"status": "INCONCLUSIVE" if reasons else "OBSERVED",
            "reasons": reasons, "warmup_matches": len(warmup),
            "measured_matches": len(measured), "percentile_bounds_ms": percentiles,
            "identity_assumption": "ordered-repeating-palette-no-whole-cycle-alias",
            "clock": "same-host-epoch-ms-with-monotonic-check",
            "clock_guard_ms": clock_guard_ms,
            "samples": samples, "source_marks": marks, "detections": measured}


def observation_self_test():
    inherited = {"HYREMOTE_CPU_PROBE_FILE": "old",
                 "HYREMOTE_FRAME_TRACE_FILE": "old",
                 "HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF": "1",
                 "HYREMOTE_QUICK_ACTIVITY_WAKE": "1",
                 "HYREMOTE_QUICK_DISABLE_NATIVE_CAPTURE": "1",
                 "HYREMOTE_QUICK_CAPTURE_BACKEND": "public"}
    for label in ("A1", "B", "A2"):
        env = inherited.copy()
        assert configure_capture_env(env, label, True, Path(".")) == (None, None)
        assert env == ({"HYREMOTE_QUICK_CAPTURE_BACKEND": "public"}
                       if label.startswith("A") else {})
    env = inherited.copy()
    probe, trace = configure_capture_env(env, "B", False, Path("."))
    assert env["HYREMOTE_CPU_PROBE_FILE"] == str(probe)
    assert env["HYREMOTE_FRAME_TRACE_FILE"] == str(trace)
    assert env["HYREMOTE_QUICK_ACCEPTED_FRAME_PROOF"] == "1"
    assert "HYREMOTE_QUICK_CAPTURE_BACKEND" not in env
    plan = resource_plan("full", True)
    assert len(plan) == 9
    for n in (0, 1, 2):
        matching = [(label.split("-")[0], arm, seconds)
                    for label, arm, viewers, seconds in plan if viewers == n]
        assert [x[:2] for x in matching] == [("A1", "A"), ("B", "B"), ("A2", "A")]
        assert len({x[2] for x in matching}) == 1
    assert len(resource_plan("full", False)) == 7
    assert resource_plan("one-viewer", True) == resource_plan("one-viewer", False)

    missing = resource_summary([])
    assert missing["resource_sample_status"] == "NOT_MEASURED"
    assert missing["resource_sample_count"] == 0
    assert all(missing[k] is None for k in
               ("cpu_one_core_pct_avg", "cpu_one_core_pct_p95", "rss_mb_max"))
    observed = resource_summary([{"cpu_one_core_pct": 0.0, "rss_mb": 100.0},
                                 {"cpu_one_core_pct": 2.0, "rss_mb": 105.0}])
    assert observed == {"resource_sample_status": "SAMPLED",
                        "resource_sample_count": 2, "cpu_one_core_pct_avg": 1.0,
                        "cpu_one_core_pct_p95": None, "rss_mb_max": 105.0}
    assert resource_summary([{"cpu_one_core_pct": 0.0, "rss_mb": 100.0}])[
        "cpu_one_core_pct_avg"] == 0.0
    for bad in (float("nan"), float("inf"), -1.0):
        assert resource_summary([{"cpu_one_core_pct": bad, "rss_mb": 100.0}])[
            "resource_sample_status"] == "NOT_MEASURED"

    assert diagnostic_client_count("CONNECTED_CLIENTS=2") == 2
    assert diagnostic_client_count("CONNECTED_CLIENTS=-1") is None
    assert diagnostic_client_count("EXPECTED_CONNECTED_CLIENTS=2") is None
    counts = [{"t_ms": 10, "count": 0}, {"t_ms": 20, "count": 2},
              {"t_ms": 50, "count": 1}, {"t_ms": 60, "count": 2}]
    assert connection_observation(counts, 2, 25, 40)["status"] == "OBSERVED_MATCH"
    assert connection_observation(counts, 2, 25, 65)["status"] == "MISMATCH"
    assert connection_observation(counts[1:2], 2, 15, 25)["status"] == "NOT_MEASURED"
    assert connection_observation([], 0, 15, 25)["status"] == "NOT_MEASURED"
    viewer = {"pid": 12, "identity_matches": True, "alive_at_end": True,
              "samples": [{"t": 1.5, "cpu_one_core_pct": 1.0, "rss_mb": 100.0},
                          {"t": 5.0, "cpu_one_core_pct": 2.0, "rss_mb": 101.0}]}
    assert viewer_process_observation([viewer], 1, 1000, 5000)["status"] == "SAMPLED"
    assert viewer_process_observation([viewer], 2, 1000, 5000)["status"] == "NOT_MEASURED"
    assert viewer_process_observation([dict(viewer, alive_at_end=False)], 1,
                                      1000, 5000)["status"] == "NOT_MEASURED"
    assert viewer_process_observation([dict(viewer, identity_matches=False)], 1,
                                      1000, 5000)["status"] == "NOT_MEASURED"
    assert viewer_process_observation([viewer], 1, 1000, 10000)["status"] == "NOT_MEASURED"
    assert viewer_process_observation([], 0, 1000, 5000)["status"] == "NOT_APPLICABLE"

    def sample(start, end, color):
        return {"start_ms": start, "end_ms": end, "color": color}

    mark = {"seq": 1, "state": 1, "t_ms": 0, "recv_ms": 50}
    black, white = MARK_PALETTE[:2]
    d, a, p = match_observations([mark], [
        sample(-15, -5, black), sample(15, 30, white)])
    assert len(d) == 1 and d[0]["detect_ms"] == 30 and not a and not p
    # Do not confuse delayed stdout delivery with a source event occurring
    # inside the capture itself. The latter has no unique pixel timestamp.
    d, a, p = match_observations([mark], [
        sample(-15, -5, black), sample(-2, 30, white)])
    assert not d and a == [{"seq": 1, "note": "source-mark-inside-sample"}] and not p
    duplicate = {"seq": 9, "state": 1, "t_ms": 2000}
    d, a, p = match_observations([mark, duplicate], [
        sample(-15, -5, black), sample(2010, 2030, white)])
    assert not d and len(a) == 2 and not p
    d, a, p = match_observations([mark, duplicate], [
        sample(-15, -5, black), sample(-2, 30, white),
        sample(100, 110, black), sample(2010, 2030, white)])
    assert not d and not p and a == [
        {"seq": 1, "note": "source-mark-inside-sample"},
        {"seq": 9, "note": "prior-ambiguous-palette-cycle"}]
    d, a, p = match_observations([mark], [
        sample(-15, -5, black), sample(10, 15, None), sample(20, 30, white)])
    assert not d and len(a) == 1 and not p
    d, a, p = match_observations([mark], [sample(10, 30, black)])
    assert not d and not a and len(p) == 1
    d, a, p = match_observations([mark], [sample(-15, -5, white),
                                          sample(10, 30, white)])
    assert not d and len(a) == 1 and not p
    try:
        match_observations([mark, mark], [])
    except ValueError:
        pass
    else:
        raise AssertionError("duplicate mark was accepted")
    try:
        match_observations([mark], [sample(10, 5, black)])
    except ValueError:
        pass
    else:
        raise AssertionError("negative sample interval was accepted")
    assert observation_percentile(list(range(19)), .95, 20) is None
    assert observation_percentile(list(range(20)), .95, 20) == 18
    assert observation_percentile(list(range(100)), .99, 100) == 98
    tail = [{"seq": 1, "t_ms": 100}, {"seq": 2, "t_ms": 850},
            {"seq": 3, "t_ms": 980}]
    assert right_censored_marks(tail, [], 0, 1000, 250) == []
    assert right_censored_marks(tail, [{"end_ms": -5}], 0, 1000, 250) == []
    assert right_censored_marks(tail, [{"end_ms": 500}], 0, 1000, 250) == []
    assert right_censored_marks(tail, [{"end_ms": 990}], 0, 1000, 250) == [2, 3]
    assert right_censored_marks([{"seq": 4, "t_ms": 750}],
                               [{"end_ms": 990}], 0, 1000, 250) == []
    # An ordered stream with a full warmup, 120 scored markers and bounded
    # capture intervals; crossing a source timestamp widens rather than drops
    # the software observation interval.
    marks = [{"seq": i, "state": i % 8, "t_ms": i * 250}
             for i in range(134)]
    samples = []
    for i in range(134):
        for offset in (20, 80, 140, 200):
            t = i * 250 + offset
            samples.append(dict(sample(t, t + 5, MARK_PALETTE[i % 8]),
                                mono_start_ms=t, mono_end_ms=t + 5))
    good = software_observations(marks, samples, 3000, 33000, 250)
    assert good["status"] == "OBSERVED", good["reasons"]
    assert good["measured_matches"] == 120
    assert good["percentile_bounds_ms"]["detect_ms"]["p95"] == 45
    broken = [dict(x) for x in samples]
    broken[80]["color"] = None
    assert software_observations(marks, broken, 3000, 33000, 250)["status"] == "INCONCLUSIVE"
    broken = [dict(x) for x in samples]
    broken[80]["mono_end_ms"] += 30
    assert "clock-step-or-observation-gap" in software_observations(
        marks, broken, 3000, 33000, 250)["reasons"]
    assert software_observations(marks[:30], samples, 3000, 33000, 250)["status"] == "INCONCLUSIVE"
    print("VIEWER_OBSERVATION_SELF_TEST=PASS")


class ScreenWatcher(threading.Thread):
    """Records window samples for a time-ordered join after the segment."""

    def __init__(self, palette=MARK_PALETTE, fps=30):
        super().__init__(daemon=True)
        self.palette = palette
        self.interval = 1.0 / fps
        self.observations = []
        self.point = None          # (x, y) screen coords of the marker centre
        self.hwnd = None           # Viewer window for occlusion-free sampling
        self.stop_flag = threading.Event()
        self.start()

    def locate_marker(self, hwnd, fb_size):
        """The fixture paints its marker at a FIXED framebuffer position
        (16,16)..(56,56), centre (36,36). With a 1:1 viewer display the
        client-area origin plus that offset is the sampling point — no pixel
        search needed, which also sidesteps the motion scenario painting the
        same palette colours over large areas."""
        self.hwnd = hwnd
        import ctypes
        import ctypes.wintypes as wt
        content, cw, ch = client_content_rect(hwnd)
        self.rect = content
        self.scale = cw / fb_size[0] if fb_size[0] else 1.0
        if abs(self.scale - 1.0) > 0.02:
            log(f"WARNING viewer client {cw}x{ch} != framebuffer {fb_size[0]}x{fb_size[1]} "
                f"(scale {self.scale:.3f}); latency samples keep going but are "
                f"scaled-display caliber")
        cx, cy = 36 * self.scale, 36 * self.scale
        self.point = (int(content[0] + cx), int(content[1] + cy))
        log(f"marker sampling point at screen {self.point} "
            f"(client origin {content[:2]}, client {cw}x{ch}, fb {fb_size[0]}x{fb_size[1]})")
        return True

    def run(self):
        # No online mark matching: stdout transfer timing must not select
        # which latency samples survive. Retain only one pixel and times.
        while not self.stop_flag.is_set():
            if self.point is None or self.hwnd is None:
                self.stop_flag.wait(self.interval)
                continue
            mono_start = time.monotonic() * 1000.0
            sample_start = time.time() * 1000.0
            color = None
            try:
                px, py = self.point
                window, origin = capture_viewer_window(self.hwnd)
                if window is not None:
                    x, y = px - origin[0], py - origin[1]
                    if 0 <= x < window.width and 0 <= y < window.height:
                        color = tuple(int(v) for v in window.getpixel((x, y))[:3])
            except Exception:
                pass  # explicit invalid observation, never substitute desktop pixels
            self.observations.append({"start_ms": sample_start,
                                      "end_ms": time.time() * 1000.0,
                                      "mono_start_ms": mono_start,
                                      "mono_end_ms": time.monotonic() * 1000.0,
                                      "color": color})
            elapsed_ms = (time.time() * 1000.0) - sample_start
            self.stop_flag.wait(max(0.0, self.interval - elapsed_ms / 1000.0))


def click_at(x, y):
    import ctypes
    user32 = ctypes.windll.user32
    user32.SetCursorPos(int(x), int(y))
    time.sleep(0.08)
    user32.mouse_event(2, 0, 0, 0, 0)  # LEFTDOWN
    user32.mouse_event(4, 0, 0, 0, 0)  # LEFTUP


def dismiss_encryption_dialog(viewer_pids):
    """RealVNC Viewer shows a modal 'Encryption' warning for unencrypted
    servers; the connection does not render until Continue is pressed.
    Buttons are driven by BM_CLICK window messages instead of synthesised
    cursor clicks: this desktop runs concurrent full-screen automation, so a
    cursor click can land on an overlapping top-most window. Continue only
    for this test connection; never change the Viewer's persistent warning
    preference."""
    import ctypes
    import ctypes.wintypes as wt
    user32 = ctypes.windll.user32
    dismissed = 0
    pid_holder = ctypes.c_ulong()
    # P2 review: when the warning is already disabled the dialog never
    # appears — don't burn the fixture's setup buffer on a full timeout.
    deadline = time.time() + 2.5
    while time.time() < deadline:
        dialogs = []
        def cb(hwnd, lp):
            pid_holder.value = 0
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid_holder))
            buf = ctypes.create_unicode_buffer(128)
            user32.GetWindowTextW(hwnd, buf, 128)
            if pid_holder.value in viewer_pids and buf.value.strip() == "Encryption":
                dialogs.append(hwnd)
            return True
        CMPFUNC = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
        user32.EnumWindows(CMPFUNC(cb), None)
        if dialogs:
            for hwnd in dialogs:
                buttons = []
                def child_cb(child, lp):
                    cls = ctypes.create_unicode_buffer(64)
                    user32.GetClassNameW(child, cls, 64)
                    if cls.value == "Button":
                        buf = ctypes.create_unicode_buffer(128)
                        user32.GetWindowTextW(child, buf, 128)
                        buttons.append((buf.value.lower(), child))
                    return True
                CHILDFUNC = ctypes.WINFUNCTYPE(ctypes.c_bool, wt.HWND, wt.LPARAM)
                user32.EnumChildWindows(hwnd, CHILDFUNC(child_cb), None)
                for text, child in buttons:
                    if "continue" in text:
                        user32.SendMessageW(child, 0xF5, 0, 0)  # BM_CLICK
                        dismissed += 1
                        break
                time.sleep(0.8)
            break
        time.sleep(0.5)
    return dismissed


def cpu_percent_core(proc, samples, stop, interval=0.5):
    """Average single-core utilisation via cpu_times deltas. The motion
    scenario renders in short bursts (4 Hz), so instantaneous cpu_percent
    samples mostly read 0 while the average stays meaningful."""
    try:
        p = psutil.Process(proc.pid)
        prev = p.cpu_times()
    except (psutil.NoSuchProcess, psutil.AccessDenied):
        return
    t_prev = time.time()
    while not stop.is_set() and proc.poll() is None:
        time.sleep(interval)
        try:
            cur = p.cpu_times()
            t_now = time.time()
            used = (cur.user - prev.user) + (cur.system - prev.system)
            wall = max(t_now - t_prev, 1e-3)
            mi = p.memory_full_info()
            samples.append({"t": t_now,
                            "cpu_one_core_pct": round(used / wall * 100.0, 2),
                            "rss_mb": round(mi.rss / 1e6, 1)})
            prev, t_prev = cur, t_now
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            break


def materialize(dist: Path, active: Path, fixture_exe: Path):
    """Create a FRESH installed tree; never overlay old files from earlier runs.

    Safe-delete hooks block rmtree on the execution machine. Each invocation
    therefore has a unique installation directory rather than deleting or
    silently retaining obsolete Qt DLLs/plugins from a previous candidate.
    The consumer fixture is copied into that same dist/bin, so Windows DLL
    loader searches the deployed directory, not its developer build tree.
    """
    if active.exists():
        raise RuntimeError(f"isolated install directory already exists: {active}")
    shutil.copytree(dist, active)
    installed_fixture = active / "bin" / "win949-frame-fixture.exe"
    if not installed_fixture.parent.is_dir():
        raise RuntimeError(f"installed package has no bin directory: {active}")
    shutil.copy2(fixture_exe, installed_fixture)
    return active


def run_segment(label, args, viewers, seconds, port, capture_marks, active_dir):
    outdir = Path(args.outdir)
    env = os.environ.copy()
    active = Path(active_dir).resolve()
    # Cloud P1: do NOT append the inherited PATH: it can contain a developer
    # Qt SDK or an old product build tree. Only the deployed package and the
    # Windows OS loader directories may satisfy DLL dependencies.
    windows_root = Path(os.environ.get("SystemRoot") or os.environ.get("WINDIR")
                        or r"C:\Windows")
    if not windows_root.is_dir():
        raise RuntimeError(f"Windows system directory unavailable: {windows_root}")
    env["PATH"] = ";".join((str(active / "bin"), str(active / "plugins"),
                           str(windows_root / "System32"), str(windows_root)))
    # Inherited Qt/QML plugin hints could otherwise load plugins from the
    # build machine even with a clean PATH.
    for name in ("QT_QPA_PLATFORM_PLUGIN_PATH", "QT_PLUGIN_PATH",
                 "QT_QPA_FONTDIR", "QML2_IMPORT_PATH", "QML_IMPORT_PATH",
                 "QT_QPA_GENERIC_PLUGINS", "QTWEBENGINEPROCESS_PATH"):
        env.pop(name, None)
    env["QT_PLUGIN_PATH"] = str(active / "plugins")
    env["QT_QPA_PLATFORM_PLUGIN_PATH"] = str(active / "plugins" / "platforms")
    # The dist ships its own qml/ tree. Without pointing QML at it, the sample
    # app's QtQuick modules fail to resolve and the scene renders blank
    # (all-white marker point; only white-phase marks survive as ambiguous).
    # This is a package-internal path, not a developer-SDK fallback.
    env["QML_IMPORT_PATH"] = str(active / "qml")
    env["QML2_IMPORT_PATH"] = str(active / "qml")
    env["QSG_RHI_BACKEND"] = args.backend
    probe_file, trace_file = configure_capture_env(
        env, label, args.product_resources or args.software_latency, outdir)
    env["QT_LOGGING_RULES"] = "qt.qpa.*=false"
    env["QT_FORCE_STDERR_LOGGING"] = "1"
    env["QT_LOGGING_TO_CONSOLE"] = "1"

    # P2 review: viewer setup (dialog handling + locate) can take ~10 s, so
    # the fixture lifetime buffer must exceed it for every segment.
    fixture_args = ["-plugin", f"hyremote:port={port}",
                    "--scenario", args.scenario, "--phase-ms", str(args.phase_ms),
                    "--size", args.size, "--test-seconds", str(seconds + 20)]
    log(f"{label}: starting fixture ({viewers} viewer(s), {seconds}s)")
    installed_fixture = active / "bin" / "win949-frame-fixture.exe"
    if not installed_fixture.is_file():
        raise RuntimeError(f"isolated installed consumer missing: {installed_fixture}")
    proc = subprocess.Popen([str(installed_fixture)] + fixture_args, cwd=str(active),
                            env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            text=True, encoding="utf-8", errors="replace")
    SPAWNED_PROCESSES.append(proc)
    reader = StdoutReader(proc)
    wait_ready(proc, reader)
    wait_rfb(port)

    # CPU measurement starts only AFTER Viewer setup. Including dialog waits
    # and connection setup in some arms biases their mean CPU percentages.
    samples, stop = [], threading.Event()

    watcher = ScreenWatcher() if capture_marks and viewers else None
    vnc_procs = []
    vrect = None
    if viewers:
        time.sleep(1.0)
        for i in range(viewers):
            if i:
                time.sleep(1.5)
            viewer = subprocess.Popen([args.vncviewer, f"127.0.0.1::{port}"])
            SPAWNED_PROCESSES.append(viewer)
            vnc_procs.append(viewer)
        time.sleep(2.5)
        dismissed = dismiss_encryption_dialog({p.pid for p in vnc_procs})
        if dismissed:
            log(f"{label}: dismissed {dismissed} encryption dialog(s)")
        time.sleep(3.5)
        if watcher is not None:
            match = viewer_window_rect({p.pid for p in vnc_procs}, port)
            fb = tuple(int(x) for x in args.size.lower().split("x"))
            if match is None or not watcher.locate_marker(match[0], fb):
                log(f"{label}: WARNING viewer window/marker not located; "
                    f"latency samples disabled")
    if args.software_latency:
        # Collect a complete ordered colour cycle before the scored interval.
        time.sleep(3.5)
    # Define the measured interval by source time, not stdout delivery order.
    start_ms = time.time() * 1000.0
    end_ms = start_ms + seconds * 1000.0
    cpu_t = threading.Thread(target=cpu_percent_core,
                             args=(proc, samples, stop), daemon=True)
    if not args.software_latency:
        cpu_t.start()
    viewer_records = []
    viewer_threads = []
    if args.product_resources:
        # Attribute only the exact executables launched by this arm. If
        # RealVNC reuses another process, do not attach to or terminate it;
        # that Viewer process's resources remain unqualified.
        for vp in vnc_procs:
            identity_matches = False
            try:
                identity_matches = (vp.poll() is None and os.path.samefile(
                    psutil.Process(vp.pid).exe(), args.vncviewer))
            except (OSError, psutil.Error):
                pass
            record = {"pid": vp.pid, "identity_matches": identity_matches,
                      "alive_at_end": False, "samples": []}
            viewer_records.append(record)
            if identity_matches:
                thread = threading.Thread(target=cpu_percent_core,
                                          args=(vp, record["samples"], stop), daemon=True)
                viewer_threads.append(thread)
                thread.start()
    deadline = time.monotonic() + seconds
    while (time.monotonic() < deadline if args.software_latency
           else time.time() * 1000.0 < end_ms):
        if proc.poll() is not None:
            raise RuntimeError(f"{label}: fixture exited during measurement")
        time.sleep(0.05)

    # Snapshot before terminating any Viewer so teardown is not mistaken for
    # a disconnect during the measurement interval.
    observed_end_ms = time.time() * 1000.0
    for vp, record in zip(vnc_procs, viewer_records):
        record["alive_at_end"] = vp.poll() is None
    stop.set()
    if not args.software_latency:
        cpu_t.join(timeout=2.0)
    for thread in viewer_threads:
        thread.join(timeout=2.0)
    if watcher is not None:
        # No observer from a finished arm may contaminate the next arm.
        watcher.stop_flag.set()
        watcher.join(timeout=1.5)
    # Preserve the cleanup below even if a sampler failed to stop: the data
    # are invalid, but we must not leave an extra CPU/screen worker running.
    sampler_stuck = (cpu_t.is_alive() or any(t.is_alive() for t in viewer_threads)
                     or (watcher is not None and watcher.is_alive()))
    for p in vnc_procs:
        p.terminate()
    try:
        proc.terminate()
        proc.wait(timeout=8)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=5)
    reader.join(timeout=2.0)
    time.sleep(1.0)
    if reader.is_alive():
        raise RuntimeError(f"{label}: stdout reader did not finish")
    # Keep the complete collected arm log outside the compact result summary.
    host_log_file = (outdir / f"{label}-host.log").resolve()
    host_log_file.write_text("\n".join(reader.lines) + "\n", encoding="utf-8")
    seg_marks = [m for m in reader.marks if start_ms <= m["t_ms"] < end_ms]
    if sampler_stuck:
        raise RuntimeError(f"{label}: CPU/screen sampler survived segment cleanup")

    route_transition_lines = [line for line in reader.lines
                              if line.startswith("HYREMOTE_QUICK_CAPTURE=")
                              or line.startswith("HYREMOTE_EXPERIMENTAL_QUICK_CAPTURE=")
                              or line.startswith("HYREMOTE_QUICK_NATIVE_START_FALLBACK=")
                              or line.startswith("HYREMOTE_QUICK_NATIVE_FALLBACK_REASON=")]
    accepted_frame_lines = [line for line in reader.lines
                            if line.startswith("HYREMOTE_QUICK_ACCEPTED_FRAME=")]
    res = {"label": label, "viewers": viewers, "seconds": seconds,
           "backend": args.backend,
           "requested_capture_backend": ("public" if label.startswith("A")
                                         else "default" if args.product_resources or args.software_latency else "native"),
           "measurement_mode": ("software-latency" if args.software_latency else
                                "product-resources" if args.product_resources else "diagnostic"),
           "diagnostic_probe_requested": not (args.product_resources or args.software_latency),
           "route_transition_lines": route_transition_lines,
           "fixture_sha256": file_sha256(active / "bin" / "win949-frame-fixture.exe"),
           "remoteaccess_sha256": file_sha256(active / "bin" / "HyRemoteRemoteAccess.dll"),
           "manifest_sha256": file_sha256(active / "HYREMOTE-MANIFEST.txt"),
           "viewer_sha256": file_sha256(Path(args.vncviewer)),
           "generic_plugin_sha256": {f.name: file_sha256(f) for f in
                                      sorted((active / "plugins" / "generic").glob("*.dll"))},
           "frame_trace_file": str(trace_file) if trace_file is not None else None,
           "frame_trace_sha256": file_sha256(trace_file) if trace_file is not None else None,
           "probe_sha256": file_sha256(probe_file) if probe_file is not None else None,
           "accepted_frame_counts": None if args.product_resources or args.software_latency else {
               "NATIVE": sum(line.endswith("=NATIVE") for line in accepted_frame_lines),
               "PUBLIC": sum(line.endswith("=PUBLIC") for line in accepted_frame_lines),
           },
           **resource_summary(samples),
           "marks_total": len(seg_marks),
           "probe_file": str(probe_file) if probe_file is not None else None,
           "host_log_file": str(host_log_file),
           "host_log_sha256": file_sha256(host_log_file),
           "host_log": reader.lines[-25:]}
    if args.product_resources:
        res["connection_observation"] = connection_observation(
            reader.client_counts, viewers, start_ms, observed_end_ms)
        res["viewer_resources"] = viewer_process_observation(
            viewer_records, viewers, start_ms, observed_end_ms)
        res["host_resource_samples"] = samples
        res["measurement_start_ms"] = start_ms
        res["measurement_end_ms"] = observed_end_ms
    if watcher is not None and args.software_latency:
        observed = [x for x in watcher.observations
                    if start_ms - 12 * args.phase_ms <= x["end_ms"] <= end_ms]
        evidence = software_observations(reader.marks, observed, start_ms, end_ms,
                                         args.phase_ms)
        expected = ("PUBLIC_QT" if label.startswith("A") else
                    "GL_PBO" if args.backend == "opengl" else "D3D11_STAGING")
        # PUBLIC_QT_FALLBACK is intentional in the forced-public arms.
        route_values = {line.split("=", 1)[1] for line in route_transition_lines
                        if line.startswith(("HYREMOTE_QUICK_CAPTURE=",
                                            "HYREMOTE_EXPERIMENTAL_QUICK_CAPTURE="))}
        allowed = ({"PUBLIC_QT", "PUBLIC_QT_FALLBACK"} if label.startswith("A")
                   else {expected, "GL_RHI_PBO_SOURCE" if args.backend == "opengl"
                         else "D3D11_STAGING_SOURCE"})
        if (not route_values or not route_values <= allowed or
                (not label.startswith("A") and any("FALLBACK" in line
                                                   for line in route_transition_lines))):
            evidence["reasons"].append("route-not-proven")
            evidence["status"] = "INCONCLUSIVE"
        evidence["viewer_client_rect"] = getattr(watcher, "rect", None)
        evidence["marker_screen_point"] = watcher.point
        evidence["viewer_scale"] = getattr(watcher, "scale", None)
        if not watcher.point:
            evidence["reasons"].append("viewer-marker-not-located")
            evidence["status"] = "INCONCLUSIVE"
        res["software_latency"] = evidence
        res["physical_presentation_qualification_eligible"] = False
    elif watcher is not None:
        baseline = [s for s in watcher.observations if s["end_ms"] <= start_ms]
        observations = baseline[-1:] + [s for s in watcher.observations
                                       if start_ms < s["end_ms"] <= end_ms]
        detected, ambiguous, pending = match_observations(seg_marks, observations,
                                                          watcher.palette)
        det = [d["detect_ms"] for d in detected]
        measured = [s for s in observations if s["end_ms"] > start_ms]
        valid = [s for s in measured if s["color"] is not None]
        durations = [s["end_ms"] - s["start_ms"] for s in measured]
        intervals = [b["start_ms"] - a["start_ms"]
                     for a, b in zip(measured, measured[1:])]
        censored = right_censored_marks(pending, valid, start_ms, end_ms, args.phase_ms)
        res["viewer_detect_ms"] = {
            "n": len(det),
            "p50": round(statistics.median(det), 1) if det else None,
            "p95": observation_percentile(det, .95, 20),
            "p99": observation_percentile(det, .99, 100),
            "ambiguous": len(ambiguous),
            "pending_unclosed": len(pending),
            "right_censored": len(censored),
            "unclosed_not_censored": len(pending) - len(censored),
        }
        res["viewer_observation"] = {
            "observed_viewers": 1 if valid else 0,
            "window_observed_not_physical_present": True,
            "identity_assumption": "conditional_repeating_palette",
            "product_latency_qualification_eligible": False,
            "clock": "same_host_epoch_ms",
            "percentile_method": "nearest_rank_p95_p99_of_observation_end",
            "start_ms": start_ms, "end_ms": end_ms,
            "valid_samples": len(valid), "invalid_samples": len(measured) - len(valid),
            "observation_status": ("NO_VALID_SAMPLE" if not valid else
                                   "EARLY_OBSERVATION_END" if valid[-1]["end_ms"] < end_ms - args.phase_ms
                                   else "OBSERVED"),
            "capture_duration_p50_ms": round(statistics.median(durations), 1) if durations else None,
            "sample_interval_p50_ms": round(statistics.median(intervals), 1) if intervals else None,
            "capture_duration_p95_ms": observation_percentile(durations, .95, 20),
            "capture_duration_max_ms": max(durations, default=None),
            "sample_interval_p95_ms": observation_percentile(intervals, .95, 20),
            "sample_interval_max_ms": max(intervals, default=None),
            "source_marks": seg_marks, "samples": observations,
            "ambiguous": ambiguous, "unclosed": pending,
            "right_censored_seq": censored,
        }
        res["viewer_detect_samples"] = detected
    return res


def main():
    if sys.argv[1:] == ["--self-test"]:
        observation_self_test()
        return 0
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dist-a", required=True)
    ap.add_argument("--dist-b", required=True)
    ap.add_argument("--active-dir", required=True)
    ap.add_argument("--fixture-exe", required=True)
    ap.add_argument("--qt-prefix", default="C:/Qt/6.8.3/msvc2022_64")
    ap.add_argument("--vncviewer", required=True)
    ap.add_argument("--outdir", required=True)
    ap.add_argument("--source-sha", required=True,
                    help="exact source SHA bound to both dist manifests")
    ap.add_argument("--port", type=int, default=0)
    ap.add_argument("--scenario", default="motion")
    ap.add_argument("--backend", choices=("opengl", "d3d11"), default="opengl")
    # 880x540 keeps the RealVNC Viewer window at a 1:1 pixel display on this
    # desktop (no resampling, so palette colours survive exactly) while still
    # exercising a full-page repaint every tick. The real user page (#567) is
    # larger; local sizing is bounded by the viewer's unscaled display.
    ap.add_argument("--size", default="880x540")
    ap.add_argument("--phase-ms", type=int, default=250)
    ap.add_argument("--gate-scope", choices=("full", "one-viewer"),
                    default="full", help="one-viewer performs the three 1V A/B/A arms; "
                                         "no seven-segment rerun")
    ap.add_argument("--product-resources", action="store_true",
                    help="same installed tree, no diagnostic probes or window observer; "
                         "resource comparison only, not physical presentation")
    ap.add_argument("--software-latency", action="store_true",
                    help="one Viewer, same install, probe/trace off; 40s A/B/A software window observation")
    args = ap.parse_args()
    if args.software_latency and (args.product_resources or args.gate_scope != "one-viewer"
                                  or args.phase_ms != 250 or args.size != "1920x1080"
                                  or args.scenario != "motion"):
        ap.error("--software-latency requires one-viewer, 1920x1080 motion, 250ms phase, no product-resources")
    if (args.product_resources or args.software_latency) and Path(args.dist_a).resolve() != Path(args.dist_b).resolve():
        ap.error("product modes require the same directory for --dist-a and --dist-b")
    args.port = args.port or None
    outdir = Path(args.outdir)
    outdir.mkdir(parents=True, exist_ok=True)

    # one listener port for the whole run; the fixture picks a free one per
    # start only when --port is omitted, and RealVNC needs the same port
    # across segments of one arm, so allocate once here.
    sock = socket.socket()
    sock.bind(("127.0.0.1", 0))
    port = sock.getsockname()[1]
    sock.close()

    results = []
    partial = outdir / "partial-results.jsonl"
    plan = resource_plan(args.gate_scope, args.product_resources)
    if args.software_latency:
        plan = [(label, arm, viewers, 40) for label, arm, viewers, _ in plan]
    dists = {"A": Path(args.dist_a), "B": Path(args.dist_b)}
    for name, dist in dists.items():
        manifest = dist / "HYREMOTE-MANIFEST.txt"
        if not manifest.is_file():
            raise RuntimeError(f"dist-{name} has no HYREMOTE-MANIFEST.txt")
        if f"SOURCE_SHA={args.source_sha}" not in manifest.read_text(
                encoding="utf-8", errors="replace").splitlines():
            raise RuntimeError(f"dist-{name} is not bound to {args.source_sha}")
    # Diagnostic mode retains fresh installations at every arm transition.
    # Product resource comparisons change only the capture route, reusing the
    # same fresh installation (not a version upgrade or rollback rehearsal).
    install_token = f"{int(time.time() * 1000)}-{os.getpid()}"
    current = None
    installed_dir = None
    try:
        for label, arm, viewers, seconds in plan:
            if installed_dir is None or (not (args.product_resources or args.software_latency) and current != arm):
                installed_dir = Path(f"{args.active_dir}-{install_token}-{label}")
                log(f"installing dist-{arm} -> {installed_dir}")
                materialize(dists[arm], installed_dir, Path(args.fixture_exe))
                current = arm
                time.sleep(0.5)
            r = run_segment(label, args, viewers, seconds, port,
                            capture_marks=not args.product_resources,
                            active_dir=str(installed_dir))
            results.append(r)
            with partial.open("a", encoding="utf-8") as fh:
                fh.write(json.dumps(r) + "\n")
    finally:
        for proc in reversed(SPAWNED_PROCESSES):
            if proc.poll() is not None:
                continue
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()

    summary = {"source_sha_b": args.source_sha,
               "source_sha_a": args.source_sha,
               "backend": args.backend,
               "measurement_mode": ("software-latency" if args.software_latency else
                                "product-resources" if args.product_resources else "diagnostic"),
               "physical_presentation_qualification_eligible": False,
               "driver_sha256": file_sha256(Path(__file__)),
               "scenario": args.scenario, "size": args.size,
               "phase_ms": args.phase_ms, "vnc": args.vncviewer,
               "segments": results}
    (outdir / "result.json").write_text(json.dumps(summary, indent=2),
                                        encoding="utf-8")
    log("segments:")
    for r in results:
        d = r.get("viewer_detect_ms", {})
        log(f"  {r['label']:>16}: resource={r['resource_sample_status']} "
            f"samples={r['resource_sample_count']} "
            f"cpu_pct={r['cpu_one_core_pct_avg']} rss_mb={r['rss_mb_max']} "
            f"marks={r['marks_total']} "
            f"detect n={d.get('n')} p50={d.get('p50')} p95={d.get('p95')} "
            f"amb={d.get('ambiguous')}")
    if args.software_latency:
        for r in results:
            e = r["software_latency"]
            log(f"{r['label']}: {e['status']} n={e['measured_matches']} "
                f"bounds={e['percentile_bounds_ms']} reasons={e['reasons']}")
        if any(r["software_latency"]["status"] != "OBSERVED" for r in results):
            return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())

