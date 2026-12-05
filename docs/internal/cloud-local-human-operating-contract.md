# HyRemote Cloud Owner ↔ Local Owner ↔ Human operational contract

Status: **normative for agent handoff and human-intervention boundaries**.
Authority: #768 delivery integration, #95 release governance, `AGENTS.md`, the reviewed
[Local Owner worker](../../tools/local-owner/README.md), machine release trains and each task's
exact target SHA. This document is **not** a new product release or permission grant.
It supersedes conversational "please ask for the next task" practices and old version-specific
Owner instructions **only as an operational role/handoff protocol**. It does not override
product authority, branch protection, source evidence or official security constraints.

## 1. Operating rule — Agent primary, Human on exception only

**Human is not the task dispatcher, issue reader, PR reviewer, build runner, status
poller, evidence archivist, or message courier between two Agents.**

- **Cloud Owner is accountable** for product outcome, issue/task backlog, task authorization,
  engineering changes it can reliably implement with its available tools, independent review, scope/risk decisions, release eligibility and verified product outcomes. For ordinary interactive development, maintain the existing Issue/PR authority, not a second dispatch ledger. Machine-readable orders and machine ACK apply only to separately authorized unattended work.
- **Local Owner is accountable** for the configured Windows machine and its qualified
  Kit, local agent/worker provisioning within authorized privileges, exact-SHA builds,
  local G6, installed examples, physical Viewer coordination, data minimization and
  truthful machine-specific test evidence. Local also owns complete assigned engineering outcomes, including source research, diagnosis, implementation, correction and proportionate verification within approved boundaries. On each actual interactive invocation, it resumes its own work or selects eligible independent work from the existing Issues, without requiring worker provisioning.
- **Human is an exception handler**, providing only an explicit product/security/permission
  decision that cannot be made by the Agents, or physical device/Viewer interaction that
  cannot be automated. Human may give one-time consent to install/authorize the worker,
  but does **not** repeat consent for every normal, already approved task.

Neither ChatGPT conversation runs continuously after the conversation stops. A local
worker / connected automation must actually be **installed and running** for unattended
delivery; cloud monitoring requires a running Cloud agent, configured automation or
connected service. Do not claim background observation, instant delivery, self-start
or scheduled follow-up merely because a GitHub Issue was updated.

## 2. RACI (A = answerable/approval, R = performs, C = consult, I = notified only if necessary)

| Activity | Cloud Owner | Local Owner | Human |
| --- | --- | --- | --- |
| Plan versions, qualify feature scope, approve security/support promises | **A/R** within established mandate; escalate exceptional decisions | C | C only when product mandate changes |
| Search Issues/PRs, design, independent review and integration | **A/R** | C | — |
| Implement authorized engineering changes | A; R for its own authorized slices within actual capability | **R** for assigned local slices | — |
| Create, review, register typed work order and choose exact SHA / Kit / gates | **A/R** | C for real machine capability | — |
| Automatically discover and ACK an approved order | A for delivery contract | **R**, only if a worker is running | — |
| GitHub-hosted exact-SHA L2 dispatch | **A**, R whenever tool permissions allow | R only through approved allowlisted worker when cloud cannot dispatch | — |
| Windows local G6, installed Generic/QPA test, device logs | A for evidence acceptance | **R** | — |
| Real physical Viewer/image judgment where machine automation cannot establish fact | A for user outcome | **R** for setup/capture/evidence | R *only* for unavoidable visual/physical action |
| Diagnose, classify FAIL vs BLOCKED, fix source and run proportionate verification | A for approved boundaries and independent acceptance; R for own slices | R for complete assigned slices | — |
| Decide candidate promotion and changes to acceptance scope | **A/R** within delegated authority | C | Only exceptional decisions |
| Protected release→main, annotated tag, Release and backmerge | **A/R** | I | R only for administrator permission unavailable to agent |
| Recovery of stopped worker, missing Kit, stale ledger, failed GitHub login | A for task/risk and escalation | **R** for diagnosis and permitted local repair | R only if OS/credential boundary demonstrably requires user |
| Interactive task recovery and actual result | R for own work | R for own work | Not a status dispatcher |

The Local Owner cannot change the product roadmap, release authorization or public
support/crypto claims. Cloud Owner cannot assert local physical evidence from hosted CI.
Human should never become the fallback worker merely because an Agent stopped asking.

### Rolling improvement through actual product work

Cloud defines the approved product outcome, implementation boundary, acceptance oracle and applicable test gates using the existing execution manual and catalog. The implementing Owner autonomously completes bounded source research, root-cause diagnosis, routine correction and risk-selected verification within that contract. No per-probe or per-debug-step approval is required. Reuse existing measurements and avoid expensive repeated runs. Preserve original evidence until accepted. If an actual finding requires changing the approved product boundary, security/lifecycle guarantees, acceptance oracle, mandatory gate or agreed scope, obtain disposition in the owning Issue before expanding that boundary. Do not consume the qualified machine on tooling Cloud can independently implement and verify. Both Owners continue
independent ready work and claim the next eligible task after each actual
completion, without Human relaying routine instructions.

On each real task result, review avoidable handoff, test, rework and idle cost
using the existing Issue/PR evidence (time only if actually measured).
Apply the smallest useful correction to the existing method, driver or task
boundary, and verify its effect on the next real applicable task. No extra
report, recurring timer, new worker capability or governance workstream is
required. A recorded task or revised rule is not proof of delivery or
improvement; actual receipt, implementation and accepted evidence are.
After recording a claim, re-read all applicable claims since the selected
baseline before writing code, not just the newest comment. The first valid
claim for the same work wins. Comments provide no atomic mutual exclusion;
stop overlapping writes on discovery, reconcile actual results without
repeating tests, and use the expected branch head for integration updates.

## 3. Approved handoff routes

### Human-started interactive Agent

A Human message “继续工作” invokes only the addressed interactive Owner, not the unattended worker. Read the current repository entry, version authority and owning Issue; resume own valid unfinished work first, then independent eligible work. Record a new claim or explicit handoff once, with owner, scope, base and branch. Do not repeat ACK on resumption. Report actual commits, evidence and remaining limitations in the existing Issue/PR. Reconcile stale claims using actual branch state and explicit handoff, not elapsed time. Human does not relay routine task text. Do not execute arbitrary shell from Issue comments; privileges, product gates and release restrictions remain.

ChatGPT Chat is preferred for work it can reliably execute. Work mode is a limited shared execution resource, not a third Owner. If a tool genuinely fails or a path repeatedly terminates without an engineering result, preserve the actual branch/commit, evidence and next executable action; continue independent feasible work and explicitly transfer the complete remaining slice to a capable Owner when needed. Do not silently relinquish ownership, duplicate active writes, assume receipt, or invent a tool failure. If no agent is running, work is not progressing; neither an Issue comment nor this protocol provides an automatic restart. Ordinary interactive work requires no dedicated plugin, timer, worker order or machine ACK.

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
NEXT_RESPONSIBLE_OWNER=Cloud | Local
```

After that single action, responsibility returns to the requesting Owner; actual execution resumes only when the Agent is invoked or a verified running service receives the result. Human is not responsible for following up to see if the
Agent continued. If no notification channel is configured, the status remains
in the owning Issue; never pretend the Human received a push notification.

## 5. Escalations, outages and safeguards

- **No ACK**: For unattended machine orders only, Cloud must verify the order was merged, the Windows worker was
  provisioned and authenticated, and the release SHA still matches. Do not
  silently declare `DISPATCHED`. If a local service is absent, Local Owner
  handles provisioning once; Human is contacted only for an ungrantable permission.
- **Stuck STARTED**: Local Owner reconciles log/ledger before any rerun. No
  automatic replay or clearing state. Cloud may issue a *new* authorized order
  only after evaluating duplicate execution and candidate evidence.
- **FAIL**: The implementing Owner diagnoses and repairs within the approved contract via reviewed PR, with bounded reproduction and evidence. Cloud independently accepts evidence and decides exact candidate promotion.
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

The opt-in worker is restricted to reviewed allowlisted machine orders. Its historical RC2 example is retained in Git history; ordinary interactive development does not require worker provisioning or machine ACK. Follow the current owning Issue and actual execution evidence.
