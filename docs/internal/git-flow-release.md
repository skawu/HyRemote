# HyRemote Git Flow, Testing and Release Policy

This is the canonical repository workflow for developing, testing and releasing HyRemote milestones. It complements `docs/versioning.md`; it does not redefine the frozen four-part version semantics.

Governance mode remains `transitional-explicit` until #14 passes reusable ADS machine acceptance.

## 1. Version and tag rule

HyRemote product versions use:

```text
Major.Minor.Feature.Maintenance
```

Current authorized release trains are progressive, and every one of them is a real public release with a narrower
support contract than GA (#24, #95):

```text
v0.1.0.0   Developer Preview                (early bounded developer integration; historical release)
v0.2.0.0   First User Trial                 (second-machine LAN, truthful default-off access and unencrypted RFB)
v0.3.0.0   Product Preview                  (four peer clean SDK/deploy paths, self-service docs and diagnostics)
v0.4.0.0   Qualify It / Release Candidate Line - qualification only; conditional on #235 until the V0.3 family completes (#333), with v0.4.0.x maintenance releases after activation
v1.0.0.0   Stabilize It / first GA, promoted from one mature V0.4 lineage
```

The retired planning labels `v0.0.1.0`, `v0.0.2.0` and `v0.0.3.0` are not release trains and must not be revived; they
appear in this document only to say so.

A tag is a **release fact**, never a progress marker. Implementation existing on `develop` is not enough to create a tag.

Every taggable release owns matching candidate release notes under `docs/releases/<version>.md`.

During acceptance the notes keep:

```text
Status: **candidate / acceptance pending**
```

Remove that marker only after the complete milestone gate passes and before the release PR leaves Draft.

## 2. Long-lived branches

### `main`

`main` contains accepted release history only.

- no direct feature development;
- no speculative support claim;
- release branches merge only after complete acceptance;
- every milestone tag is annotated and points to the exact accepted current `main` release HEAD.

### `develop`

`develop` is the integration branch.

- feature branches start from `develop`;
- accepted feature PRs merge to `develop`;
- root project version remains development sentinel `0.0.0`;
- `develop` may contain source for later V1 modes before those modes are released;
- contents of `develop` are not automatically product/support claims.

## 3. Short-lived branches

### `feature/<topic>`

New ordinary feature and hotfix branches use a semantic lowercase kebab-case topic (for example `feature/qt-quick-capture`). Put exactly one owning `Issue: #N` line in the PR body. The gate validates a real Issue in this repository, not a PR. Previously created numbered branches remain compatible during transition; do not create new ones. The exact numbered protected release-preparation exception and release/backmerge names are unchanged. If an older release/main base still runs the old policy, retain its required format until the reviewed policy reaches that base.

- create from `develop`;
- link an Issue/WBS item;
- target `develop`;
- stay Draft while mandatory evidence is unavailable;
- include bounded implementation/tests/docs in the same line when practical;
- 分支引用只有在关联 PR 已合并、当前 HEAD 与该已合并 PR 的 HEAD 完全一致，且该分支不是其他开放 PR 的头分支时才允许删除。PR 关闭但未合并不证明提交已进入已接受历史；必须保留分支，等待 Owner 根据独立证据处置。补丁被复制或 cherry-pick 到其他 PR，不会改变原 PR 的合并状态，也不构成删除依据。
- delete the branch ref only when its PR is merged, the current branch HEAD exactly matches that merged PR head, and it is not the head of another open PR. A PR closed without merging does not prove that its commits reached accepted history; retain the branch for explicit Owner disposition. Copying or cherry-picking the same patch to another PR does not change the original PR's merge state or authorize deletion.

历史 Issue/PR/commit 证据是持久审计记录；陈旧分支引用不是。不得仅为让提交祖先关系看起来线性而强制推送历史引用。分支清理必须遵循 `docs/internal/branch-lifecycle.md` 的“已合并 PR 精确 HEAD”规则；关闭但未合并、HEAD 超前或归属不明的引用必须保留，等待 Owner 依据证据处置。

Historical Issue/PR/commit evidence is durable audit history; a stale branch ref is not. Do not force-push historical refs merely to make ancestry look linear. Branch cleanup must follow the exact merged-PR HEAD rule in `docs/internal/branch-lifecycle.md`; closed-unmerged, advanced-head or unattributed refs must be retained for evidence-based Owner disposition.

### `release/vX.Y.Z.W`

Create only for a feature-complete milestone candidate.

- create from the accepted, frozen exact `develop` candidate; if the protected release branch was frozen before a later **Owner-authorized** candidate correction, reconcile only the accepted diff via a separately reviewed, fail-closed PR. For V0.3.0.0, the one-time #466 correction accepts the complete accepted `develop@9e7c266e3b8b5b8470f32be641465777f72a8c89` tree over the previously versioned release base `9d07234731c0817fab0ca62efa76c5ed79cb1069`, and permits only the root version token plus the three release-bootstrap files to differ; the bilingual notes stay pending. The gate checks the exact base SHA, exact surface equality and byte-for-byte candidate equality. It does **not** permit arbitrary post-freeze SDK changes, bypass branch protection or authorize a merge;
- if repository rules protect `release/v*` from direct edits, use an issue-linked `feature/<issue>-release-preparation` PR **targeting that exact release branch**. This is a **protected PR-only** process with three fail-closed stages: first, from a `0.0.0` release-branch base, change only root `project(VERSION ...)` to the exact four-part version while keeping bilingual notes pending; an optional, one-time **Owner-authorized candidate correction** may then replace the versioned tree with the exact accepted develop candidate while the candidate marker remains; later, **only after all mandatory release/user acceptance and owner risk decisions**, use a **separate** `feature/<issue>-release-preparation` PR from the already-versioned base to finalize **only** `docs/releases/vX.Y.Z.W.md`, removing all pending wording and replacing each language's former candidate identity with `- 已验收版本：\`Vx.y.z.w\`` / `- Accepted version: \`Vx.y.z.w\`` (substitute the exact release version). Git Flow rejects stale candidate-version/reference labels even if the initial pending status line has been removed. Git Flow checks current base-version phase, scope, notes state, issue reference and fresh base; unrelated SDK/product code is not admitted. These are not authorizations to merge either PR. Never bypass branch protection, push directly, or perform an unreviewed ref update;
- target `main` as Draft only after the protected release branch contains the exact four-part version, preserving `Status: **candidate / acceptance pending**` while any physical or release acceptance remains open;
- no new product capability is added on the release branch;
- only release blockers, acceptance corrections, security/license/compatibility/release metadata and docs may change;
- run the milestone-specific acceptance matrix;
- remove the candidate release-note marker only after every mandatory gate passes;
- merge to `main`, then create the annotated tag on the exact accepted `main` HEAD;
- reconcile released history through `backmerge/vX.Y.Z.W` and restore `develop` to `0.0.0`.

### `backmerge/vX.Y.Z.W`

- create from the released history after the annotated tag exists;
- target `develop`;
- must contain the tagged release commit;
- restore the development version sentinel `0.0.0` before merging.

### `hotfix/<topic>`

Use only for corrections to an already released `main` version. A hotfix may not smuggle in a new integration mode or platform capability.

## 4. Product-only development default

A normal source configure builds the standard C++ product, not repository development infrastructure.

Default product shape:

- Core: ON, internal static composition;
- `HyRemote::RemoteAccess`: ON, shared product facade;
- Widgets/Quick adapters: ON when the matching Qt modules exist;
- bounded C++ RFB correctness transport: ON;
- tests/examples: OFF (there is no experimental tree to switch on);
- QML API: opt-in;
- Transparent QPA: opt-in and exact-private-ABI qualified.

Maintainers/CI explicitly enable tests/examples. `add_subdirectory()` consumers must not need to know internal Core/adapter/RFB switches to obtain the normal C++ product.

## 5. Version-derived milestone product profiles

`develop` intentionally integrates the full future V1 source while its version is `0.0.0`. Formal milestone releases must not expose later unaccepted modes merely because their source is already present.

The four-part project version is therefore also the release-profile authority; **there is no second public release-profile option**.

The four-part version no longer selects which product modes a release may contain:

| Release version | Meaning for frontends |
| --- | --- |
| any current train | which frontends are enabled, preview, qualified or supported is a release-train scope and compatibility decision - never a version digit |
| `V0.0.x` (retired) | rejected as a planning label; the sequential `V0.0.1.0 = C++`, `V0.0.2.0 = QML`, `V0.0.3.0 = QPA` map is not revived |

The root CMake graph enforces exactly this much and no more: a formal version in the retired `V0.0.x` family is refused,
and every current train - `V0.1`, `V0.2`, `V0.3`, `V0.4` (including `V0.4.0.x` maintenance) and `V1.0` - is accepted
whatever frontends the build enables.

CI follows capability-scoped **PR validation before merge** (latest Owner #573 supersedes #571). Bare feature-branch pushes do not launch Qt CI. Opening/readying a PR selects affected Windows Qt tests and release-governance checks, summarized in a stable `ci-merge-verdict` status required by protected `develop` alongside `p1-p2-disposition`. A newer ready-PR commit invalidates the previous acceptance and re-runs CI; no second Qt matrix runs on `develop` push. `workflow_dispatch` remains the separate exact-SHA FULL_GATE for candidate/release. See [CI policy](ci-purpose-and-trigger-policy-2026-10-22.md). Release readiness still consumes train-specific #95 scope.

This prevents a correct early release profile from being falsely failed by a future-mode workflow, while also preventing an early tag from becoming an accidental support claim for later modes.

## 6. Development/integration gate

Before a feature PR can leave Draft and merge to `develop`:

1. implementation remains inside frozen product/architecture boundaries;
2. required tests actually executed and passed for the claimed scope;
3. unverified/unsupported combinations remain explicit;
4. required examples/docs are current;
5. no correctness blocker is hidden behind future performance/hardware work;
6. dependencies/merge order are valid;
7. review/acceptance requirements are satisfied.

A GitHub Actions job with no runner and no executed steps is infrastructure evidence only. It is neither pass nor code failure.

Local Developer Agent/physical hosts are used only for genuinely local-only evidence such as physical native local-display/local-input coexistence. They are not substitutes for broken hosted CI.

## 7. Current milestone release map

| Train | Release branch | Release notes | Final tag |
| --- | --- | --- | --- |
| `V0.1.0.0` | `release/v0.1.0.0` | `docs/releases/v0.1.0.0.md` | `v0.1.0.0` |
| `V0.2.0.0` | `release/v0.2.0.0` | `docs/releases/v0.2.0.0.md` | `v0.2.0.0` |
| `V0.3.0.0` | `release/v0.3.0.0` | `docs/releases/v0.3.0.0.md` | `v0.3.0.0` |
| `V0.4.0.0` (+ `V0.4.0.x`) | `release/v0.4.0.0` | `docs/releases/v0.4.0.0.md` | `v0.4.0.0` |
| `V1.0.0.0` | `release/v1.0.0.0` | `docs/releases/v1.0.0.0.md` | `v1.0.0.0` |

The retired `#30` / `#31` / `#32` single-frontend milestone authorities are history and are not release trains. Each
current train is authorized by its own readiness scope under #1, #24 and #95; `release/v1.0.0.0` may not be cut until
one mature V0.4 lineage has been accepted **and** all of the following exact-candidate closure gates are accepted:

- #101 — V1 public C++/QML/CMake/API/package freeze;
- #104 — integrated GA automation must actually execute and PASS on the mandatory **Windows x86_64** declared Qt5.15/Qt6.8 reference cells. Linux/ARM64/EGLFS/Wayland checks are optional user-validation and **not** release blockers (#563/#605); unavailable runs must be recorded NOT_RUN_NON_BLOCKING, never PASS;
- #107 — release notes, notices, package manifest and deterministic release-readiness metadata are complete and aligned with the frozen V1 artifact model;
- #109 — required physical native local-display/local-input + remote coexistence evidence has passed for the applicable E1/E2/E3/E4 envelope.

A #74 job that never receives a runner is not #104 acceptance. Local/physical evidence is not a substitute for #104 build/install/deployment automation, and hosted/Xvfb evidence is not a substitute for #109.

Creating a release branch is not acceptance and never authorizes its tag.

## 8. Release acceptance and finalization

For the current first-GA contract, **Windows x86_64** actual Qt5.15/Qt6.8 evidence is mandatory. Linux/ARM64/Wayland/EGLFS must not be added as hidden physical gates; only independently validated cells may be labeled Supported. Follow the [current roadmap](product-version-delivery-roadmap-2026-10-23.md) and merged PR 606.

For V1.0.0.0, at minimum verify:

- all three integration modes;
- Widgets + Quick paths;
- remote view/input and reconnect;
- bounded backpressure/lifecycle/protocol/input behavior;
- safe loopback/input defaults and the current security boundary (SecurityType None unless an authenticated profile provides RFB VNC authentication; no encryption);
- local + remote coexistence where claimed;
- clean installed SDK and source consumer;
- one deployment-helper contract;
- examples/user documentation;
- licenses/notices;
- compatibility/known limitations;
- exact Qt/OS statements;
- release notes;
- #101, #104, #107 and #109 against the same exact release candidate.

The frozen V1 package shape itself is part of acceptance: `hyremote-core` remains static source/internal composition and is not installed/exported as a normal SDK target; `HyRemote::RemoteAccess` is the one shared C++ product target; QML is a thin payload over that runtime; and `qhyremote` is a package-owned QPA platform MODULE rather than an application link target.

A candidate remains unreleased while any mandatory item is blocked, failed or unexecuted.

After all gates pass:

1. freeze release content except finalization metadata;
2. remove the candidate marker from matching release notes;
3. verify root version equals release branch version;
4. rerun affected metadata/policy checks;
5. mark the release PR ready;
6. merge to `main`;
7. verify exact intended release HEAD;
8. create the annotated milestone tag on that exact `main` HEAD;
9. run post-tag audit;
10. backmerge/reconcile to `develop` and restore `0.0.0`.

Do not tag a release-branch commit that was never merged to `main`; do not create lightweight milestone tags; do not move/reuse release tags.

### Public GitHub Release presentation / 正式发行展示

- The public Release title must equal `HyRemote V<Major.Minor.Feature.Maintenance>` exactly (for example `HyRemote V0.3.5.2`). Do not append customer-maintenance, Feature, implementation, qualification or development-stage labels. The version digits, annotated tag name and internal train classifications are not changed.
- Before final release promotion, the Cloud Owner prepares and independently reviews the Chinese and English public copy against the exact accepted engineering scope. The public copy is **not** a dump of candidate/acceptance notes: present user-relevant changes, qualified compatibility, actual delivery, upgrade/rollback, security and known limitations in plain language; keep internal statuses, commit IDs, CI job names, test counts, artifact identities and technical diagnosis in the tagged engineering record or Issues/CI. Link the exact tagged record. Chinese headings must be Chinese and English headings English; both languages must convey the same factual scope. Never imply unmeasured performance gains, new platform support, binary redistribution compliance or stronger security than established.
- After post-tag audit passes, create the GitHub Release with the reviewed public title and copy, the existing annotated tag and only authorized assets. Read back the actual title, body, tag/peeled identity, draft/prerelease state, target and asset list; compare against the approved copy and accepted release. Record the read-back evidence in the owning release Issue. A tag audit alone does not verify public presentation. Correct presentation defects by editing the existing Release metadata only, then read back again; do not move a tag, rewrite tagged files, reissue the version or rerun product tests for metadata-only corrections.
- 本节为既有正式发行验收中的公开展示审查与回读要求，不增加独立测试矩阵、改变任何发行保护或要求 Human 额外审批。内部候选/验收说明继续满足现有机器门禁，已发布历史记录保持不变。


### Release delivery completeness / 产品发布完整性

This is a **documentation and delivery gate within the existing release acceptance**, not a new product task, qualification matrix or permission to publish. The exact accepted release scope and immutable annotated tag remain authoritative. Do not use the development branch, planned version, previous binary package or unexecuted test as evidence of the current release.

Before freezing the release candidate, review the same version's complete user journey in Chinese and English:

| Delivery area | Required real evidence |
| --- | --- |
| Latest version and entry point | Root README (both languages when present) and documentation entry identify the current released version and its delivery type; the next version is explicitly unreleased. Link the official Release and exact-tag user docs. While reviewing a candidate, keep its pending state truthful; finalize the version references as part of the approved release flow, not before acceptance. |
| Version-bound documentation | Release notes plus installation, integration, deployment, compatibility, security, limitations and applicable API/examples describe the actual candidate. List exact supported Qt/toolchain/platform/integration combinations and evidence-backed limits; do not promote roadmap items or historical qualification into new claims. |
| Acquisition and verification | State source-only or binary delivery explicitly; provide actual download/clone instructions for the exact tag, required dependencies/submodules, artifact names, package format, license/notices and the published checksums/signatures, if any. If no uploaded binary or official checksum exists, state that limitation; a source archive generated by GitHub is not an uploaded binary or a signed package. |
| Installation and operation | Provide user-executable acquisition, matching Qt Kit/build, deployment, first-use and safe configuration instructions. Distinguish what has actually been verified from unverified combinations. |
| Upgrade, rollback and removal | Define supported upgrade/remove/rollback steps, backup of source/configuration/deployment data, compatibility and known migration limitations. An unsupported installer or automatic migration/rollback must be stated explicitly, not implied by a generic backup recommendation. |
| Public/private separation | Public Release, notes, package and links must disclose only authorized public SDK content. Commercial-client/Gateway capabilities, private assets and access-controlled documentation remain separate. |

Confirm the exact candidate contains the versioned docs **before the protected release branch freeze/finalization**. Use the existing acceptance and change-control rules for any correction; do not expand the protected release-preparation allowlist. Where a post-release document discrepancy is discovered, keep the tag and release artifacts immutable. Publish an explicit version-bound documentation erratum or correct existing public Release metadata, then reconcile rolling documentation through a reviewed branch. Do not backdate a correction.

After publishing, independently traverse the actual latest Release from the repository landing page as a user: verify published state, title/tag and peeled identity, source or uploaded artifact links, recorded checksum availability and scope, version-bound guide links, license and the support/known-limits disclosure. Read back the Release and the default branch after audited backmerge. Record any remaining gap explicitly as NOT VERIFIED or a documented limitation. Correct metadata-only or rolling-documentation errors independently without repeating product builds, physical tests or release tags. This delivery check complements, and cannot replace, the existing engineering/acceptance gates.

中文执行要求：正式发行是完整产品交付，不是代码与测试状态。发行候选冻结前确认双语发行说明、获取/安装/集成/部署/使用、兼容矩阵、安全及已知限制、许可、资产与校验、升级/回退/卸载的真实性和版本一致性；发布后从仓库首页实际回读 Release、标签、下载入口及文档，联查回合并后的默认分支。未提供的安装器、校验清单、自动迁移或性能资格必须明确不承诺。历史标签及制品保持不变；错误使用版本化勘误、公开发行元数据更正及受审分支修订，不重复执行与文档差额无关的产品测试，也不由此开放任何未授权的发行或商业功能。

Version-bound documentation correction: [HyRemote V0.3.6.0 release documentation erratum / 发行文档补正](../releases/v0.3.6.0-errata.md). This records the source-only acquisition path and historical README discrepancy without changing the published tag or Release metadata.

## 9. Maintenance releases

After V1 GA, a maintenance release such as:

```text
release/v1.0.0.1
v1.0.0.1
```

follows the same discipline. Maintenance may carry fixes/security/packaging/docs/small-scope optimizations, but not a new product capability. Each new maintenance release must add its own release notes and explicit policy authorization.

## 10. Current V1 convergence and branch retention

This policy was introduced after substantial V1 work already existed in historical stacked/task branches.

- preserve Issue/PR/commit/evidence history; do not rewrite it for appearance;
- branch refs are temporary work cursors, not the archive mechanism;
- current repository-accessible V1 work converges through the single #106 feature line, then `develop`;
- closed/superseded historical task branches must not receive new V1 development and should be pruned once they are no longer open-PR heads;
- the intended steady-state visible set is `main`, `develop`, plus currently open PR heads;
- the one-time V1 cleanup is SHA-locked and fail-closed in `.github/scripts/prune-stale-branches.ps1`;
- do not create retroactive tags for milestones that have not passed current acceptance.

See `docs/internal/branch-lifecycle.md` for the retention/deletion procedure. This preserves auditability while preventing stale task refs from masquerading as parallel product lines.
