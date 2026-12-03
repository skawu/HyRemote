---
name: engineering-task-execution
description: Use for non-trivial HyRemote implementation, debugging, refactoring, review, build/test failures, or compatibility work. Establish the actual user requirement and current repository facts, execute continuously within approved scope, and close the loop with exact validation evidence.
---

# HyRemote engineering task execution

Root `AGENTS.md` is the single CodeBuddy entry and outranks this Skill.

## 1. Establish the task contract

- Read root `AGENTS.md` and `CONTRIBUTING.md`; for unspecified continuation follow the #768 current dispatch and claim the task. Read the target Issue and latest authoritative comments before editing. Apply the existing lean-engineering rule; reuse a suitable mature skill before writing a new one.
- Refresh current `develop`, inspect relevant code/tests/docs, and search for overlapping open Issue/PR ownership. Confirm the task has not been superseded or reclassified.
- 开工读取现行 `docs/internal/naming-conventions.md`，按新增与既有文件分别处理：新增自研源码/头文件/测试源码/技术文档使用小写 `hy` 前缀（固定路径、Qt 模块类型及已发布兼容面按实际约束说明例外）；自有 C++ 类型、函数、成员和宏遵守现行约定，新增实现沿用所在模块 Qt/C++ 风格，不将 #969 未批准的旧类型迁移当作现行规则。新普通 feature/hotfix 分支使用语义化主题，不带 Issue/PR 编号；旧编号分支和受保护 release-preparation 例外不作为新普通分支的先例。
- For non-trivial work, state a compact contract in the working plan/PR: **user outcome, non-goals, affected routes/layers, API/Qt/platform implications, acceptance criteria, risks, and required evidence**. Separate confirmed facts from hypotheses.
- When a task is sufficiently bounded, resolve ordinary implementation details from current code and contracts and proceed. Ask Human only when an unresolved choice changes product scope/semantics, public API, architecture, security promises, release scope, or requires an irreversible action.

## 2. Continue through implementation and validation

- Execute the whole nonblocked path: inspect, reproduce, implement, test, diagnose failures, repair, re-test, review the diff, and record results. Do not stop after planning or a status summary while useful nonblocked work remains.
- Follow the existing root `AGENTS.md` Stop / Continuation Contract. `NOT_RUN`, a red test, a failed experiment, a pending review gate, or an OBSERVE CI run is an evidence/action gap, not by itself a reason to idle.
- If one route is blocked, record the precise blocker and continue with non-overlapping work or an automatable alternative. Preserve the existing useful progress-update rule for long-running local work; report actual phase, evidence, blocker, and next action rather than repeated empty status messages.
- Classify failures using evidence: task regression, pre-existing product defect, build-system defect, or environment/infrastructure. Fix issues within scope; otherwise create or update the appropriate defect follow-up and continue what is not blocked.
- Request Human action only after automatable alternatives are exhausted, and state the exact action/checklist, decision options, consequences, and recommended option.

## 3. Debug before fixing

- When a bug, test failure, or environment discrepancy appears, establish the failure first: read the exact error, reproduce it, identify the affected layer, and separate product, build-system, and environment causes before changing code.
- State one concrete hypothesis and run the smallest experiment that can disprove it. Do not stack unrelated fixes or treat a green test as proof of a root cause it did not exercise.
- After a failed experiment, record what changed in the evidence and update the hypothesis. Do not keep the same explanation after its prediction failed.
- These debugging-discipline concepts are adapted from `obra/superpowers`
  `systematic-debugging` v7.0.1, commit `2ce8aa15d05bd57213e6f746f953aafb7ded7a8b`,
  licensed under MIT. No upstream Skill dependency, installer, or worktree workflow is imported.

## 4. Prevent recurring defects

- Reproduce the reported defect before editing when feasible; preserve a failing case or diagnostic evidence.
- Reuse an existing failing regression or concrete reproduction. Extend an existing test only if the actual changed contract lacks coverage. Then run the smallest relevant test; repeat only when new code/dependencies/failure invalidate its evidence. Required exact-candidate gates remain mandatory.
- If the same class of failure has recurred, inspect prior Issues, review comments, and tests to find why it escaped. Change the narrowest effective test, checker, rule, or Skill. Do not add broad generic wording without an identified failure mode.

## 5. Validate against the actual product claim

- Use the configured incremental build and the existing focused `build.cmd test --test-filter=REGEX` selector (POSIX `sh ./build.cmd test --test-filter=REGEX`) or affected single binary during G0/G1. Reserve unfiltered canonical full runs for risk-authorized G2/G6 under the execution manual; do not create a parallel acceptance command or repeat an unchanged full matrix.
- Preserve the four peer integration routes (C++, QML, Generic, QPA), the single Shared Runtime, public/private Qt API boundaries, and exact per-cell compatibility claims.
- A build/CTest pass does not prove physical/native/viewer/installed-consumer behavior unless the relevant evidence exists. Zero discovered/executed tests is invalid evidence.
- 提交前及 Cloud 独立审查时，直接核对本次新增路径、修改行、Qt/C++ 命名与格式、分支创建时间和主题、中文逻辑 commit/PR 摘要、唯一 `Issue: #N`；检查现有 advisory 报告覆盖不到的内部 `.h`、QML、技术文档与实际兼容例外。发现本次违规就在正常工作单/PR 内修正；已合并历史不重写，不因样式单独触发产品全矩阵，不新增 CI 或门禁。
- Review the exact diff and base/head identity. Report commands actually run, results, discovered/executed test counts, exact SHA where available, platform/Qt cells tested, unverified claims, known risks, and follow-up ownership. Label unavailable evidence `NOT_RUN` or `NOT VERIFIED`, never PASS.
