# Test execution manual (G0–G6)

Authority: #393 records the gates, #394 the inventory work, #274 the catalog. This file states **when** a test is run,
not what it asserts (that stays in `TEST_CATALOG.md`).

Measurements behind it: [`test-inventory-ts1-2026-10-30.md`](../docs/internal/test-inventory-ts1-2026-10-30.md).

## Verification is defined with the design

Before a work package is assigned, Cloud Owner records its verification plan in the owning Issue/design: behavior and oracle, affected layer, existing catalog case/driver, canonical profile/command, environment, gate and expected run count, reused evidence and remaining qualification. Select from the catalog and the G0–G6 table below. A plan can be a few lines for a small fix. Do not run an unchanged case twice or add a new wrapper/runner/fixture to make a plan look complete. Where existing coverage is insufficient, the design specifies the smallest extension and its tracked path before coding. Local Owner executes the plan and records actual differences; unplanned bounded diagnosis is not acceptance, and a real new contract/risk is referred to Cloud Owner for a minimal plan revision before scope expansion. Required gates remain in force. No additional CI or separate test-plan files are required.

For scope selection, reuse [the existing advisory planner](../tools/test/README.md);
it proposes registered CTest identities, not permission to execute every suggested
case. The Cloud Owner reconciles its output with the real product risk and existing
evidence. For external Viewer/performance measurements use the existing
[fixed comparison profile and evidence rules](../tools/perf/viewer-comparability.md)
rather than composing a new script or command for each Issue. Retain the minimal
original run evidence until its consumer has completed analysis; deleting the only
trace while its result is still disputed defeats evidence reuse. Record any
unavoidable evidence invalidation before authorizing a replacement run.

## Focused positive test selection (development only)

The canonical `build.cmd` authority supports positive `--test-filter=REGEX` selection
(`tests.filter` in a profile) alongside existing negative `--test-exclude=REGEX`.
For an already configured matching Qt Kit, for example:

```powershell
.\build.cmd test --config=build/local-qt683.yml --test-filter=hyremote-watermark-policy-test
```

The command still verifies the build tree and Kit, reports the full
`DISCOVERED_TEST_COUNT`, the `SELECTED_TEST_COUNT`, the actual
`EXECUTED_TEST_COUNT`, and the normal test log. A selector matching no cases
(or entirely removed by an exclusion) fails instead of reporting a false PASS.
This is **G0/G1 focused feedback**, not a waiver of an explicitly required
full G2/G6 at a qualified release candidate. Do not use arbitrary `ctest`
invocations to claim a canonical full acceptance.

## Gates

| Gate | Moment | What to run | What is forbidden |
| --- | --- | --- | --- |
| **G0** | while editing | compile the affected target, then run the single affected test binary by hand | any full suite; repeated `build.cmd test` per edit |
| **G1** | one logical slice complete | one affected label at a time, e.g. `ctest --test-dir build -L runtime` or `ctest --test-dir build -L qml`; narrow further with `-R <name-regex>`. CTest's `-L` matches **any** label against one regex, so `"component;runtime;fast"` is not an intersection and selects nothing | treating a labelled run as a whole-suite signoff |
| **G2** | stable pull request ready | fresh exact-HEAD hosted affected L1 `ci-merge-verdict`; local targeted checks for ordinary scoped changes; **one canonical full run only when the changed contract or risk explicitly requires it** | full-suite ritual on every PR; merging on a pending/skipped gate |
| **G3** | after merge | the fast/affected subset only | re-running the full gate on `develop` |
| **G4** | nightly | breadth: wire robustness, example smoke, every adapter family | blocking a pull request |
| **G5** | weekly | stress/fuzz/soak/performance profiles (`hyremote-rfb-wire-robustness-test`, performance SLO runs) | blocking a pull request |
| **G6** | frozen candidate SHA | the exact-SHA full matrix on both Qt lanes plus real-viewer product fit | re-running on a later SHA and presenting it as the same evidence |

## Non-negotiable rules

1. **No full suite while the code is still being edited.** A green run against a half-finished tree is not evidence.
2. **No `build.cmd test` per small edit.** Run the one affected binary; a full run is a G2/G6 decision, not a habit.
3. **No product acceptance before the feature is complete.**
4. **Identical SHA + identical tests + identical environment is not new evidence.** Repeating a PASS adds nothing.
5. **CI polling is not development.** Inspect checks at milestones (push of a ready PR, review fix, candidate freeze);
   spend the interval on code, evidence or another work item.
6. **Zero discovered/executed tests is a failure**, not a pass.
7. **Evidence belongs to the SHA that actually produced it.** A benchmark introduced after a frozen
   user-path acceptance must name its later test head (and merged source SHA) separately; do not
   retroactively attribute that benchmark to the earlier frozen SHA. See the
   [#589 acceptance provenance](../docs/internal/watermark-acceptance-2026-11-02.md).

## Which change needs which run

| Change touches | Minimum before PR ready |
| --- | --- |
| `src/core` | `ctest -L core` plus the runtime identities that consume the changed contract |
| `src/runtime` | `ctest -L runtime` plus `ctest -L contract` for the touched surface |
| `src/integrations/{cpp,qml}` | `cpp` / `qml` labels + the QML/installed consumer when its surface changed |
| `src/integrations/{generic,qpa}` | `generic` / `qpa` labels + the deploy-helper group when packaging changed |
| `cmake/`, `build.cmd`, `build.yml` | `repository` + `release` labels, then one canonical run |
| `docs/` only | `repository` label only (documentation layout, links, catalog) |
| `examples/`, `tools/` | the example/tool smoke identities for the built examples |
| anything touching deployment/packaging | the installed-consumer identities for the affected route |

## When a full run is mandatory

- G2 **only where the actual change risk requires a full local acceptance**: cross-route public contracts, shared Core/Runtime behaviour, private-ABI QPA, security/credential boundaries, canonical build/packaging authority, or another explicitly justified full-profile dependency. Record the trigger and the exact PR SHA. A normal Ready PR still requires a fresh exact-HEAD hosted affected L1 `ci-merge-verdict`, but **not** an automatic local full 79-case run.
- G6 on the frozen candidate SHA, independently of prior PR evidence.
- after a materially new environment/Qt Kit/compiler/runner image when the claim depends on it; select the affected matrix, not unrelated profiles.
- A bare targeted `ctest` diagnostic is **not** canonical acceptance. Use the vetted `build.cmd --test-filter` selector for traceable focused feedback, and an unfiltered `build.cmd test` for any risk-authorized full G2/G6 gate.

## Scheduled breadth

[`.github/workflows/scheduled-breadth.yml`](../.github/workflows/scheduled-breadth.yml) owns both gates now:

| Gate | Schedule | Lane |
| --- | --- | --- |
| G4 | nightly 18:00 UTC | Windows Qt 6.8.3, `cpp,qml,generic,qpa`, full suite on `develop` |
| G5 | weekly Saturday 03:00 UTC | Windows Qt 5.15.2 C++/Widgets full suite on `develop` — the lane PR gating now skips for frontend-only diffs |

Both are `workflow_dispatch`-able (`gate=G4|G5|BOTH`). A scheduled run **never** gates a pull request and never counts as
PR evidence; it is recorded against the `develop` SHA it actually built.

## MERGE_CASES registration and evidence

- The two grouped readiness CTests cover **15 former scripts**. The deploy-helper contract and capability-conditional source-QPA fixture still execute independently. Each included case logs BEGIN/PASS and any fatal error fails the whole group; no script has been deleted.
- One QPA runtime CTest now executes the existing basic/surfaces/recovery smoke cases with their individual executables and plugin environment. The startup-sensitive Quick multi-window CTest remains separate with its resource lock.
- **Actual measured registration:** Windows Qt 6.8.3 **94 → 79**, with **79/79 PASS** at #736's final head `7267cda8`. Qt 5.15.2 historical discovery was 50 before grouping, but **the current same-profile full discovery count is NOT_MEASURED**; the old “37” arithmetic projection is withdrawn. Hosted selected Qt 5 L1 counts do not answer this question. No wall-clock savings have been established from identity reduction alone ([exact-HEAD acceptance](https://github.com/skawu/HyRemote/pull/736#issuecomment-6539634249)).
- CI derives its readiness exclusion from `.github/scripts/resolve-ci-scope.py` using the `hyremote-release-readiness-` family prefix. Both grouped identities still match; the product job's zero-execution rejection remains mandatory.
