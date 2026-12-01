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
