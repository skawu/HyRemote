---
name: engineering-task-execution
description: Use for non-trivial HyRemote implementation, debugging, refactoring, review, build/test failures, or compatibility work. Establish the actual user requirement and current repository facts, execute continuously within approved scope, and close the loop with exact validation evidence.
---

# HyRemote engineering task execution

Root `AGENTS.md` defines the role and authority. Use this method only for the relevant task; local checkout/build/IDE steps apply to the executor with that environment, not Cloud chat.

## 1. Establish the task contract

- Read root `AGENTS.md` and applicable `CONTRIBUTING.md` once per new task; for unspecified continuation follow #768 and resume your own unfinished task before claiming a new one. Read the target Issue and latest authoritative comments before editing. Apply the existing lean-engineering rule; reuse a suitable mature skill before writing a new one.
- Refresh current `develop`, inspect relevant code/tests/docs, and search for overlapping open Issue/PR ownership. Confirm the task has not been superseded or reclassified.
- 开工读取现行 `docs/internal/naming-conventions.md`，按新增与既有文件分别处理：新增自研源码/头文件/测试源码/技术文档使用小写 `hy` 前缀（固定路径、Qt 模块类型及已发布兼容面按实际约束说明例外）；自有 C++ 类型、函数、成员和宏遵守现行约定，新增实现沿用所在模块 Qt/C++ 风格，不将 #969 未批准的旧类型迁移当作现行规则。新普通 feature/hotfix 分支使用语义化主题，不带 Issue/PR 编号；旧编号分支和受保护 release-preparation 例外不作为新普通分支的先例。
- For non-trivial work, state a compact contract in the working plan/PR: **user outcome, non-goals, affected routes/layers, API/Qt/platform implications, acceptance criteria, risks, and required evidence**. Separate confirmed facts from hypotheses.
- 开工从已批准的产品/WBS 验收合同反向确定完整成果，逐项对应已满足的源码及实际证据、剩余实施、真实资格和正式交付；在原任务内维护差额而非另造清单。局部 PR、实验、单项性能提升或 CI PASS 只结算其覆盖的条款，不得缩小原目标或替代产品化。每个切片结束立即按原合同实施下一未满足项；无法证明的适用能力保持未完成，禁止用回退或环境不足伪装完成，亦不扩大到未授权后端。
- 技术方案及测试设计必须在实施前明确被测能力的实际环境前提，并指定可复用的确认手段与判定标准；涉及图形、硬件、网络或平台特性的任务，按实际需要确认 OS/CPU、Qt Kit/ABI、实际渲染后端与 render loop、驱动/设备及上下文能力、硬件或软件实现、真实运行路径，而非仅依据环境变量、构建开关或平台默认值。Cloud 负责设计阶段核实技术与环境适用性，执行者在首次验证前确认实际环境；不满足或未证实的条件分别记录，不执行无资格的性能/功能验证，不凭失败推断产品缺陷或环境缺陷，不通过跳过必要检查获得 PASS。复用既有诊断和验证入口，缺少条件时继续独立已授权任务；不新增通用门禁或重复测试。
- When a task is sufficiently bounded, resolve ordinary implementation details from current code and contracts and proceed. Ask Human only when an unresolved choice changes product scope/semantics, public API, architecture, security promises, release scope, or requires an irreversible action.

## 2. Continue through implementation and validation

- Execute the whole nonblocked path: inspect, reproduce, implement, test, diagnose failures, repair, re-test, review the diff, and record results. Do not stop after planning or a status summary while useful nonblocked work remains.
- Follow the existing root `AGENTS.md` Stop / Continuation Contract. `NOT_RUN`, a red test, a failed experiment, a pending review gate, or an OBSERVE CI run is an evidence/action gap, not by itself a reason to idle.
- If one route is blocked, record the precise blocker and continue with non-overlapping work or an automatable alternative. Preserve the existing useful progress-update rule for long-running local work; report actual phase, evidence, blocker, and next action rather than repeated empty status messages.
- Classify failures using evidence: task regression, pre-existing product defect, build-system defect, or environment/infrastructure. Fix issues within scope; otherwise create or update the appropriate defect follow-up and continue what is not blocked.
- Request Human action only after automatable alternatives are exhausted, and state the exact action/checklist, decision options, consequences, and recommended option.

## 3. Debug before fixing

- When a bug, test failure, or environment discrepancy appears, establish the failure first: read the exact error, reproduce it, identify the affected layer, and separate product, build-system, and environment causes before changing code.
- 影响架构、协议、Qt/平台机制、API 行为、设计变更、根因或阻塞判断的技术事实，必须先核对对应版本的一手规范/API 文档/实现源码（具体章节、符号及适用条件），再与实际本仓及依赖/两端调用链对照，用最小独立反例、标准字节向量或可复核调用推导证伪。已有实现、测试夹具、模型记忆及其他 Agent 判断均不是规范依据。Cloud 在冻结合同前核实关键前提，Local 实施前复核；事实不明标记假设，不据此改协议、重构、扩大测试或制造 Human 裁决。发现错误先撤销错误结论和相应未验收设计，复用仍有效成果，立即继续正确路线。普通确定性代码不要求另写研究报告。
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
- 完整成果收口时，Cloud 对照原产品验收条款与实际默认/安装路径独立复核：实际用户可用、必要功能与兼容正确、适用性能/资源和真实端到端证据、正式晋升/交付边界；只按原合同和受影响风险验收，不增加门禁、测试矩阵或文档。剩余未实施/未证实条款留在原任务及任务池，明确下一可执行动作，不能关闭总目标后另开零散优化任务。
- 提交前及 Cloud 独立审查时，直接核对本次新增路径、修改行、Qt/C++ 命名与格式、分支创建时间和主题、中文逻辑 commit/PR 摘要、唯一 `Issue: #N`；检查现有 advisory 报告覆盖不到的内部 `.h`、QML、技术文档与实际兼容例外。发现本次违规就在正常工作单/PR 内修正；已合并历史不重写，不因样式单独触发产品全矩阵，不新增 CI 或门禁。
- Review the exact diff and base/head identity. Report commands actually run, results, discovered/executed test counts, exact SHA where available, platform/Qt cells tested, unverified claims, known risks, and follow-up ownership. Label unavailable evidence `NOT_RUN` or `NOT VERIFIED`, never PASS.
