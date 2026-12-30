# HyRemote Test Catalog

> Final #274 authority. Reconciled against `develop@bee774e76a48c7a23020b5386b42ac7a2bbb56f8` after Phase D. CMake/CTest remain execution authority; this catalog is the semantic/necessity authority for every CTest registered by the top-level product build.
>
> `tests/semantic_ctest_labels.cmake` contains a configure-time drift guard: every configured CTest identity must appear here as an exact Markdown code span, otherwise configuration fails. Standalone PRE projects under `tests/preflight/` are intentionally outside this product CTest inventory.
>
> **Measured history (#393/#736):** TS-1, before grouping: Windows Qt 6.8.3 **94** CTest
> identities, hosted Qt 5.15.2 **50** at its then-current profile, 43 test executables.
> After grouping, Windows Qt 6.8.3 canonical local G2 at PR #736 final head
> `7267cda89302a228686d2beae6ed6d6c7ad0b68d` discovered/executed **79/79 PASS**
> (−15 CTest identities). The **current full-profile Qt 5 discovery count is unmeasured**;
> hosted selected Qt 5 L1 counts are not comparable to full-profile discovery. The
> historical arithmetic projection of 37 is withdrawn, not an accepted measurement.
> Test wall-clock improvement is **unproven**: observed full runs varied by tens of seconds.
> Evidence: [TS-1 baseline](../docs/internal/test-inventory-ts1-2026-10-30.md),
> [local G2 and case evidence](https://github.com/skawu/HyRemote/pull/736#issuecomment-6539634249).
> **When** to run what: [EXECUTION_MANUAL.md](EXECUTION_MANUAL.md). Numbers quoted in older sections below are history.

## Taxonomy

| Layer | Meaning | Normal owner |
| --- | --- | --- |
| T1 | deterministic module/component/private-seam behavior | Core, Runtime, RFB, Widgets/Quick adapters |
| T2 | behavior unique to one peer integration frontend | C++, QML, Generic, QPA |
| T3 | repository/product contract | build/layout/CI/public-contract governance |
| T4 | external consumer/package/deploy/acquisition | clean consumers and deployment |
| T5 | user/adoption/product end-to-end | examples and maintained-viewer product fit |
| T6 | release/candidate truth | release scope/profile/readiness |
| PRE | bounded technical-decision preflight | standalone preflight project/workflow |

All currently registered tests are `KEEP`. Historical `MOVE`/`SPLIT` decisions were completed during Phase B; their current semantic owner is shown below. Capability guards remain registration authority and labels never replace them.

## T1 — Core

| CTest identity | Owner / labels | Necessity and failure meaning |
| --- | --- | --- |
| `hyremote-core-test-frame-lifetime` | Core / unit-fast | Proves asynchronous frame storage ownership. Failure makes captured frame lifetime unsafe. |
| `hyremote-core-test-damage` | Core / unit-fast | Proves damage tri-state/region semantics. Failure makes incremental capture correctness untrustworthy. |
| `hyremote-core-test-timing` | Core / unit-fast | Proves PTS/capture scheduling semantics. Failure invalidates timing/order assumptions. |
| `hyremote-core-test-mailbox` | Core / component-fast | Proves bounded queue/backpressure/drop accounting. Failure invalidates bounded-resource behavior. |
| `hyremote-core-test-transport-handoff` | Core / component-fast | Proves Core↔transport frame/input/event handoff. Failure invalidates the module boundary. |
| `hyremote-core-test-session-lifecycle` | Core / integration-fast | Proves lifecycle, races, partial-start cleanup, stop ownership and deterministic teardown. Failure invalidates Session state/concurrency safety. |
| `hyremote-core-test-session-defaults` | Core / unit-fast | Proves safe valid defaults. Failure makes default construction/configuration unsafe. |
| `hyremote-core-test-input-routing` | Core / component-fast | Proves configured sink/lifecycle routing. Failure invalidates backend-neutral input delivery. |
| `hyremote-core-test-input-normalization` | Core / unit-fast | Proves backend-independent input vocabulary. Failure invalidates cross-transport input semantics. |
| `hyremote-core-test-callback-lifetime` | Core / component-fast | Proves callbacks cannot outlive stop/destruction. Failure exposes use-after-lifetime risk. |
| `hyremote-core-test-callback-exception-boundary` | Core / component-fast | Proves backend callback exceptions do not terminate the host. Failure invalidates exception containment. |
| `hyremote-core-test-dependency-boundary` | Core / contract-fast | Proves Core remains protocol/GUI/platform neutral. Failure invalidates architecture dependency direction. |

## T1 — Shared Runtime / RFB / adapters

| CTest identity | Guard / semantic owner | Necessity and failure meaning |
| --- | --- | --- |
| `hyremote-control-abi-contract-test` | Runtime; C11/C++17 source-only x64 contract | Fixed common C control layout/signatures and bounded table/capability acceptance/rejection; no provider calls, listener, install, or data-plane qualification. Failure invalidates the P01a source contract. |
| `hyremote-runtime-listener-binding-test` | Runtime | Deterministic IPv4 bind-mode/interface/locality decisions from injected interface facts. Failure invalidates listener policy independently of real sockets. |
| `hyremote-runtime-dll-lifecycle-test` | Runtime (Windows OpenGL experiment) | A process without a Runtime import loads the DLL, uses the public C++ facade and verifies real RFB pixels, stops with the viewer attached, checks GL resource retirement, unloads, dispatches GUI work, and repeats. |
| `hyremote-runtime-dll-d3d11-lifecycle-test` | Runtime (Windows D3D11 experiment) | Reuses the dynamic SDK host with D3D11, requiring native staging pixels and no public fallback before stopping, unloading, dispatching GUI work, and repeating. |
| `hyremote-runtime-automatic-surface-model-test` | automatic Runtime available | Automatic surface discovery/model contract. |
| `hyremote-runtime-automatic-composite-capture-test` | automatic Runtime available | Composite geometry/capture contract. |
| `hyremote-runtime-automatic-composite-input-test` | automatic Runtime available | Composite input routing contract. |
| `hyremote-runtime-notifications-test` | automatic Runtime available | Typed Runtime state/client/error notification ordering on real event boundaries. Failure invalidates frontend observability source semantics. |
| `hyremote-viewer-capture-demand-test` | Runtime | #789 bounded static 250ms probe: remote-input wake, reconnect bootstrap, zero-viewer stop and fallback probe. Failure risks excessive static CPU or delayed interactivity. |
| `hyremote-runtime-diagnostics-test` | Runtime | Shared bounded diagnostic report formatting, explicit unknown/none semantics, host-path resolution facts with provenance (#591) and secret-safe single-line error rendering. Failure invalidates the common support report consumed by peer frontends. |
| `hyremote-security-descriptor-test` | Runtime | Descriptor/credential parsing and fail-closed configuration. |
| `hyremote-host-paths-test` | Runtime | #591 host path contract: explicit > environment > config-relative > platform default, fail-closed on an unusable explicit or environment selection, no working-directory fallback. |
| `hyremote-watermark-policy-test` | Runtime | #589 W1 static text watermark policy: Owner defaults (disabled, bottom-right single line, 0.35 opacity), bounded text/opacity/font-size/colour validation, UTF-8 text, and refusal of an explicitly enabled watermark that cannot be rendered. |
| `hyremote-watermark-compositor-test` | Runtime (Qt Gui) | #589 W2 server-side compositor: paints a copy of the frame, never the capture buffer; default bottom-right single line, explicit top-left and tiled layouts, 0.35 opacity blending, DPR scaling, CJK text, deterministic output and refusal of a malformed plane. |
| `hyremote-watermark-frame-decorator-test` | Runtime (Qt Gui) | #589 W2b transport hook: disabled policy installs nothing, composition preserves frame id/geometry/damage, the capture buffer stays byte-identical, the target DPR changes the pixels, and an unsupported format, missing storage or text that cannot fit are refused instead of streamed unwatermarked. P05a checks actual 64 MiB/three independent protected allocations, shared storage and last cross-thread release, temporary pressure versus invalid policy, and (when VNC enabled) two real local RFB viewers recover a new full protected frame after pressure without stale/raw output. |
| `hyremote-target-component-provider-test` | Runtime | Target→capture/input adapter selection. Failure invalidates adapter composition. |
| `hyremote-input-mailbox-admission-test` | Runtime | Bounded input admission/backpressure before GUI delivery. |
| `hyremote-rfb-multi-client-input-test` | VNC | Per-viewer held key/button ownership and disconnect cleanup. Failure allows one viewer to corrupt another viewer's input state. |
| `hyremote-quick-rfb-page-consistency-test` | Qt 6.8.3 Quick + VNC | Actual Quick paint, capture, Core Session and loopback Raw/TRLE decoding. Rejects any framebuffer outside the painted A/B or A/S/B source states. |
| `hyremote-rfb-wire-robustness-test` | VNC | Production-socket fragmentation plus malformed/oversized/unsupported input fail-closed behavior; also decodes TRLE and Raw updates to prove a composed (watermarked) frame reaches the wire intact - including after a damage-only update, across a framebuffer resize, and at a changed device pixel ratio - plus the control case where no decorator means no mark (#589 W2). Closes TG-013/TG-014. |
| `hyremote-vnc-auth-test` | VNC + transport security | VNC Authentication crypto primitive. Failure invalidates credential challenge/response correctness. **Condition:** registered only in a security-on build (`HYREMOTE_WITH_VNC` and the transport-security capability), so it is absent from the default product matrix. |
| `hyremote-rfb-vnc-auth-handshake-test` | VNC + transport security | Wire auth negotiation, wrong credential, no downgrade and bounded stalled auth. Failure invalidates authenticated RFB behavior. **Condition:** security-on build only, like the test above. |
| `hyremote-widgets-capture-test` | Widgets | Ordinary Widgets capture/lifetime/resize/cancellation/target-loss contract. |
| `hyremote-widgets-native-popup-capture-test` | Widgets (native Windows) | #404: a real QLineEdit::createStandardContextMenu() popup captured while it lies completely inside the root, so the framebuffer geometry cannot stand in for popup pixels; asserts a significant pixel change in the menu region and a return to baseline after close. |
| `hyremote-widgets-capture-forced-dpr-test` | Widgets | Executes the same capture contract at deterministic DPR=1.5. Closes TG-001; failure exposes HiDPI geometry/pixel mapping regression. |
| `hyremote-widgets-capture-dpr2-test` | Widgets | Executes the same Widgets capture and cursor-coordinate contract at deterministic DPR=2. |
| `hyremote-widgets-input-routing-test` | Widgets | Widgets input delivery/local coexistence. |
| `hyremote-widgets-input-backpressure-test` | Widgets | Bounded pointer admission without semantic-loss coalescing, protected releases and shutdown balancing under GUI pressure. |
| `hyremote-widgets-input-preflight-test` | Widgets | Behavioral acceptance for the shared Qt window-system pointer ingress: child routing, Qt-owned double-click classification, accepted-time queue-delay independence and wheel propagation. |
| `hyremote-rfb-widget-disconnect-backpressure-test` | Widgets + VNC | Real RFB disconnect cleanup while Widgets input delivery is saturated. TG-020 requires absence when VNC is unavailable. |
| `hyremote-rfb-input-preflight-test` | Widgets + VNC | Production RFB pointer facts reach the shared Qt window-system ingress; Qt owns interval/distance double-click classification. |
| `hyremote-linux-cpu-probe-test` | Runtime (Linux, developer CPU-probe build only) | #609/#789: compiled and registered only with `HYREMOTE_ENABLE_CPU_PROBE=ON`; validates unprivileged process/thread CPU clocks, schema-2 aggregate counters and privacy-safe JSON. Not a release capability or Qt Quick native-frame gate. |
| `hyremote-quick-image-storage-test` | Quick | #609 A1: immutable QImage-backed FrameStorage; verifies exact RGBA premultiplied format admission, implicit sharing without full-frame copy, safe source release, const cross-thread read and alpha/stride contract. Failure invalidates Qt Quick zero-extra-copy frame lifetime. |
| `hyremote-quick-capture-test` | Quick | Ordinary Qt Quick capture/lifetime/resize/target-loss contract. |
| `hyremote-quick-gl-pbo-session-test` | Quick (Linux xcb/Xvfb) | #962 B1/B2: a real offscreen GL session reuses one PBO across two requests, retires/recreates the shared-context worker after invalidation and verifies second-generation pixels. Registered only on Linux because the offscreen QPA cannot create a desktop GL context; CI supplies Xvfb. |
| `hyremote-quick-capture-forced-dpr-test` | Quick | Executes the same Quick capture contract at deterministic DPR=1.5/software backend. Closes TG-002. |
| `hyremote-quick-capture-dpr2-test` | Quick | Executes the same Quick capture and cursor-coordinate contract at deterministic DPR=2/software backend. |
| `hyremote-quick-input-routing-test` | Quick | Qt Quick input delivery/local coexistence. |
| `hyremote-quick-input-backpressure-test` | Quick | Bounded Quick GUI dispatch/backpressure without semantic-loss pointer coalescing. |
| `hyremote-quick-input-preflight-test` | Quick | Behavioral acceptance that Qt Quick owns item hit testing, grabs and double-click classification below the shared Qt window-system ingress. |
| `hyremote-quick-controls-preflight-test` | Quick + QtQuick Controls | Quick control matrix (Button/CheckBox/Slider/Popup), registered only when the QtQuick.Controls QML module is available. It remains product coverage, not Runtime control-specific input logic. |
| `hyremote-rfb-listener-reachability-test` | Widgets + VNC | Real Runtime/RFB wildcard/explicit IPv4 reachability and interface reconciliation. Failure invalidates socket-level reachability while remaining independent of the C++ facade. |

## T2 — C++ frontend

| CTest identity | Capability | Necessity and failure meaning |
| --- | --- | --- |
| `hyremote-remoteaccess-test` | C++ API | Public defaults/config/lifecycle/move/client-count/input/error/fail-closed facade behavior. Failure invalidates the public C++ embedding contract. |
| `hyremote-remoteaccess-error-ack-test` | C++ API | Public diagnostic acknowledgement/reappearance semantics. |
| `hyremote-remoteaccess-target-loss-test` | C++ API | Public facade behavior when the target is destroyed. |
| `hyremote-listener-address-matrix-test` | C++ API + Widgets | Public listener lifecycle/error/configuration including IPv6 fail-closed behavior. Runtime/RFB reachability rows were split out in B4. |
| `hyremote-v01-rfb-product-fit` | C++ API + VNC + Python/viewer tooling | Maintained-viewer framebuffer/input/reconnect/timeout/held-input product-fit evidence. It keeps the special `candidate-evidence` label in addition to semantic labels. |

## T2 — QML frontend

| CTest identity | Necessity and failure meaning |
| --- | --- |
| `hyremote-qml-module-test` | Import/type registration, safe defaults, transactional enable/config/error and target lifetime. Failure invalidates the public declarative wrapper. |
| `hyremote-qml-notifications-test` | Proves QML observes the shared Runtime's typed state/client/error notifications on the object thread. Failure invalidates declarative parity without duplicating Runtime mechanics. |
| `hyremote-qml-resolved-watermark-test` | Actual QML frontend, offscreen Qt Widgets capture and LocalHost RFB Raw pixels: resolved versus requested policy, dual selected stores, restoration, change/clear, host image unchanged and corrupt policy fail-closed. Not native desktop or full four-route qualification. |
| `hyremote-qml-named-instance-scope-test` | Actual QML invocation and shared Runtime named stores: canonical idempotence, duplicate ID/path rejection, late request refusal, no legacy fallback, real LocalHost RFB greeting and persisted selection restore. Not full joint authentication or watermark pixel qualification. |

## T2 — Generic frontend

| CTest identity | Necessity and failure meaning |
| --- | --- |
| `hyremote-generic-plugin-smoke` | Zero-code activation through public Qt plugin APIs while native QPA stays selected. |
| `hyremote-generic-config-test` | Generic launch-syntax/config mapping independent of the plugin loader. Failure invalidates Generic configuration interpretation. |

## T2 — QPA frontend

| CTest identity | Necessity and failure meaning |
| --- | --- |
| `hyremote-qpa-runtime` | One CTest runs basic (plugin/ABI/config/OpenGL), surfaces (multi-window/popup), and recovery (auto-remoteaccess/native-survival) in their individual smoke executables and plugin environments. Each case is named in the PASS/FAIL output; a registered case with no executable, a failing case, or a group that executes nothing is fatal. The conditional OpenGL fixture is the only case that may skip, and the skip is counted and reported. |
| `hyremote-qpa-quick-multi-window-connection-smoke` | Multiple Quick windows through the QPA integration. Kept as its own CTest because its 500 ms startup contract is sensitive to being run inside a group. |

## T3 — repository/product contracts

| CTest identity | Necessity and failure meaning |
| --- | --- |
| `hyremote-build-authority-selftest` | Canonical `build.cmd`/CMake/build.yml behavior; repository-owned after B3. Failure makes build/bootstrap authority untrustworthy. |
| `hyremote-ci-scope-self-test` | CI classifier self-test. Failure can create false-green or over-broad lane selection. |
| `hyremote-mainline-audit-self-test` | Mainline audit retry/verification behavior. |
| `hyremote-branch-name-gate-self-test` | Branch-family governance remains executable rather than prose-only. |
| `hyremote-release-readiness-facts-layout` | Grouped, fail-closed set of 10 cases: release metadata, exact-cell matrix, GA reconciliation, Shared Runtime contract, release authority policy, repository layout, release docs layout, documentation paths, licensing, CI environment baseline. Each former assertion still executes and logs its case name. |

The configure-time catalog-drift assertion in `tests/semantic_ctest_labels.cmake` is also a T3 authority mechanism, but intentionally is not a CTest and therefore does not change inventory/counts.

## T4 — consumer / package / deploy

| CTest identity | Semantic owner / necessity |
| --- | --- |
| `hyremote-acquisition-audit-self-test` | Consumer/repository — proves clean-consumer cache auditing cannot hide source/build-tree acquisition. TG-012 closed. |
| `hyremote-cpp-installed-consumers` | Consumer/C++ — real installed Widgets+C++ and Quick+C++ lifecycle through a clean SDK. |
| `hyremote-generic-installed-consumers` | Consumer/Generic — real installed Generic Widgets/Quick with native platform identity. |
| `hyremote-qml-installed-consumer` | Consumer/QML — clean installed QML-only module is deployed, loaded and executes its shared diagnostic contract. |
| `hyremote-release-readiness-product-claims` | Grouped, fail-closed set of six cases: security/runtime deploy, build/install contract, actual install transaction and failure/recovery/lock, deployment relocation, consumer simplicity, package-acquisition isolation. Each original script executes in its own function scope. |
| `hyremote-qpa-installed-product-fit` | Consumer/QPA — clean installed QPA payload/delegate chain reaches a live RFB listener and emits correlated shared diagnostics. |
| `hyremote-qml-deploy-helper-non-qml` | Consumer/QML — ordinary deploy dispatch remains non-QML. |
| `hyremote-qml-deploy-helper-qml` | Consumer/QML — QML-aware deploy dispatch/import-root preservation. |
| `hyremote-release-readiness-deploy-helper-contract` | Consumer — static deploy/package helper contract. |
| `hyremote-linux-qt-runtime-conflict` | Consumer/Linux deploy — deterministic same-SONAME Qt runtime conflict resolution stays within the selected Qt/deployed lineage and fails closed for ambiguous or foreign candidates. **Condition:** Linux-only; it does not exist on the Windows lanes. |
| `hyremote-release-readiness-source-qpa-authority` | Consumer/QPA — source-QPA deployment authority and negative metadata behavior. |

### QPA deploy-helper matrix — T4/QPA

All entries are distinct positive/negative deployment contracts; a failure means the exact deployment mode or rejection reason is no longer trustworthy:

- `hyremote-qpa-deploy-helper-positive` — One table-driven run for the positive deploy-helper matrix: ordinary, QML-only, QML-composed, installed-payload variants and the explicit single/multi-config Ninja generators when available.
- `hyremote-qpa-deploy-helper-negative` — One table-driven run for the fail-closed rejections: missing/stale QML payload, missing QML import root or module dir, stale QPA metadata, Qt-version mismatch and missing QPA package. Each case must match its expected failure fragment.
- `hyremote-qpa-source-payload-relocation` — Linux-only source-payload relocation contract.

`tests/consumer-installed-sdk` remains a distinct minimal release-evidence cell rather than a normal CTest: it proves the smallest public package/export/deploy closure and is not redundant with the stronger adapter consumers.

## T5 — adoption / product E2E

| CTest identity | Necessity and failure meaning |
| --- | --- |
| `hyremote-v01-example-smoke` | Installs the SDK then independently builds/runs canonical learning paths; proves developer adoption rather than protocol correctness. TG-021 guards registration by C++ API + Runtime + Python. |
| `hyremote-tool-rfb-client` | Headless fake RFB 3.8 server drives the real HyRemoteTool client core: handshake/None, Raw and DesktopSize frames, pointer/key encoding and FPS/byte accounting; rejects malicious refusal text and confirms SecurityTypes refusal, SecurityResult authentication and ServerInit name 4097-byte advertised lengths are all classified malformed-wire in the client-only diagnostic report after real RFB TCP failure; valid ServerInit names (`view-only`, forged `control-enabled`, malicious newline/ANSI) cannot send pointer/key before explicit local opt-in, and disconnect revokes intent. Fails on protocol or telemetry regressions without opening a window. |
| `hyremote-tool-basic-diagnostics` | Local-only diagnostic model: bounded 24 events / 8 KiB JSON, observed-client provenance, finite metrics and string-preserved counters; default endpoint redaction, explicit opt-in limited to structurally valid DNS/IPv4/IPv6 with path/credential/URL negatives; no invented Host identity/CPU/TLS evidence. |
| `hyremote-tool-diagnostic-session` | Local observed-state/SocketError-to-structured-failure projection, bounded per-attempt event reset, client stats/frame/control intent, no raw untrusted error text or inherited endpoint facts, 24-event history and RFB None claim only after Connected. |
| `hyremote-tool-connection-profiles` | Bounded non-secret Tool S1 connection bookmarks: atomic persistence, schema-v0 migration to v1, case-insensitive name/endpoint uniqueness, deterministic recent sorting, malformed/unknown/oversized JSON fail closed, explicit corruption quarantine and safe refusal of an oversized bad-file recovery, concurrent stale recovery cannot quarantine another process's newly saved valid profiles, missing-file-to-empty-file stale-writer rejection, no credentials or startup network activity. |
| `hyremote-tool-language-preference` | Qt-free UI-language policy checks local Auto zh_CN/zh_TW/en_US/fr_FR fallback, manual persistence across restarts, CLI one-launch priority without store mutation, and invalid values. |
| `hyremote-tool-client-ui-profiles` | Boots the real offscreen Tool GUI using isolated temporary bookmarks; verifies no implicit connection, explicit saved-profile selector activation, local create/edit/delete, restart-readable non-secret profile and no hidden control enable. |
| `hyremote-tool-client-ui-diagnostics-compact` | Real offscreen Tool dialog on an actual 800x600 Chinese window with controls fully inside dialog and dialog inside client viewport; explicit action opens an opt-out-redacted local-only preview, validates observed stage/next-step, forbidden endpoint path masking, consent-based clipboard copy without network startup or saved secrets. |
| `hyremote-tool-client-ui-diagnostics-wide` | Same 1366x768 English Tool UI; asserts actual window/dialog/control geometry, localized privacy actions, re-opening does not inherit endpoint reveal, compact report and no implicit connection. |
| `hyremote-tool-client-ui-servername` | Real Tool UI signal test: ServerInit display names `view-only`, `control-enabled`, malicious newline/ANSI/forged status cannot imply Host permission, change local ViewOnly, contaminate stdout or carry ControlRequested through disconnect/reconnect. |
| `hyremote-tool-client-ui-language-repeat` | Runs the actual offscreen Tool combo signal while a launch-only English CLI override matches its already selected index; persists a new English manual preference over an existing saved Chinese setting without touching the user's profile. |
| `hyremote-tool-client-ui-language-save-failure` | Runs the actual offscreen Tool combo against an unwritable settings path; proves language remains usable while a visible warning says the setting was not persisted. |
| `hyremote-tool-client-ui-cli-en` | Boots the actual offscreen HyRemoteTool application with an explicit --language=en launch override and verifies it renders English without connecting or altering persistent settings. |
| `hyremote-tool-developer-workbench` | Qt6-only H-T01=B seam: real QML developer workbench root, four reachable pages at 800x600/1366x768 and both languages plus font scaling, isolated SDK/Kit static-check fixtures, four-route guidance, offline read-only state, redacted diagnostic preview and CLI/legacy entry reachability. |
| `hyremote-tool-client-ui` | Constructs the real HyRemoteTool client window offscreen and verifies the connection bar, framebuffer view and telemetry surface exist; it must not connect or open a listener. |

`hyremote-v01-rfb-product-fit` is listed under C++ above because its current registration lives with the C++ maintained-viewer harness, but semantically it is T5/RFB E2E evidence.

Unregistered assets `tests/product-e2e/example_product_fit.py` and `qml_product_fit.py` remain explicit deferred P2 execution-ownership debt in `COVERAGE_GAPS.md`; source files without execution authority are not counted as evidence.

## T6 — release/candidate authority

| CTest identity | Necessity and failure meaning |
| --- | --- |
| `hyremote-release-preparation-correction` | Protected release-branch correction rule: re-basing onto the exact develop candidate is admitted; extra product drift, CMake changes beyond VERSION, or edited pending notes are rejected. |
| `hyremote-release-scope-self-test` | Exact release-train scope selection/rejection logic. |
| `hyremote-release-authority-v02-user-first` | V0.2 user-first release authority, including conditional secure-evidence semantics. |
| `hyremote-release-profiles` | One table-driven CTest for every release-profile case: development sentinel, retired pre-GA labels, progressive V0.1/V0.2/V0.3 profiles, and V1 all/C++/Generic subsets. Each case is named in the PASS/FAIL output; rejected cases must fail closed. |

The release-profile matrix intentionally uses separate CTest identities because each representable or retired profile is an independent fail-closed release-authority contract.

## Current registration reconciliation

Reference configuration: top-level tests, `cpp,qml,generic,qpa`, VNC enabled, Qt 6.8.3; transport security availability determines two conditional auth tests. The following numeric history predates MERGE_CASES and is not its acceptance result.

- current #335 exact-head security-enabled inventory: Linux **113**, Windows **112**;
- security-off equivalent: Linux **111**, Windows **110**; CI #581 executed those exact full-config counts;
- the one platform-only identity remains Linux `hyremote-qpa-source-payload-relocation`;
- the post-#358 graph includes `hyremote-runtime-diagnostics-test`, then #335 adds `hyremote-qml-installed-consumer` and `hyremote-qpa-installed-product-fit` cross-platform;
- the two security-only identities are `hyremote-vnc-auth-test` and `hyremote-rfb-vnc-auth-handshake-test`;
- #274 final reconciliation adds no CTest identity, so these counts remain unchanged.

The historical Phase-A/#300 95/94 inventory is retained only as a before-refactor baseline in `EXECUTION_BASELINE.md`; it is no longer current registration authority.

## Closed and deferred findings

Closed by the #274 workstream: TG-001/002/003/004/005/006/007/008/009/012/013/014/019/020/021. There is no remaining confirmed P0/P1 gap.

Deferred P2 findings TG-010/011/015/016/017/018 retain explicit owner/rationale in `COVERAGE_GAPS.md`. They are intentionally not implementation scope for this closeout.

## PRE — outside normal inventory

`tests/preflight/` remains a standalone CMake project for bounded technical-risk evidence (currently TLS transition/VeNCrypt feasibility). PRE results do not count toward product CTest registration and do not replace product/release acceptance.
