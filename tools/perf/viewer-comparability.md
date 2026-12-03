# #967 Offline Viewer comparison

Run `python tools/perf/audit_viewer_comparability.py A1 A2` before interpreting
a one-Viewer A/A pair. Each directory contains the original result.json and
runtime-frame-trace.jsonl. Add comparison-environment.json from observations
made during the run. Record qt_version, qt_kit_sha256, rhi_backend, render_loop,
gpu_driver, display_mode (including scale), refresh_hz, display_session,
window_visibility, rfb_encoding, sampler_sha256, capture_route (public or gl),
trace_sha256 and viewer_qpc_hz. Use host_clock=host_monotonic_ns,
viewer_clock=viewer_qpc and interval_policy=separate_clock_domains only if
the original measurement supports those statements. Missing values stay
NOT_INSTRUMENTED. Legacy archives may lack the actual QSG selection and QPC
frequency. Do not reconstruct them from desired settings.

Exit 2 blocks interpretation. MATCHED_METADATA checks the recorded identity and
sample accounting, and still requires comparing Host stage and local swap
drift against the preregistered bounds. It does not attest the environment,
validate a product or measure Viewer decode or physical present. Use --mode ab
only for an authorized same-SHA comparison with distinct Runtime builds. The
same Host binary is required to isolate the Runtime change.

Binary hashes are declared by result.json. The audit does not open the
executables. Every recorded request must have submit and source completion
stages. A terminal completion without a content timestamp cannot establish
successful capture, even if the terminal was legitimate or another request
completed successfully.
The Host trace must also show exactly one positive Viewer ID in socket queue
events. This conservative whole-trace check rejects reconnects and extra
viewers, including those outside the steady sample window. It does not prove
that no additional connection existed without receiving a frame.

## Current native-capture comparison profile (#609 / #1016)

This is the existing G5 targeted diagnosis / G6 qualification path, not an
additional gate. The Cloud Owner owns the profile, measurement method and
interpretation; the Local Owner owns the authorized Windows build and real
Viewer execution. Reuse the existing tools and evidence before scheduling a
new run. The historical #967 offline audit above has its own metadata contract
(public/GL, separate clock domains); do not mark it passed by translating
missing fields from this window-observation profile.

| Stage | Fixed existing entry | Required evidence |
| --- | --- | --- |
| G0 measurement correction | `python tools/perf/tests/win949_frame_first/realvnc_ab.py --self-test` | Late mark, ambiguous alias/interval, missing baseline, invalid clock and insufficient sample oracle; no Qt/Viewer build |
| G5 root-cause diagnosis | Existing `realvnc_ab.py` with `--gate-scope one-viewer --backend d3d11 --scenario motion --size 880x540 --phase-ms 250`; A1/B/A2 each 20s | Same build and verified hashes, actual public/native route, identical Viewer/Kit/GPU/loop/scale/refresh/network; 16ms mover; per-arm stage traces and visible samples |
| G1 implementation | `tools/test/plan_tests.py` advisory + canonical affected `build.cmd test --test-filter=REGEX` for the actual changed contract | Existing case identity, expected oracle, actual build/profile and result; no performance run on an unfinished slice |
| G2/G6 | Existing mandatory protected checks and original #1016 candidate profile | Complete product acceptance, actual pixels, 0/1/2V and applicable local UI/latency/resources/lifecycle; per-viewer evidence, not a CPU-only or CI-only result |

G5 may use OpenGL instead of D3D11 only for a separately justified unresolved
stage; no repeated seven-segment test for localization. The seven-segment
`full` path is a 0/1/2V resource/rollback exercise, not a matched-load A/B/A.
Its current single observed window is not per-viewer 2V latency qualification.
A single 20s arm with a 250ms marker period cannot establish P99 with 100
samples. Do not extend it just to print P99; use the original candidate
qualification plan when that claim is required.

Keep the actual run evidence under its existing output directory until the
Cloud Owner has accepted the analysis. Record full source SHA and actual
fixture/Runtime/plugin/Viewer hashes (same source manifest is not a binary
identity), executed command/profile, actual route/encoding, environment and
arm labels. Preserve `result.json` (per-mark source timestamps, observation
start/end and RGB, matched interval bounds, ambiguous/unclosed/right-censored
counts, observed Viewer count), per-arm existing frame-trace/CPU JSONL and
the small relevant host log. Keep full SHA-256 and the minimal sufficient
redacted excerpts/summary in the owning Issue; clean the temporary outputs
only after the evidence consumer has accepted them or a replacement durable
evidence location is verified. A hash alone cannot recover the diagnosis.

`viewer_detect_ms` is a same-host epoch-based window-observation proxy, not
Viewer decode or physical present. Match in source-time order after the
measurement interval, not stdout arrival order. A valid transition has a
known preceding sample and one eligible unresolved mark; a mark occurring
inside the current sample, duplicate palette candidates and invalid/missing
baseline are ambiguous. Record sample duration/gap and sample count; do not
replace missing samples with desktop pixels or silently count ambiguities as
success. P95/P99 use nearest rank with at least 20/100 valid observations;
otherwise null. Right-censored is a subset of unclosed marks with less than
one marker phase of remaining valid observation; it is not a PASS or proof
of loss. Colour identity is a proxy, not a globally unique frame identity.
Do not decide a 20–40ms regression if sampling uncertainty/drift overlaps it.

Use the existing `attribute_frame_stages.py` and `analyze_frame_trace.py` on
each retained host trace, pairing actual request/frame/viewer/update identities.
Never subtract epoch marker times from steady-clock events without a verified
bridge, or subtract independent percentiles as if they were paired samples.
For a current stage regression, the Cloud Owner identifies the affected
source mechanism and the smallest correction before authorizing implementation;
if evidence is inadequate, record the exact missing segment. No parameter
sweep, new runner, arbitrary alternate commands or rerun to obtain a favourable
number. Original product acceptance conditions and protected gates are unchanged.

## Tagged Qt source and what to observe

* Qt 5.15.2 (104eae5b17b0ec700391e9539ee3a4f638588194) and Qt 6.8.3
  (2ec235a2235a119887683e55787b93f99dc5f12f) implement update as scheduling.
  GUI/basic performs polish and sync in renderWindow; threaded polishes on the
  GUI side and syncAndRender operates on the render thread. Qt 5 also has a
  Windows-specific loop. Actual exposure and context teardown matter; the
  chosen loop cannot be inferred from the OS or environment request alone.
  [Qt5 update](https://github.com/qt/qtdeclarative/blob/104eae5b17b0ec700391e9539ee3a4f638588194/src/quick/items/qquickwindow.cpp#L418)
  [Qt6 update](https://github.com/qt/qtdeclarative/blob/2ec235a2235a119887683e55787b93f99dc5f12f/src/quick/items/qquickwindow.cpp#L378)
  [Qt5 basic](https://github.com/qt/qtdeclarative/blob/104eae5b17b0ec700391e9539ee3a4f638588194/src/quick/scenegraph/qsgrenderloop.cpp#L504)
  [Qt5 Windows loop](https://github.com/qt/qtdeclarative/blob/104eae5b17b0ec700391e9539ee3a4f638588194/src/quick/scenegraph/qsgwindowsrenderloop.cpp#L446)
  [Qt6 basic](https://github.com/qt/qtdeclarative/blob/2ec235a2235a119887683e55787b93f99dc5f12f/src/quick/scenegraph/qsgrenderloop.cpp#L563)
  [Qt6 threaded polish/exposure](https://github.com/qt/qtdeclarative/blob/2ec235a2235a119887683e55787b93f99dc5f12f/src/quick/scenegraph/qsgthreadedrenderloop.cpp#L1219)
* Qt5 emits afterRendering after drawing, before direct GL swap; optional RHI
  takes its own endFrame path. Qt6 emits afterRendering before endFrame and
  afterFrameEnd at the end of frame processing. The public frameSwapped signal
  means queued presentation. These callbacks establish neither physical present
  nor Viewer decode. Qt6 begin/endExternalCommands delegates to the current RHI
  command buffer. It does not make an arbitrary read framebuffer eligible.
  D3D11 submission and staging are independent of the GL PBO route.
  [Qt5 render callback](https://github.com/qt/qtdeclarative/blob/104eae5b17b0ec700391e9539ee3a4f638588194/src/quick/items/qquickwindow.cpp#L619)
  [Qt5 threaded swap](https://github.com/qt/qtdeclarative/blob/104eae5b17b0ec700391e9539ee3a4f638588194/src/quick/scenegraph/qsgthreadedrenderloop.cpp#L850-L875)
  [Qt6 threaded endFrame](https://github.com/qt/qtdeclarative/blob/2ec235a2235a119887683e55787b93f99dc5f12f/src/quick/scenegraph/qsgthreadedrenderloop.cpp#L765-L802)
  [Qt6 external commands](https://github.com/qt/qtdeclarative/blob/2ec235a2235a119887683e55787b93f99dc5f12f/src/quick/items/qquickwindow.cpp#L3420-L3470)
* The public grab contract is asynchronous. Both tagged implementations
  connect setup/render directly to scene graph signals and post completion to
  the result object's event loop. Qt5 sets the texture size directly subject
  to minimum FBO size; Qt6 multiplies by effective DPR and sets image DPR.
  The internal render implementation is a diagnostic reference.
  [Qt5 grab](https://github.com/qt/qtdeclarative/blob/104eae5b17b0ec700391e9539ee3a4f638588194/src/quick/items/qquickitemgrabresult.cpp#L227-L347)
  [Qt6 grab](https://github.com/qt/qtdeclarative/blob/2ec235a2235a119887683e55787b93f99dc5f12f/src/quick/items/qquickitemgrabresult.cpp#L215-L339)

HyRemote calls grabToImage in quick_target.cpp:619 and hooks afterRendering
in quick_gl_pbo_capture_source.cpp:582, bracketing Qt6 external commands at
line 1107 (develop 01a3941). Compare request-to-submit and submit-to-complete
separately using the existing stage analyzer. The latter interval contains
multiple costs and cannot isolate GPU execution. If identical OFF A/A still
drifts, stop before attributing any difference to the GL route. If Qt Host
timings stay stable while desktop detection changes, inspect Viewer polling
and desktop composition before changing capture callbacks.
