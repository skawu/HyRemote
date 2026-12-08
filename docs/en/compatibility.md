> **2026-10-22 Owner #563 Windows-first platform evidence policy:** Windows x86_64 is the only mandatory physically/runtime-qualified platform for new Feature/RC/GA. Linux desktop, ARM64/EGLFS and Wayland are *User-validation pending*, not GA-Supported based on Qt portability alone. They do not block releases for lack of a runner/viewer/board. User-reported reproducible issues are triaged for bounded hotfixes. Historical V0.3.0.0 release artifacts and claims remain published history. See [platform policy](../internal/windows-first-platform-validation-policy-2026-10-22.md).

# HyRemote Compatibility Matrix

> Language / 语言: **English** | [中文](../compatibility.md)

> **Current release status (2026-12-07):** The latest published release is `V0.3.5.2` (source distribution). This maintenance release declares no new Qt/platform/integration qualification cells; the qualified cells below remain the evidence-backed baseline. `V0.3.6.0` native capture and `V0.3.7.0` workbench are in-development trains, not published releases or new platform-support claims. See the [V0.3.5.2 release notes](../releases/v0.3.5.2.md) for current maintenance evidence.

HyRemote states compatibility only for environments with an explicit product status. Similar Qt APIs, a nearby patch version, another operating system, or a comparable graphics backend do not create a support claim.

## Status definitions

- **Supported:** qualified for the current product line. The C++ API, QML API, Generic Plugin, and QPA are peers. None is a primary or preview tier over another.
- **Limited:** qualified only under the stated narrower condition, such as QPA's exact Qt private ABI.
- **Experimental:** buildable only through an explicit internal opt-in, with known failing capture/input coverage and no normal-user entry. It is not a support claim, and it must never be presented as qualified.
- **TODO:** planned product coverage that is not yet available or qualified.
- **Unsupported:** outside the stated product contract or known not to work for the stated combination.
- **Not applicable:** the route cannot exist for that combination, for example a Qt 5 QPA plugin where only the exact Qt 6.8.3 private ABI is supported.
- **Detected, not qualified:** the Qt family is discovered by the Kit resolver but has no qualified cell; detection never implies support.

## Historical released V0.3.0.0 reference matrix (unchanged at publication)

The Linux Supported/Limited statuses immediately below are historical V0.3.0.0 *release-time claims*, **not** new Windows-first GA qualification results. For new Feature/RC/GA, Linux is `User-validation pending` and does not block releases; do not infer currently tested support from historical rows.

**New-version support status:** `Supported`/ `Limited` = independently qualified within an exact Windows profile; `User-validation pending` = no current target-system acceptance, no automatic support claim; `Unsupported` = known unavailable target.

The V0.3.0.0 publication historically named **Qt 6.8.3 on Windows and Linux x86_64**. Owner #563 changes the **forward-looking** qualification platform to Windows only.

| Qt | Platform | Integration | UI target | Status | Notes |
| --- | --- | --- | --- | --- | --- |
| 6.8.3 | Windows x86_64 | C++ API | Widgets | **Supported** | Public Qt APIs, explicit Runtime lifecycle |
| 6.8.3 | Windows x86_64 | C++ API | Qt Quick | **Supported** | Same `HyRemote::RemoteAccess` entry |
| 6.8.3 | Linux x86_64 | C++ API | Widgets | **Supported** | Public Qt APIs, explicit Runtime lifecycle |
| 6.8.3 | Linux x86_64 | C++ API | Qt Quick | **Supported** | Same `HyRemote::RemoteAccess` entry |
| 6.8.3 | Windows x86_64 | Generic Plugin | Widgets / Quick | **Supported** | Zero-code path, preserves native Qt platform |
| 6.8.3 | Linux x86_64 | Generic Plugin | Widgets / Quick | **Supported** | Zero-code path, preserves native Qt platform |
| 6.8.3 | Windows x86_64 | QML API | Qt Quick | **Supported** | Thin declarative frontend over Shared Runtime |
| 6.8.3 | Linux x86_64 | QML API | Qt Quick | **Supported** | Thin declarative frontend over Shared Runtime |
| 6.8.3 exact | Windows x86_64 | QPA | Widgets / Quick | **Limited** | Private ABI; native delegate `qwindows` |
| 6.8.3 exact | Linux x86_64 | QPA | Widgets / Quick | **Limited** | Private ABI; native delegate `qxcb` |
| 5.15.2 | Windows x86_64 | C++ API | Widgets | **Limited** | Legacy Qt5 lane: Runtime, Tool, examples and installed consumer build/deploy; 62/62 CTest. Quick is build-only/experimental; QML/QPA/Linux are not qualified |

The table describes the current product line only. It does not imply that every graphics configuration inside a Widgets or Quick application is qualified. Its 5.15.2 row is the original V0.3.0.0-era legacy record; the current state of every Qt 5 route was decided by Owner D2 (2026-10-27) and is stated in the current development-line table below.

## Current development line: V0.3.4.0 exact cells (historical qualification baseline; V0.3.5.1 declares no new cells)

The table below records the exact Qt/platform/integration qualification evidence obtained on the V0.3.4.0 candidate `c57dae0`; it remains the historical baseline for the currently declared support cells. V0.3.5.1 carries these existing cells forward but its maintenance notes do not declare additional Qt/platform qualification. The V0.3.4.0 D05 physical evidence must not be described as rerun on V0.3.5.1. Current maintenance evidence is in the [V0.3.5.1 release notes](../releases/v0.3.5.1.md). A cell is the full combination of exact Qt patch, compiler/ABI, OS/architecture, integration route and UI target; one passing cell never implies another combination.

| Exact Qt | Compiler / ABI | Platform | Integration | UI target | Status | Evidence and boundary |
| --- | --- | --- | --- | --- | --- | --- |
| 6.8.3 | msvc2022_64 | Windows x86_64 | C++ API | Widgets | **Supported** | Windows product matrix and installed consumer; explicit Runtime lifecycle |
| 6.8.3 | msvc2022_64 | Windows x86_64 | C++ API | Qt Quick | **Supported** | Same `HyRemote::RemoteAccess` entry; Quick capture/input regression passes |
| 6.8.3 | msvc2022_64 | Windows x86_64 | QML API | Qt Quick | **Supported** | Installed QML consumer and QML tests |
| 6.8.3 | msvc2022_64 | Windows x86_64 | Generic Plugin | Widgets / Quick | **Supported** | Preserves the native Qt platform identity; package and tests pass |
| 6.8.3 exact | msvc2022_64 | Windows x86_64 | QPA | Widgets / Quick | **Limited** | Exact 6.8.3 private ABI only (`qwindows`); no other Qt patch |
| 5.15.2 | msvc2019_64 | Windows x86_64 | C++ API | Widgets | **Limited** | Runtime, Tool, examples and installed consumers (CMake + qmake) build and run; the released candidate `c57dae0` passed the Windows Qt 5 lane **65/65 CTest** and the RealVNC 7.15.1 D05 physical run |
| 5.15.2 | msvc2019_64 | Windows x86_64 | C++ API | Qt Quick | **Experimental** | Internal `HYREMOTE_QT5_ENABLE_QUICK=ON` only; capture/input tests fail, normal entry is hidden; never to be called supported |
| 5.15.2 | msvc2019_64 | Windows x86_64 | QML API | — | **Unsupported** | Owner D2: Qt 5 QML is outside the declared scope |
| 5.15.2 | msvc2019_64 | Windows x86_64 | Generic Plugin | — | **Unsupported** | Owner D2: Generic requires Qt 6.8 or newer |
| 5.15.2 | msvc2019_64 | Windows x86_64 | QPA | — | **Not applicable** | Owner D2: QPA exists only for the exact Qt 6.8.3 private ABI; the Qt 5 QPA build is rejected |
| 6.5 / 6.12 | — | — | — | — | **Detected, not qualified** | Separate post-V1.0-GA admission under #605; detection is not support |
| any Qt | — | non-Windows (Linux/Wayland/ARM64/EGLFS) | — | — | **User-validation pending** | No target-system evidence; never blocks a Windows version and is never Supported |

Viewer boundary: **RealVNC Viewer 7.15.1** is the required maintained viewer for V0.3.4.0. The D05 physical run on the released candidate `c57dae0` (Windows Qt 5.15.2 and Qt 6.8.3 Widgets hosts) recorded connection, keyboard press/release, close + reconnect, DPR 1.5 and protocol-level TRLE. Right-click input reaches the host, but the native context menu in the remote screenshot is `NOT_CONFIRMED`; per Owner D1 it moves to V0.4.0.0 qualification and is not recorded as PASS. No other viewer inherits these results.

## Qt LTS policy

**First GA LTS support target (#594/#605; [canonical roadmap](../internal/product-version-delivery-roadmap-2026-10-23.md)): ONLY Qt 5.15 and Qt 6.8, on genuinely qualified Windows x86_64 cells. Qt 6.5 and Qt 6.12 are explicitly AFTER V1.0 GA; they are NOT pre-RC/GA release blockers and are NOT currently declared Supported.**

HyRemote supports selected Qt LTS families and does not automatically promise every Qt release.

Current state:

- **Qt 6.8 LTS:** current reference family; the exact Windows x86_64 reference SDK is Qt 6.8.3 (msvc2022_64), and QPA exists only for that exact private ABI.
- **Qt 5.15 LTS:** Limited legacy lane on the exact Qt 5.15.2 Windows x86_64 cell (msvc2019_64): C++/Widgets Runtime, Tool, examples and installed consumer are build/install/test qualified. Qt 5 Quick is **Experimental** (internal opt-in only, normal entry hidden); Qt 5 QML and Generic are **Unsupported** and Qt 5 QPA is **Not applicable** (Owner D2, 2026-10-27); Linux and ARM64 Qt 5 are user-validation pending and are not implied by the Windows Widgets cell.
- other Qt LTS or non-LTS families: no support claim without an explicit compatibility row; Qt 6.5 and 6.12 stay detected-but-not-qualified before V1.0 GA.

Public Qt frontends and QPA follow different rules. **Note: the shared Runtime currently contains a narrowly scoped Qt Private window-system remote-input/high-DPI implementation** (Human `AR-04=A`). This does not introduce the QPA platform-entry ABI into the C++/QML/Generic frontend sources, but it does constrain binary reuse of the shared SDK across Qt Kits. Require exact relevant Qt Kit/platform evidence before claiming additional supported cells. See [ADR-0008](adr/0008-stage02-human-approved-architecture-decisions.md).

The additional frontend distinctions are:

- C++, QML, and Generic primarily depend on public Qt APIs and can be qualified by Qt family or version range;
- QPA depends on the Qt private ABI and must be qualified per exact Qt patch and platform combination.

A Qt patch that is compatible through public APIs does not automatically make a QPA binary compatible.

## Operating systems

Current desktop reference platforms:

- Windows x86_64;
- Linux x86_64.

Passing on one operating system does not imply the same result on the other.

> **Owner #563:** only the claimed Windows Qt LTS reference cells require formal V0.4 qualification. Linux may be reported by users, without blocking the candidate.

## Product payload compatibility

| Product payload | Compatibility expectation |
| --- | --- |
| `HyRemote::RemoteAccess` | Shared Runtime used by the C++ API and internally by the other integration technologies |
| QML `HyRemote` module | Declarative payload over the same Shared Runtime |
| Generic Plugin | Public Qt generic-plugin payload; must preserve the application's native Qt platform identity |
| `qhyremote` QPA plugin | Exact-Qt private-ABI payload; delegates to the qualified native platform integration |
| Core | Internal implementation component, not an independent SDK or Runtime compatibility surface |

Applications must not mix payloads from unrelated HyRemote SDK builds or use a build-tree copy to repair an incomplete deployed package.

## Widgets scope

The portable correctness baseline supports qualified QWidget top-level targets through the Widgets adapter path.

Basic Widgets support does not automatically qualify configurations involving:

- `QOpenGLWidget`;
- embedded or native child windows;
- unusual platform-native ownership;
- third-party rendering engines that bypass normal QWidget rendering assumptions.

These cases receive explicit qualification when they enter the product matrix.

## Qt Quick scope

The portable correctness baseline supports qualified `QQuickWindow` targets through the public asynchronous Quick capture path.

### Quick-only deployment

A Quick-only application can disable the Widgets adapter so the shared Runtime does not load `Qt6Widgets` merely because another UI family exists:

```text
-DHYREMOTE_BUILD_WIDGETS_ADAPTER=OFF
-DHYREMOTE_BUILD_QUICK_ADAPTER=ON
```

Set both in the `cmake` section of `build.yml`, then clean and rebuild. This keeps one Core and one Shared Runtime; Quick capture/input use the Quick adapter.

On Windows x86_64, `dumpbin /dependents HyRemoteRemoteAccess.dll` has been used to verify that the Quick-only Runtime depends on `Qt6Quick/Qt6Gui/Qt6Core/Qt6Network` but not `Qt6Widgets`. Clean-rootfs ARM64/EGLFS runtime validation still requires the target board.

Basic Qt Quick support does not automatically qualify configurations involving:

- Quick3D;
- custom FBO or render-node pipelines;
- unusual graphics backends;
- `QQuickWidget` mixed Widgets and Quick composition;
- foreign or native windows outside the application's normal Qt surface model.

> **TODO V0.4:** qualify representative real-world rendering and application combinations instead of broadening claims by inference.

## Generic Plugin compatibility

Generic Plugin is the preferred zero-code path when the application can keep its normal Qt platform.

A compatible Generic deployment satisfies all of the following:

- the application source remains Qt-only;
- the application does not link `HyRemote::RemoteAccess`;
- HyRemote is activated through Qt's generic-plugin mechanism;
- the native Qt platform identity remains `windows`, `xcb`, or the platform the application normally uses;
- the deployed tree contains both the Generic Plugin and the normal native Qt platform plugin;
- runtime does not depend on the original HyRemote or Qt build tree.

Generic compatibility is a public-Qt claim and is not tied to the QPA private ABI.

## QPA compatibility

QPA is a specialized zero-code route with a narrower compatibility boundary.

Current reference pairs:

| Qt | OS | Native delegate | Status |
| --- | --- | --- | --- |
| 6.8.3 exact | Windows x86_64 | `qwindows` | peer route |
| 6.8.3 exact | Linux x86_64 | `qxcb` | peer route |

Do not infer support for another Qt patch, Wayland, EGLFS, macOS, or another platform plugin from these rows.

> **TODO:** add a new QPA row only after the exact Qt, private-ABI, and platform combination is qualified.

## Transport and viewer boundary

The current transport baseline is bounded RFB 3.8.

Current product behavior:

- LAN-capable listener behavior by default;
- standard RFB remote viewing;
- optional remote input;
- reconnect without rebuilding the application Runtime;
- `Insecure` is unauthenticated and unencrypted, for a trusted LAN only;
- conditional RFB VNC authentication only when HyRemote was built with the transport-security capability and a valid security descriptor is configured;
- no stream encryption in the current product line;
- `AuthenticatedEncrypted` is unavailable and fails closed before listener creation.

The default build must not be interpreted as providing authenticated transport merely because the public API exposes the `Authenticated` profile.

Viewer interoperability claims are added only for viewers and versions that have been exercised explicitly. One successful connection does not broaden the compatibility matrix for every viewer implementation.

## Input compatibility

Remote input compatibility includes lifecycle behavior, not only ordinary pointer and key delivery.

The product must keep supported held key and button state balanced across disconnect and Runtime stop. Unsupported input-method, composition, or key cases are documented, not guessed.

## Deployment compatibility

A supported deployment path runs from the application's deployed tree without depending on:

- the original HyRemote SDK path;
- the HyRemote build tree;
- a Qt SDK plugin path used as a runtime crutch;
- manually copied internal HyRemote implementation files.

The product deployment entry point is `hyremote_deploy()`. See [`../guide/deployment.md`](../guide/deployment.md).

## Embedded and platform expansion

The V0.3.0.0 historical matrix is desktop x86_64. For future versions under Owner #563, ARM64, embedded Linux and EGLFS/Wayland are *User-validation pending*, not mandatory pre-GA or pre-RC qualification. A real user issue may trigger a bounded bugfix/hotfix without delaying Windows releases. Additional BSP, SoC, or platform expansion beyond the declared GA reference cells is admitted separately as later coherent outcomes. Hardware or vendor acceleration has no preassigned version or GA placement; it is admitted through its recorded activation authority only when measured performance evidence proves a portable-baseline SLO or resource blocker.

Embedded deployment is a later product line, not part of the current desktop claim.

Planned directions:

| Direction | Current state |
| --- | --- |
| ARM64 embedded Linux | User-validation pending, nonblocking; no exact Feature version reserved |
| RK3588 / EGLFS or Wayland | User-validation pending, nonblocking; no exact Feature version reserved |
| NXP i.MX class | TODO, separately admitted platform expansion beyond the declared GA cells |
| DMA-BUF / GBM / external-buffer paths | TODO, conditional implementation through recorded authority (#123) after measured performance evidence proves a blocker; no version placement |
| RKMPP / VAAPI / platform hardware encoding | TODO, conditional implementation through recorded authority (#123) after measured performance evidence proves a blocker; no version placement |
| OpenHarmony | Long-term direction; no current support claim |

Desktop evidence does not imply embedded support, and one BSP does not imply an entire SoC or platform family.

## Compatibility rules

1. Supported, Limited, TODO, and Unsupported are not interchangeable.
2. Windows results do not substitute for Linux results, or the reverse.
3. Public Qt API compatibility does not imply QPA private-ABI compatibility.
4. Basic Widgets or Quick support does not automatically qualify every graphics or rendering configuration.
5. Desktop x86 results do not imply embedded Linux support.
6. Hardware acceleration support is independent of the stable application integration contract.
7. New support rows are added only when the product can state the exact Qt, OS, integration path, application scope, and known limitations.
