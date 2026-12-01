# 分支生命周期与保留策略

HyRemote 将 Git 分支视为**临时工作游标**，而不是永久归档对象。持久历史应保存在 Issue、Pull Request、提交、发行标签和验收证据中。

本策略补充 \`docs/internal/git-flow-release.md\`，不改变其中定义的发行分支拓扑。

## 保留分支

仓库正常稳定状态仅保留：

- \`main\`：已接受的发行历史；
- \`develop\`：当前集成历史；
- 每个真实处于开放状态的 Pull Request 对应的头分支。

发行或热修复生命周期进行期间，相应的 \`release/v*\`、\`backmerge/v*\` 或 \`hotfix/*\` 分支仅在该工作流仍处于活动状态时存在。

### 受保护的历史发行分支例外

仓库规则集 \`protect main and release branches\` 会保护 \`main\`，以及已发行的 \`release/v0.1.0.0\`、\`release/v0.2.0.0\`、\`release/v0.2.0.1\` 和 \`release/v0.3.0.0\`，防止这些引用被删除或非快进更新。这些引用作为历史发行线保留，用于审计和可能的维护；它们不是活动的功能开发分支。

因此，\`branch-hygiene.yml\` 将 \`release/*\` 排除在自动删除之外。新发行分支仍遵循正常生命周期。不得仅为保存旧工作而新增历史 \`release/*\` 引用；标签、\`main\` 和 PR 历史才是持久记录。

## 仓库设置与定时治理

GitHub 仓库设置 **Automatically delete head branches**（\`delete_branch_on_merge\`）已经启用。它会处理已合并的 Pull Request，但未合并即关闭的 PR 仍可能留下头分支引用。

\`.github/workflows/branch-hygiene.yml\` 每周运行，并支持按需执行相同的删除规则。定时任务是治理门禁：它报告所有不属于保留集合的分支引用，只要仍有此类引用就会失败，避免陈旧引用在无人审查时持续显示绿色。手动触发默认为 dry-run。工作流执行以下规则：

- 永不删除 \`main\`、\`develop\`、\`release/*\`、旧式受保护 \`Release_*\`、\`backmerge/*\` 或 \`hotfix/*\`；
- 在将定时检查视为完整之前，对全部分支列表进行分页；
- 保留任何仍是开放 PR 头分支的引用；
- 没有开放 PR 的 \`release/*\`、旧式 \`Release_*\`、\`backmerge/*\` 或 \`hotfix/*\` 被视为生命周期之外的引用，必须由 Owner 处置，但仍禁止自动删除；上文列出的四条历史 \`release/*\` 引用继续保留；
- 无法证明分支属于某个已合并 PR 时必须 fail-closed；仅关闭但未合并的 PR 不能证明其提交已经集成；
- 只有当分支当前 HEAD 与某个已合并 PR 的 HEAD 完全一致时，才可能成为删除候选；PR 合并后新增的提交必须保留，HEAD 身份是删除门槛，而不是删除理由；
- 执行 \`DELETE\` 前立即重新读取分支 HEAD；读取失败或返回不同提交时必须保留该分支。REST 读取与 \`DELETE\` 并非原子比较交换操作，因此必须承认仍存在残余竞态窗口，不得声称已彻底消除；
- 只有手动运行明确传入 \`execute=true\` 时才允许删除；
- 只要仍有任何分支引用处于文档规定的稳定保留集合之外，定时任务就必须失败，包括生命周期之外的引用，以及因没有 PR 关联、存在关闭但未合并的 PR、或 HEAD 超前于最后一次已合并 PR 而被 fail-closed 保留的引用；定时任务本身不删除任何引用。

定时工作流是仓库自动删除设置的补充，而不是替代。定时任务失败时应触发人工 dry-run 审查：只有当前 HEAD 与已合并 PR 的 HEAD 完全一致的引用，才可能通过明确的 \`execute=true\` 手动运行删除。没有 PR、关闭但未合并、生命周期之外或 HEAD 超前的引用都需要单独的 Owner 处置，工作流永远不会自动删除它们。

## 删除规则

短期分支只有同时满足以下条件，才允许自动删除：其 Pull Request 已合并、该分支不是其他开放 PR 的头分支，并且当前 HEAD 与已合并 PR 的 HEAD 完全一致。

Pull Request 关闭但未合并，不代表其中的提交已经集成。此类分支必须保留并等待 Owner 明确处置；只有取得独立证据，证明其中每个唯一提交都已在其他位置得到保存或被有意放弃，才可另行决定删除。自动工作流绝不把关闭但未合并的 PR 视为安全删除候选。

如果同一补丁被复制或 cherry-pick 到另一个分支或 PR，也不会改变原 PR 的 \`merged_at\` 状态。原分支仍属于未治理引用，直到其自身精确 HEAD 对应的 PR 被合并，或 Owner 记录了独立处置决定；另一个 PR 中存在相同补丁，不构成自动删除信号。

删除分支引用**不会**改写关联的 Issue/PR 讨论或已接受的仓库历史。不得把保留陈旧引用当作审计记录的替代品。

自动规则只在分支当前引用与该分支某个已合并 Pull Request 的 HEAD 完全一致时，才将其列为候选。HEAD 更新意味着 PR 合并后又产生了新提交，可能包含尚未合并的工作；此类分支必须保留并单独审查。删除前会再次执行该检查，任何读取失败或 HEAD 变化都会导致保留分支。

不得仅因为提交 ID 与后续 squash 或重新实现的提交不同，就删除或强制移动分支。HEAD 完全一致是自动清理的安全门槛，不是授权删除的理由；不一致就必须保留并检查。

## 历史 V1 清理

2026-09-20 的一次性清理移除了 PR 已合并或关闭的陈旧任务引用。\`.github/scripts/prune-stale-branches.ps1\` 记录了该次有界清理的历史和 SHA 锁定安全模型。它不是日常周期性分支治理机制；现在由 \`delete_branch_on_merge\` 与 \`branch-hygiene.yml\` 共同负责持续预防。

如因审计需要运行历史脚本，先使用 dry-run；不得仅为让陈旧清单再次执行而削弱其安全检查。

## 新分支规范

仅使用 \`docs/internal/git-flow-release.md\` 定义的分支族：

\`\`\`text
feature/<topic>
release/vX.Y.Z.W
backmerge/vX.Y.Z.W
hotfix/<topic>
\`\`\`

普通新主题使用具有明确语义的小写 kebab-case；PR 正文必须且只能包含一行 \`Issue: #N\`。现有编号分支和精确命名的受保护发行准备分支继续兼容；不得重写历史或批量重命名。

可以为有明确边界的工作创建临时实验分支，但 PR 关闭且未合并本身并不授权删除。分支引用仍须遵循“已合并 PR 的精确 HEAD”规则，否则必须由 Owner 单独处置。

不得将 \`core/*\`、\`runtime/*\`、\`qpa/*\`、\`qml/*\` 等架构层名称创建为长期并行产品线。产品架构由仓库模块表达，工作顺序由 Issue/PR 表达。

---

# English mirror

# Branch Lifecycle and Retention

HyRemote treats Git branches as **temporary work cursors**, not permanent archive objects. Durable history lives in Issues, Pull Requests, commits, release tags and acceptance evidence.

This policy complements `docs/internal/git-flow-release.md` and does not change the release topology defined there.

## Retained branches

The normal steady-state repository keeps only:

- `main` — accepted release history;
- `develop` — current integration history;
- the head branch of each genuinely open Pull Request.

During a release or hotfix lifecycle, the corresponding `release/v*`, `backmerge/v*` or `hotfix/*` branch exists only while that workflow is active.

### Protected release history exception

The repository ruleset `protect main and release branches` keeps `main` and the released `release/v0.1.0.0`, `release/v0.2.0.0`, `release/v0.2.0.1` and `release/v0.3.0.0` refs protected from deletion and non-fast-forward updates. These refs are retained as historical release lines for audit and possible maintenance; they are not active feature-development lines.

`branch-hygiene.yml` therefore excludes `release/*` from automatic deletion. New release branches still follow the normal lifecycle above. Do not add new historical `release/*` refs merely to preserve old work; tags, `main` and PR history remain the durable record.

## Repository setting and scheduled enforcement

GitHub's repository setting **Automatically delete head branches** (`delete_branch_on_merge`) is enabled. It handles merged pull requests, but a PR closed without merging can still leave its head ref behind.

`.github/workflows/branch-hygiene.yml` applies the same deletion rule weekly and on demand. The scheduled lane is a gate: it reports every branch ref outside the retained set and fails while any remain, so stale refs cannot stay green. Manual dispatch is dry-run by default. The workflow:

- never deletes `main`, `develop`, `release/*`, the legacy protected `Release_*` family, `backmerge/*` or `hotfix/*`;
- paginates the full branch listing before treating the scheduled gate as complete;
- keeps any branch that is the head of an open PR;
- treats a `release/*`, legacy `Release_*`, `backmerge/*` or `hotfix/*` ref without an open PR as an out-of-lifecycle ref for owner disposition, while still protecting it from automated deletion; the four historical `release/*` refs listed above remain retained;
- fails closed when it cannot prove a branch belongs to a merged PR; a closed-but-unmerged PR is not evidence that its commits were integrated;
- keeps a branch whose current head is not exactly the head of one of its merged pull requests
  (a commit added after the PR merged is preserved; the head identity is a deletion gate,
  not a reason to delete);
- re-reads the branch head immediately before `DELETE` and keeps the branch if that read fails
  or returns a different commit; REST read + `DELETE` is not an atomic compare-and-swap, so a
  residual race window is acknowledged rather than claimed closed;
- deletes only when `execute=true` is explicitly requested for manual runs;
- fails the scheduled run when any branch ref is outside the documented retained set, including out-of-lifecycle refs and refs kept by the fail-closed rules (no PR association, a closed-but-unmerged PR, or a head newer than its last merged PR), without deleting anything.

The scheduled workflow complements, rather than replaces, the repository setting. A failed scheduled run is the review signal for a manual dry-run: only refs whose current head exactly matches a merged PR can be removed with an explicit `execute=true` run. No-PR, closed-but-unmerged, out-of-lifecycle and advanced-head refs require separate owner disposition and are never deleted by this workflow.

## Deletion rule

A short-lived branch may be automatically deleted only after its Pull Request is merged, it is not the head of another open PR, and its current head exactly equals the merged PR head.

A Pull Request closed without merging is not proof that its commits were integrated. Keep that branch ref for explicit owner disposition; deletion requires separate evidence that every unique commit is preserved elsewhere or intentionally abandoned. The automated workflow never treats a closed-but-unmerged PR as a safe deletion candidate.

If the same patch is copied or cherry-picked to another branch or PR, that does not change the original PR's `merged_at` state. The original ref remains unmanaged until its own exact head is merged or an owner records a separate disposition; matching a commit on a different open PR is not an automatic deletion signal.

Deleting the branch ref does **not** rewrite the associated Issue/PR discussion or accepted repository history. Do not preserve stale refs merely as a substitute for audit records.

The automated rule only treats a ref as a candidate when its current head equals the head of a merged pull request recorded for that branch. A newer head means the branch advanced after the PR merged and may contain unmerged work; that ref is kept and must be reviewed separately. This check is repeated immediately before deletion, and any read failure or head change keeps the branch.

Never delete or force-move a branch only because its commit IDs differ from a later squash/reimplementation line. Head equality is a safety gate for automated cleanup, not a licence to delete: a difference means keep and inspect.

## Historical V1 cleanup

The one-time 2026-09-20 cleanup removed stale task refs whose PRs were already merged/closed. `.github/scripts/prune-stale-branches.ps1` records that bounded cleanup history and SHA-locked safety model. It is not the normal recurring branch lifecycle mechanism; `delete_branch_on_merge` plus `branch-hygiene.yml` now owns recurrence prevention.

If the historical script is run for audit purposes, use dry-run first and do not alter its safety checks merely to make a stale manifest execute again.

## New branch discipline

Use only the branch families defined by `docs/internal/git-flow-release.md`:

```text
feature/<topic>
release/vX.Y.Z.W
backmerge/vX.Y.Z.W
hotfix/<topic>
```

New ordinary topics are semantic lowercase kebab-case; use exactly one `Issue: #N` line in the PR body. Existing numbered branches and exact protected release-preparation branches remain supported; no history rewrite or bulk renaming.

Temporary experiment branches may be used for bounded work, but a closed unmerged PR does not by itself authorize deletion. The branch ref follows the merged-PR exact-head rule or requires explicit owner disposition.

Do not create long-lived branches named after architectural layers (`core/*`, `runtime/*`, `qpa/*`, `qml/*`, etc.) as permanent parallel product lines. Product architecture is represented by repository modules; work sequencing is represented by Issues/PRs.
