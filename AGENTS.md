# HyRemote Agent Execution Entry

This file is the repository-visible starting point for ChatGPT, CodeBuddy and local/AI agents working on HyRemote.

## 研发执行与任务接续

以完整用户功能、缺陷修复和可验收工程成果为工作单位。Cloud Owner 负责产品与架构、验收边界、独立审查和版本集成，也直接实施其工具能够可靠完成的工程工作。Local Owner 负责具备本地依赖的完整工程实施、源码归因、修复、必要测试和真实证据。ChatGPT Chat 优先用于适合聊天工具能力的工作；Work 是有限的共享执行资源，按任务承担对应 Owner 职责。Human 只处理重大决策与不可替代的权限或物理操作。

新会话读取本文件、[#768 当前调度](https://github.com/skawu/HyRemote/issues/768)、[#594 版本权威](https://github.com/skawu/HyRemote/issues/594)及所属工作单的最新实际结果；以当前源码、分支和证据恢复自身未完成的有效任务，再领取独立工作。只在新领取、完整交接或实际结果产生时更新原工作单，不重复 ACK、不另建任务状态镜像。检查现有分支/PR 和所有适用领取记录；不得重复另一 Owner 的有效工作或并行写同一分支。原领取者不能继续时，先核实并明确完整交接，禁止仅凭历史 CLAIMED 或 elapsed time 转移所有权。

已授权任务内，由实施 Owner 自主选择最小合法实现、必要的源码诊断和风险比例测试，直接完成修复及证据，不要求 Cloud 逐次批准探针、常规调试或小步纠偏。不得改变已批准的产品行为、架构、支持声明、安全边界、验收标准、强制门禁或其他 Owner 的在办范围。确需改变这些边界时，回到原工作单裁定；不等待与本任务无关的工作。

实际工具能力不足或同一执行路径反复中断时，不重复空转。先保留实际成果、明确未完成事项和下一可执行动作；能安全独立完成的工作继续实施，不能可靠完成的完整切片通过原工作单明确交接给具备能力的 Owner。交接不等于收到或开始；不得假称后台运行、自动唤醒、工具失败或已完成。普通交互研发不依赖专用插件、定时任务、无人值守 Worker 或机器 ACK。会话中断不能保证自行恢复；下次实际启动时从工程事实接续。详见[Owner 协作协议](docs/internal/cloud-local-human-operating-contract.md)。
产品目标与版本以当前路线图、#594、`.github/release/release-trains.json` 和实际证据为准。

## Design and verification contract (mandatory)

Before assigning a nontrivial implementation slice, the Cloud Owner must define its approved behavior, implementation boundary, and executable verification plan together, in the existing owning Issue/design. The plan identifies acceptance criteria, existing registered test identities or tracked drivers, canonical invocation/profile and environment, when to run each (iteration, integration, candidate), expected oracle, reusable evidence and unqualified cells. Specify new tests or scripts only for a demonstrated coverage gap, with their intended tracked path and oracle before implementation. Do not create another test framework or document for each task. Local Owner confirms actual environment and executes the plan; it does not independently expand product design, compose alternative build/test pipelines, copy probes or add acceptance criteria during implementation. Ordinary diagnostic commands may inspect a real failure without becoming a new acceptance path. The implementing Owner may perform bounded source diagnosis, routine implementation correction and risk-selected verification within the approved outcome and existing safety/test contracts without per-step approval. If a discovered risk invalidates the approved product boundary, acceptance oracle, mandatory gate or agreed task scope, record the reason and minimal proposed adjustment in the owning Issue for Cloud Owner disposition before expanding that boundary; continue independent approved work. Do not require Human approval for routine work or waive mandatory security/ABI/CI/release gates. Cloud Owner reviews the plan and resulting diff/evidence, including unnecessary implementation and repeat runs. A missing plan is a Cloud Owner responsibility, not permission to improvise.

## Implementation economy (mandatory for agents)

For implementation and code review, apply `.codebuddy/rules/lean-engineering.md` once per task; local IDE rules and local filesystem operations apply only to the capable local execution environment. For nontrivial engineering use the existing `engineering-task-execution` Skill via actual client discovery; for scripts also use `script-planning`. If discovery fails, read the tracked Skill directly and report `NOT_LOADED`, not an invented invocation. Favor the smallest correct implementation, existing Qt/runtime mechanisms, and reused risk-selected tests. No extra abstraction/test executable/CI workflow without a concrete uncovered product risk; do not invent a Human approval step for routine testing. This does **not** reduce current protected security/ABI/release gates. PRs must explain any new test identity and show actual product evidence, not test counts. This section is an execution constraint, not authorization to change approved V15/V8 architecture.

## Authority order

When sources disagree, use this order:

1. current `develop`, target Issue/latest authoritative comments, exact code and accepted exact-SHA evidence;
2. product authority: **[single current product outcome roadmap](docs/internal/product-version-delivery-roadmap-2026-10-23.md)** / #594 (including latest Owner Qt scope #605), #1, #24 version semantics, #343 pre-GA applicable baseline, active release-scope Issue and #95 release mechanics; exact activated machine scope is `.github/release/release-trains.json`;
3. architecture authority: one Core + one Shared Runtime + `src/integrations/{cpp,qml,generic,qpa}`;
4. execution authority: this file, `CONTRIBUTING.md`, canonical build/test/release/Git-flow documents;
5. historical chats, branches, superseded PR prose and proposal-era documents are context only and never override current repository truth.

Do not infer project status from chat memory alone.

## Before starting work

- Read current `develop` unless the target Issue explicitly owns another accepted base.
- Read the target Issue and its latest authoritative comments.
- Search open Issues/PRs for overlapping ownership before creating parallel work.
- Verify the task has not been superseded or reclassified.
- If Issue prose conflicts with current machine/code/product facts, resolve the governance truth before implementation.
- Keep one focused Issue/PR/root-cause owner; do not duplicate another Agent's active fix.

## Mandatory pre-GA baseline

Windows-qualified #343 capability baseline before V0.4 entry; **Linux/embedded evidence listed below is aspirational/user-validation only**, not a release gate (Owner #563):

- **Qt 5.15 + Qt 6.8** product families only for the FIRST GA. Qt 6.5 + Qt 6.12 strictly after V1 GA (#605);
- **Windows x86_64 / qwindows** as the mandatory actual test/deployment environment;
- Linux x86_64, ARM64/AArch64, qxcb/Wayland/EGLFS as community/user-validation platform paths, with truthful per-cell states;
- Widgets + Qt Quick/QML;
- C++ / QML / Generic / QPA peer integration technologies with truthful per-cell status;
- practical compressed + incremental delivery with Raw fallback;
- maintained-viewer interoperability;
- practical rendering/performance baseline.

A planned or registered V0.3.x version does not weaken any accepted product qualification obligation.

## Evidence-driven optional SDK capabilities

Only extensions that directly belong to the open-source SDK/Runtime contract may be considered. Do not enumerate or describe product scope outside this repository here. Any SDK/Runtime extension requires a concrete user outcome, owning Issue, reviewed design, Product Owner decision, and verifiable evidence; speculative items do not receive roadmap slots.

## Architecture invariants

```text
src/
├── core/
├── runtime/
└── integrations/
    ├── cpp/
    ├── qml/
    ├── generic/
    └── qpa/
```

- One Core and one Shared Runtime.
- C++ / QML / Generic / QPA are peer product integration technologies.
- Widgets / Quick are UI families/adapters, not separate runtimes/frontends.
- Generic uses public Qt and preserves the application's native platform identity.
- QPA owns exact-private-ABI/platform-entry/native-delegate adaptation.
- Runtime may depend on Core; integration frontends may depend on Runtime; Runtime/Core never depend on a frontend.
- No Qt5 tree, embedded Runtime, accelerated Runtime or frontend-to-frontend implementation dependency.
- RFB/VNC is the first transport/backend, not HyRemote's product identity.

## Build and test authority

**Hard boundaries for all local Agents and Owner workflows:**

- **One canonical command:** start in the repository workspace root selected by the project runner, then run `build.cmd test` on Windows (or `sh ./build.cmd test` on POSIX) for the complete suite. Do **not** invent a PowerShell command chain with `--qt-prefix`, `--build-dir`, manual `PATH`, `cd`, `cmake --build`, an external `ctest` acceptance gate, or post-processing pipelines. Build-system options are legitimate API surface, **not** an invitation for an Agent to reconstruct the environment per invocation.
- **Single configuration authority:** `build.yml` (or a repository-authorized named profile) and the canonical Kit resolver determine the Qt/toolchain/build directory, without an Agent guessing absolute installation paths or creating ad-hoc workspace/build directories. Treat the configured workspace root and the configured build tree as hard safety boundaries; an Agent must not substitute its preferred `build-qt683` directory, change a current build root, or use `clean/rebuild` to delete unverified paths. When the needed profile is missing/ambiguous, report the missing build configuration; do not write a speculative local override.
- **Local Agent visibility rule — 60 seconds, NOT a build-system timeout:** while the local Agent is carrying out work, **no more than 60 seconds may pass without a user-observable, useful work-process update**. Report the current operation, actual command/phase status, evidence gathered, and any detected blocker or next action. If a command is silent or taking time, the Agent must actively inspect its process/log when able and report the true state; do not hang silently or use repeated empty "still running" messages as fake progress. **This rule governs the Agent's work reporting, not CMake/CTest:** a valid long-running build/test must not be automatically killed just because its subprocess has produced no output for 60 seconds. No build-level idle-output watchdog or 60-second kill-on-silence feature is requested.
- **Evidence:** trust the canonical build's own process result, `test.log`, discovered/executed CTest counts and CI. Text filters (`Select-String`, `Out-String`, `Select-Object`) are for reading retained logs, not deciding PASS. A direct CTest invocation is permitted only as an explicitly bounded, non-authoritative test-debugging exception after verifying the build identity, never for an all-suite signoff.
- **No redundant shell wrapper:** the canonical build is responsible for process exit codes, environment handling, log retention and workspace protection. Do not append a second PowerShell `if ($LASTEXITCODE ...)` wrapper as the routine development interface. If build status propagation or directory safety is deficient, fix and test the canonical build authority, not a local one-liner. The Agent itself remains responsible for the separate 60-second work-visibility rule.

For an explicitly required **milestone/candidate full verification** (not routine edits or every Ready PR), the canonical command is:

```text
build.cmd test
```

The canonical runner must provide a concise resolved-configuration identity (Qt Kit, compiler, workspace/build root) before execution, preserve the native exit status, and reject ambiguous/unsafe environment. No physical-device or Viewer claim follows from CTest PASS. **Build-system safety work: #678 / PR #679** protects workspace/build-tree deletion. **The 60-second update rule is solely the local Agent's observable work-process discipline**, not a `build.cmd` watchdog requirement; do not create a parallel toolchain or introduce silent-output termination based on this rule.

Canonical repository path:

```text
build.cmd + build.yml
  -> CMake configure/build/test/install
  -> product install root
```

Do not create a parallel acceptance build path. `compile.cmd`, if present, is compatibility-only.

CI uses **PR-triggered, protected pre-merge product validation** (latest Owner #573 supersedes #571):

```text
L0 ordinary feature-branch commit -> no hosted Qt CI
L1 ready PR -> actual affected Windows Qt compile/CTest/install + Git Flow/review checks; all required statuses PASS before merge
L2 explicit frozen-candidate workflow_dispatch -> exact-SHA FULL_GATE, CANDIDATE
```

Rules:

- During unfinished development, compile and use focused positive/negative tests at meaningful checkpoints; never run the full suite per edit, slice, draft or docs-only change. Use the canonical full build/test/install path only for the risk-authorized G2 or frozen-candidate G6 decision. See [test execution manual](tests/EXECUTION_MANUAL.md).
- A bare feature-branch push does **not** invoke hosted Qt CI. Opening/readying a PR does; subsequent updates to a ready PR **must revalidate the newest head**. Do **not** merge on a failed, skipped, cancelled or pending `ci-merge-verdict`; `develop` ruleset must require it and `p1-p2-disposition`. No repeat Qt build after merging. See [CI policy](docs/internal/ci-purpose-and-trigger-policy-2026-10-22.md).
- The PR `MERGE` decision is binding only after Windows selected tests and review gates PASS; `OBSERVE` and specialized diagnostic runs never authorize a merge.
- Zero discovered/executed tests are invalid evidence.
- Exact-head evidence/artifacts must support the claim being made.
- Installed/deployed consumer evidence must not rely on source/build-tree/Qt-SDK PATH repair.
- Hosted/headless evidence does not replace real physical/native/viewer evidence when the claim depends on those facts.
- Review Gate occurs before merge.

Candidate flow:

```text
local canonical checks
 -> user-path preflight
 -> freeze exact SHA
 -> admitted FULL_GATE
 -> physical/user handoff only where required
 -> Review Gate
 -> merge/release action
```

Changing the candidate SHA invalidates affected exact-candidate evidence.

## Physical validation model

When a real viewer/device/environment is required, use **Agent-primary / Human-assisted** validation:

- Agent owns orchestration, machine observation, evidence capture and PASS/FAIL/BLOCKED classification.
- Human performs only physical actions and visual observations that automation cannot supply.
- Do not turn Human into the test runner or evidence organizer.
- Do not rerun already-proved cells merely to relabel an unrelated harness result.

## Git and parallel-agent discipline

- Work from a fresh accepted base.
- Use focused temporary branches and PRs; delete stale/superseded heads after closure.
- Do not force-push/rewrite accepted shared history unless repository authority explicitly requires it.
- Do not merge a stale-head PR whose accepted evidence no longer matches the base/head that will merge.
- Salvage useful work narrowly from superseded branches; do not merge stale branches wholesale.

## Shared engineering conventions

Owner responsibilities follow the role section above. Reuse mature, suitable Skills before adapting or creating one; verify actual availability, license and safety. New project-owned source files and technical documents use a hy prefix, except established fixed filenames and compatibility-required paths. Use Chinese logical commits. New ordinary feature/hotfix branches use semantic lowercase kebab-case topics without Issue/PR numbers; put exactly one `Issue: #N` in the PR body. Existing numbered branches remain compatible; protected release-preparation and older protected base policies keep their required format until migrated. Preserve existing protection and avoid bulk renaming. Use the always-applied lean-engineering rule for minimum implementation, affected-test reuse and short actual efficiency review; customer maintenance is prioritized and receives its own incremental Maintenance version under the existing release authority.

## Scope discipline

Prefer the smallest architecture-compatible solution. A bug in one Qt control must not create control-specific product semantics. A platform or performance opportunity must not create a second Runtime. Optional future capabilities must not leak into current release acceptance.

If a change would alter product scope, GA support claims, the one-Runtime architecture, major frontend hierarchy, permissions/system-daemon behavior or desktop-wide/native input semantics, stop at the Product Owner decision boundary instead of silently expanding scope.

## 中文优先与 Git 元数据规范

- 面向 Human、用户和贡献者的 README、Issue/PR 标题与正文、模板、贡献说明和新建技术文档默认中文优先；确有国际协作需要时提供同步英文镜像。
- Git 提交主题使用 `<type>: <中文摘要>`，提交正文优先中文；例如 `feat: 增加 Qt Quick 目标适配`、`fix: 修复断连后的旧帧残留`、`docs: 更新中文接入说明`。合并标题也使用中文。
- 分支名是 Git/CI 机器标识，按 Git Flow 使用 ASCII 小写 kebab-case：`feature/<topic>`、`hotfix/<topic>`、`release/vX.Y.Z.W`、`backmerge/vX.Y.Z.W`；不得使用中文、空格或随意增加分支族。语义分支的唯一主责 Issue 按门禁写入 PR 正文的 `Issue: #N` 行。
- API、C++/QML/CMake 标识符、命令、路径、协议字段、CI 状态值和门禁解析 token 保留正式英文拼写；中文优先不意味着重命名机器接口。
- 仅适用于新建和实质修改内容；不批量改写历史 Issue/PR、源码注释、已发布发行说明或受门禁保护的历史 token。
