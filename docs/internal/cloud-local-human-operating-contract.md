# HyRemote Cloud Owner ↔ Local Owner ↔ Human operational contract

Status: **normative for agent handoff and human-intervention boundaries**.
Authority: ZenTao HyRemote product #6 / project #11 for routine development management; #768 historical delivery integration and #95 release governance, `AGENTS.md`, the reviewed
[Local Owner worker](../../tools/local-owner/README.md), machine release trains and each task's
exact target SHA. This document is **not** a new product release or permission grant.
It supersedes conversational "please ask for the next task" practices and old version-specific
Owner instructions **only as an operational role/handoff protocol**. It does not override
product authority, branch protection, source evidence or official security constraints.

## 1. Operating rule — Agent primary, Human on exception only

**Human retains formal requirement review, material product/security decisions and release approval; Human is not the routine task dispatcher, build runner, status poller, evidence archivist or message courier between Agents.**

- **Cloud Owner is accountable** for product outcome, ZenTao requirements, version/iteration/task planning and actual status,
  cloud-primary code changes, independent review, scope/risk disposition, release eligibility and
  communicating the *verified* overall state. For unattended work it must create machine-readable task orders and verify ACK/result/evidence. For Human-started interactive continuation it verifies the assigned, eligible ZenTao task and actual Start/status. Publishing a comment alone is not confirmed delivery.
- **Local Owner is accountable** only for explicitly assigned, necessary local collaboration on the configured Windows machine and qualified
  Kit, local agent/worker provisioning within authorized privileges, exact-SHA builds,
  local G6, installed examples, physical Viewer coordination, data minimization and
  truthful machine-specific test evidence. It uses its own authorized project identity to start an eligible assigned task in ZenTao. Lack of access is a real blocker, not an assumed receipt. Machine orders remain a separate fixed execution path.
- **Human is the formal requirement and release approval authority**, and an exception handler for other explicit product/security/permission decisions that cannot be made by the Agents or physical device/Viewer interaction that cannot be automated. Human may give one-time consent to install/authorize the worker,
  but does **not** repeat consent for every normal, already approved task.

Neither ChatGPT conversation runs continuously after the conversation stops. A local
worker / connected automation must actually be **installed and running** for unattended
delivery; cloud monitoring requires a running Cloud agent, configured automation or
connected service. Do not claim background observation, instant delivery, self-start
or scheduled follow-up merely because a GitHub Issue was updated.

## 2. RACI (A = answerable/approval, R = performs, C = consult, I = notified only if necessary)

| Activity | Cloud Owner | Local Owner | Human |
| --- | --- | --- | --- |
| Plan versions, qualify feature scope and prepare formal requirement/approval input | **A/R** within established implementation mandate | C | — |
| Formal requirement review and exceptional scope/security/support decisions | R for evidence/proposal | C | **A/R** for approval |
| Check ZenTao assignment, search technical Issues/PRs, design, independent review and integration | **A/R** | C | — |
| Implement authorized engineering changes | A; R for its own authorized slices within actual capability | **R** for assigned local slices | — |
| Create, review, register typed work order and choose exact SHA / Kit / gates | **A/R** | C for real machine capability | — |
| Automatically discover and ACK an approved order | A for delivery contract | **R**, only if a worker is running | — |
| GitHub-hosted exact-SHA L2 dispatch | **A**, R whenever tool permissions allow | R only through approved allowlisted worker when cloud cannot dispatch | — |
| Windows local G6, installed Generic/QPA test, device logs | A for evidence acceptance | **R** | — |
| Real physical Viewer/image judgment where machine automation cannot establish fact | A for user outcome | **R** for setup/capture/evidence | R *only* for unavoidable visual/physical action |
| Classify FAIL vs BLOCKED, fix source, decide new candidate and retest scope | **A/R** | R for local reproduction and bounded rerun | — |
| Formal release permission | R for exact qualification evidence | C | **A/R** for approval |
| Protected release→main, annotated tag, Release and backmerge after formal permission | **A/R** within authorized scope | I | R only for administrator action unavailable to agent |
| Recovery of stopped worker, missing Kit, stale ledger, failed GitHub login | A for task/risk and escalation | **R** for diagnosis and permitted local repair | R only if OS/credential boundary demonstrably requires user |
| Ongoing communication/status and next task | **A/R**, when actually running or scheduled | **R** through real ACK/status | Not a status dispatcher |

The Local Owner cannot change the product roadmap, release authorization or public
support/crypto claims. Cloud Owner cannot assert local physical evidence from hosted CI.
Human should never become the fallback worker merely because an Agent stopped asking.

### Rolling improvement through actual product work

The Cloud Owner owns the test contract and reusable measurement method as well
as root-cause disposition, using the existing execution manual and catalog.
Do not consume the qualified local machine to design or repeatedly repair
measurement tooling that Cloud can implement and verify independently. Local
confirms the real environment, implements approved product changes and runs the
necessary machine-dependent checks. Keep the original evidence until its
consumer accepts the result; if a failure invalidates the plan, Cloud revises
only the affected scope before another expensive run. Both Owners continue
independent ready work and claim the next eligible task after each actual
completion, without Human relaying routine instructions.

On each real task result, review avoidable handoff, test, rework and idle cost
using ZenTao actual task status and existing technical Issue/PR evidence (time only if actually measured).
Apply the smallest useful correction to the existing method, driver or task
boundary, and verify its effect on the next real applicable task. No extra
report, recurring timer, new worker capability or governance workstream is
required. A recorded task or revised rule is not proof of delivery or
improvement; actual receipt, implementation and accepted evidence are.
After starting the assigned task, re-read ZenTao task status and the actual branch/PR ownership before writing code. Do not use historical Issue claims as task ownership. A task record is not atomic Git mutual exclusion;
stop overlapping writes on discovery, reconcile actual results without
repeating tests, and use the expected branch head for integration updates.

## 3. Approved handoff routes

### Human-started interactive Agent

A Human message “继续工作” starts the addressed interactive Agent, not the unattended worker. Both Agents use the authorized ZenTao HyRemote product #6 / project #11 as the sole routine development management entry. Resume one's own valid unfinished task first; otherwise select an eligible assigned task under a reviewed requirement and iteration. Execute Start and verify the task is in progress before implementation; record actual effort, remaining estimate, progress and exact technical evidence. Pause a blocked task with its recovery condition; complete after acceptance criteria are met and close only after responsible confirmation. Do not fabricate time or statuses. #768 is historical coordination and #594 retains technical decision history; neither is a parallel scheduling queue. Check the actual technical Issue/PR and branch/SHA, preserve `Issue: #N` and every existing product/security/release gate. If ZenTao/access is unavailable, report that blocker without claiming from historical GitHub comments. An interactive task does not grant a machine worker ACK or unattended execution.

### Unattended machine worker (unchanged)

```text
Cloud Owner: selects scope/Issue/immutable candidate SHA and gates
  -> reviewed machine-order PR to develop/.github/local-owner/orders/
  -> Cloud verifies merged order, queue and expiry; status=RECORDED
  -> installed Windows worker polls the reviewed inbox (only after opt-in)
  -> validates schema, allowlisted action, SHA/ref, expiry, local Kit/workspace
  -> posts actual RECEIVED ACK to owning Issue
  -> STARTED, executes only a fixed, authorized task implementation
  -> posts DISPATCHED | MACHINE_PASS | FAIL | BLOCKED | PHYSICAL_REQUIRED
  -> Cloud verifies run IDs, evidence provenance and outcome
  -> next order/repair/retest/release decision automatically enters the queue
```

A GitHub Issue comment, PR body, `@mention`, or verbal "task assigned" is
**not** an executable order and never wakes a separate Local Owner Agent. A
`workflow_dispatch` event runs GitHub Actions, not the local Windows Worker.
Do not copy text from Issue comments into a shell as an unattended order.

**Delivery/accountability states**:

| State | Proof required | What Cloud may truthfully claim |
| --- | --- | --- |
| `RECORDED_UNDELIVERED` | Reviewed order exists, but no machine ACK | Written/queued only |
| `RECEIVED` | Real worker ACK, matching task ID and SHA in #95 | Delivered, not executed |
| `STARTED` | Actual worker STARTED ACK | Started, not PASS |
| `DISPATCHED` | GitHub workflow submitted or reused, run ID when available | Triggered, not L2 PASS |
| `MACHINE_PASS` | Executed canonical local checks with nonzero counts, exact Kit/SHA, logs | Machine result only |
| `FAIL` | Actual test/product contradiction | Repair / issue triage required |
| `BLOCKED` | Explicit no permission, wrong SHA/Kit, missing artifact, etc. | Prerequisite not satisfied, never PASS |
| `PHYSICAL_REQUIRED` | Automated policy checks completed, Viewer observation not done | Human/physical visual evidence still missing |
| `CLOUD_ACCEPTED` | Cloud independently checks proof, same-SHA gates and claims | Evidence accepted; still not released |
| `RELEASED` | Protected promotion, exact tag, truthful public Release/backmerge completed | Published version |

Cloud owns **reconciliation**: a missing ACK, stale record or missing result must
be classified and surfaced by the Cloud workflow/monitor, not discovered by Human
asking for instructions. A heartbeat/notification monitor is **not provided
automatically by this document**; see #768 until connected and verified.

## 4. Human interruption policy — when and how

**Do not contact Human** for: next task request, order forwarding, CI red/green
queries, ordinary permission-free code work, reviewing logs, duplicate tests,
identifying local Kit/profile paths already in the Local Owner's environment,
GitHub issue/PR hygiene, or polling a worker.

Escalate **only** when both Agents have exhausted authorized alternatives:

1. **One-time local activation**: Local Owner cannot itself provision its
   non-admin Task Scheduler entry or the needed GitHub credentials. Ask Human
   for **one exact approval/action**, with machine, purpose, least-privilege
   scope and safe rollback. Do not ask Human to run the six test cases.
2. **Physical operation**: A maintained Viewer requires a real mouse/keyboard,
   visual on-device observation or physical second-machine handling that the
   Agent cannot supply. Local Owner prepares the session/screenshot capture;
   Human performs **only that specific gesture or observation** and returns
   the observed outcome. Agent owns evidence packaging.
3. **Exceptional decision**: A product/support/security/release scope change
   exceeds the Cloud Owner's delegated authority, or a GitHub admin action
   cannot be performed with agent credentials. Present one decision with
   concrete options and impact.

Every intervention request must include one compact, actionable record:

```text
BLOCKER_TYPE=HumanDecision | HumanAdmin | Credential | Physical
TASK_ID=<existing machine order or Issue>
CANDIDATE_SHA=<40 hex>
WHY_AGENTS_CANNOT_COMPLETE=<specific failed permission/physical boundary>
ALTERNATIVES_ATTEMPTED=<actual work; never blank speculation>
HUMAN_ONE_ACTION=<one click/permission/physical observation>
SAFE_EXPECTED_RESULT=<observable outcome>
NEXT_AUTOMATIC_OWNER=Cloud | Local
```

After that single action, responsibility returns to the requesting Owner; actual execution resumes only when the Agent is invoked or a verified running service receives the result. Human is not responsible for following up to see if the
Agent continued. If no notification channel is configured, the status remains
in the ZenTao task (with technical evidence in its owning Issue/PR); never pretend Human received a push notification.

## 5. Escalations, outages and safeguards

- **No ACK**: For unattended machine orders only, Cloud must verify the order was merged, the Windows worker was
  provisioned and authenticated, and the release SHA still matches. Do not
  silently declare `DISPATCHED`. If a local service is absent, Local Owner
  handles provisioning once; Human is contacted only for an ungrantable permission.
- **Stuck STARTED**: Local Owner reconciles log/ledger before any rerun. No
  automatic replay or clearing state. Cloud may issue a *new* authorized order
  only after evaluating duplicate execution and candidate evidence.
- **FAIL**: Local Owner provides bounded source-first reproduction with logs,
  Cloud repairs via reviewed PR and decides exact new candidate SHA.
  If source changes, earlier candidate evidence is **historical**, not new PASS.
- **BLOCKED wrong SHA or Kit**: Fail closed. Do not auto-checkout over dirty
  local worktree, switch unknown prefix, purge user state or rewrite tags.
- **Physical evidence**: No Worker may return `Viewer PASS` from a policy
  file alone. Human should not take over build/test orchestration.

Avoid noisy, deadline-free reminders. A future monitoring automation may
notify appropriate maintainers only on **specific transitions** (e.g. no ACK
after a configured threshold, FAIL/BLOCKED, physical input ready, publication
completed). No notification destination, time threshold or autonomous monitor
is currently implied; those must be connected and validated explicitly.

## 6. Current applicability

The opt-in worker is restricted to reviewed allowlisted machine orders. Its historical RC2 example is retained in Git history; ordinary interactive development does not require worker provisioning or machine ACK. For ordinary interactive work follow the eligible assigned ZenTao task and actual technical evidence. For approved machine orders keep the existing Issue #95 ACK and allowlist; link actual proof into the corresponding ZenTao task without creating a second queue.
