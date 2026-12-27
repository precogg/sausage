# ADR 0092: How We Write ADRs

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0053](0053-scripts-in-bun.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0056](0056-testing-what-changed.md), [ADR 0074](0074-core-and-optional-modules.md)

## Open questions (all answered as recommended)

1. **Number reservation via `refs/adr/NNNN`:** Reserve numbers before review or coding with a Git ref `refs/adr/NNNN`, shared by all worktrees and pushed to `origin` for other machines, seeded once with every number given out, allowing gaps and never reusing numbers? *(Recommended: yes.)*
2. **Generated index (`docs/decisions/README.md`):** Generate `README.md` from ADR headers and Rollout rows via `bun tools/check_adrs.ts --write-index` (showing `—` for unaudited legacy ADRs `0001`–`0088`) instead of copying status by hand? *(Recommended: yes.)*
3. **Reviewers when Opus or Astra writes a Full ADR:** The standing pair is Opus 5.6 and Astra 6.3, both on `xhigh` (never `max`). When one of them drafts a Full ADR, swap it out for another model family (e.g. Gemini 4 Neon on `high`), falling back to one other family plus one fresh reviewer only if a provider is down? *(Recommended: yes.)*

## Context

Repository facts when there were 88 ADRs:

- **Three number collisions:** Optional modules (`0056`) and voice (`0057`) were renumbered to [0074](0074-core-and-optional-modules.md)/[0075](0075-voice-comms.md); wave-2 spine and replay ADRs clashed with [0081](0081-blueprints-and-scenes.md)/[0082](0082-navigation-and-pathfinding.md) and became [0083](0083-the-spine-of-a-game.md)/[0084](0084-headless-replay.md) (renumbering replay touched 10 files, and left a stale citation in a commit message); an uncommitted content-packs draft took `0088` in the shared `main` checkout while [0088](0088-scene-physics.md) landed on `origin/main` (planned renumber to `0089`), blocking `git merge --ff-only` on `README.md`.
- **Hand-copied status drift:** 10 ADRs put prose on `- **Status:**`, and 9 differ from `README.md` (all 9 agree on the leading lifecycle word, but [0079](0079-netcode.md) says slice 9 is open in its header while built at line 608 and in `README.md`). [0052](0052-parametric-humanoid-starter-figure.md) is still `Proposed` though `packages/human/src/` has 42 files. [0014](0014-game-options.md), [0017](0017-asset-files.md) (the background-loading clause; `Assets.read` itself still blocks), and [0062](0062-netlab-chaos-and-multi-peer-harness.md) keep stale "not built" notes; [0055](0055-named-meshes-vertex-colors-and-own-files.md) has one broken link to `0038`.
- **Acceptance & parallel edits:** 75 of 88 ADRs were first committed as `Accepted` (most alongside code). Parallel slice edits caused duplicated rollout rows in [0081](0081-blueprints-and-scenes.md) and an out-of-order slice prerequisite in [0082](0082-navigation-and-pathfinding.md) (which grew from 332 to 846 lines through per-slice `As built` notes).
- **What paid off (session history):** Comparing [0050](0050-audio-bus-graph-dsp-and-streaming.md) against other engines before coding caught missing parallel wet sends; checking code while building [0051](0051-pipeline-preparation.md) caught draw-list stencil switching in [pass_ui.blood](../../packages/render/src/pass_ui.blood); an adversarial review of the content-packs draft caught circular hashes and trust gaps before implementation.
- **External precedent:** In-repo rationale, alternatives, negative trade-offs, and superseding ([Nygard 2011](https://www.cognitect.com/blog/2011/11/15/documenting-architecture-decisions), [MADR](https://adr.github.io/madr/)); process weight matched to reversibility ([Design Docs at Google](https://www.industrialempathy.com/posts/design-docs-at-google/)); early stable numbers at proposal open and ordered dependency acceptance ([Rust RFCs](https://github.com/rust-lang/rfcs), [Bevy RFCs](https://github.com/bevyengine/rfcs)); failure analysis before coding ([Klein 2007](https://hbr.org/2007/09/performing-a-project-premortem)).

## Decision

### 1. Track selection (Full wins over Light)

A bug fix, local refactor, or slice implementing an already-accepted ADR needs **no new ADR**; if a fix changes what an existing ADR promises, amend that ADR, or write a Light ADR that amends it when the fix needs a design of its own (e.g. [0080](0080-a-poll-that-knows-what-waits.md)). Classify any new architectural choice by **Full triggers first**:

- **Full ADR** if ANY holds: (1) files, saves, wire formats, or peers outside this repo break if changed later (compatible optional fields with defaults do not count); (2) a new native dependency (`tools/build_deps.ts`); (3) a security or trust boundary; (4) several agents build from it (slice count is a scope cue, not a loophole). Examples: [0079](0079-netcode.md), [0081](0081-blueprints-and-scenes.md), [0082](0082-navigation-and-pathfinding.md), [0086](0086-online-play-under-sausage-dev.md).
- **Light ADR** otherwise (~40–100 lines; skips external research and dual review unless asked; may be drafted alongside its code on one branch). Examples: [0053](0053-scripts-in-bun.md), [0054](0054-compatibility-matrix.md), [0088](0088-scene-physics.md). If a Light ADR changes `packages/platform`, `sausage_api.h`, something every game must follow, or a determinism or reload promise (e.g. [0076](0076-a-world-that-starts-anew.md), [0080](0080-a-poll-that-knows-what-waits.md)), it gets **one review** by another model of code and ADR together.

### 2. Numbering and branches

- **Never leave drafts uncommitted in the shared `main` checkout.** Work on branch `docs/adr-<slug>` (or the feature branch for a Light ADR) in its own worktree, branched from `origin/main` or the active integration commit. Never edit `docs/decisions/README.md` on a draft branch.
- **Reserve early via `refs/adr/NNNN`:** Pure exploratory notes may stay `draft-<slug>.md`, but before review, coding, or citation by another ADR, reserve a permanent number, the next after the highest in `git for-each-ref refs/adr`:

  ```sh
  git fetch --no-prune origin 'refs/adr/*:refs/adr/*'
  git update-ref refs/adr/NNNN "$(git commit-tree -m 'ADR NNNN: <slug>' 'HEAD^{tree}')" ""
  git push origin refs/adr/NNNN --force-with-lease=refs/adr/NNNN:
  ```

  If the second command fails, the number is taken: try the next. If the push is rejected, run `git update-ref -d refs/adr/NNNN` and start again. The commit made here tells two reservations apart; with `HEAD`, git accepts both. Without `--no-prune`, a git that is set to prune (`fetch.prune`) deletes the reservations that are not pushed yet. Whoever may not push reserves locally, and the merger pushes. Name the file `NNNN-<slug>.md` from its first reviewed commit. Unused numbers stay gaps and are never reused.

### 3. Workflow (copy [TEMPLATE.md](TEMPLATE.md))

1. **Research (Full):** Survey other engines—what developers actually use, avoid, and complain about, where evidence is thin, and what Sausage adopts or rejects—with real URLs. Verify every claim about Sausage in current code (cite file paths).
2. **Draft (Writer):** Name **Ring** (0/1/2), **module tier** ([0074](0074-core-and-optional-modules.md): Core, Optional, Dev), and **reload tier** ([ARCHITECTURE.md](../ARCHITECTURE.md)) separately, check `AGENTS.md` Hard Invariants, add Rollout proofs, alternatives, negative trade-offs, pre-mortem risks, and Open questions with recommendations. Self-attack once on a small and large case, then commit.
3. **Adversarial review (Full; Orchestrator launches):** Standing pair is **Opus 5.6** and **Astra 6.3**, both on `xhigh` (never `max`), swapping out any model that wrote the draft for another model family (fallback to one other family + one fresh reviewer only if a provider is unavailable, noted in the report). Give reviewers the committed draft SHA/path, original brief, target packages/ADRs, and 3–6 attack angles. Reviewers are read-only, cite file and line, grade findings `Critical`/`High`/`Medium`/`Low` with concrete fixes, and may report zero findings.
4. **Hone (Writer):** Answer every `Critical`, `High`, and `Medium` finding (`Fixed` / `Disputed` with evidence / `Escalated`) in the **honing commit message** and report—not in the ADR body. Run Round 2 only if Round 1 raised `Critical` findings or reshaped the design. Hard cap: 2 rounds. **Every unresolved `Critical` or `High` finding reaches the user**, regardless of round count.
5. **User decision (User only):** No agent may accept an ADR. The question to the user names each new ADR in one line plus open questions and unresolved Critical/High findings; an explicit yes accepts those named ADRs. An order to build a `Proposed` ADR accepts it only if the user was told it is `Proposed`.
   - **Accepted:** Record `- **Accepted:** YYYY-MM-DD, by the user`, answers to open questions, and empty `### Slice N` slots under `## As built`; merger regenerates `README.md` and merges.
   - **Deferred:** Keep `Status: Proposed`, record date, reason, and reopen trigger; stop implementation.
   - **Rejected:** Set `Status: Rejected` with reason; merge the ADR alone as a record **without code**, and drop the code branch.
   - **Dependent drafts:** List prerequisites (and slices) in `- **Requires:**`; branch from unmerged prerequisites; accept prerequisites first or together; revisit if a prerequisite changes or fails.

### 4. Status words, progress, and upkeep

- `- **Status:**` — one token: `Proposed` | `Accepted` | `Rejected` | `Deprecated` | `Superseded` (requires `- **Superseded by:**`, on ADRs before `0089` too). Partial updates keep `Accepted` and add `- **Amended by:**` / `- **Extended by:**` on the older ADR in the same commit, striking through (`~~...~~`) contradicted bullets.
- **Single source of progress:** Multi-slice ADRs derive progress strictly from Rollout row states (`planned` | `built` | `deferred` | `dropped` | `undecided`): `dropped` rows are excluded from totals, `all` means every remaining row is `built`, and partial progress reports `built/total` plus any `deferred`/`undecided` count. A slice that is built in part is split into rows (`1a`, `1b`), as a state is one word. Single-slice ADRs use `- **Built:** yes | no`; `Rejected` ones need neither. Never maintain a second progress summary by hand.
- **Parallel slices & `As built`:** **Only the merger** updates Rollout row states and regenerates `README.md`. Builders return proof, departures, and measurements in their merge report (or fill their pre-seeded `### Slice N` slot; omit if nothing changed; record prerequisite changes before relying on them). Keep `As built` to departures, measurements, and surprises (~5–15 lines/slice). Solo builders update directly. When a new package lands, grep `docs/decisions/` for stale "not built" notes and strike them through.

### 5. Checker (`tools/check_adrs.ts`) and `AGENTS.md`

`tools/check_adrs.ts` (Bun TypeScript, [ADR 0053](0053-scripts-in-bun.md)) runs `--write-index` to generate `docs/decisions/README.md` from headers + Rollout rows (legacy `0001`–`0088` show `—` for unaudited `Built`) and checks:

- **Errors (all ADRs):** (1) unique 4-digit numbers and valid filenames (`README.md`, `TEMPLATE.md`; `draft-*.md` fails on `main` or `--main`); (2) with `--main` only: `README.md` matches generated output; (3) valid status word (full grammar for `>= 0089` and legacy ADRs opted in with `- **Accepted:**`: the date, who accepted it, where more may follow after `by the user`, and what is built; leading lifecycle word for other `0001`–`0088`); (4) relative links resolve (skipping code blocks/spans; no numbered ADR links to `draft-*.md`).
- **One warning:** `Proposed` ADR whose **title** names a `packages/<name>` already in `workspace.blood`.
- **Existing ADRs (`0001`–`0088`):** Never rewritten wholesale; grandfathered unless deliberately migrated.
- **`AGENTS.md`:** Add `bun tools/check_adrs.ts` to the Verification command list and replace the single ADR line with:

```markdown
Follow [ADR 0092](docs/decisions/0092-how-we-write-adrs.md) and [TEMPLATE.md](docs/decisions/TEMPLATE.md) for architectural changes. Reserve numbers with `refs/adr/NNNN` on a worktree branch (never edit `docs/decisions/README.md` on a draft branch or leave drafts uncommitted in shared `main`). Only the user accepts ADRs. Run `bun tools/check_adrs.ts` on a branch; the merger runs it with `--write-index`, then with `--main`.
```

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | Add `tools/check_adrs.ts` (`--write-index`, `--main`), seed `refs/adr/0001` up to the highest number given out, gaps and numbers from task briefs included, and push them, update `AGENTS.md`, regenerate `README.md`, fix `0055` link and stale notes in `0014`/`0017`/`0062` | User accepts ADR 0092 | `bun tools/check_adrs.ts --main` passes; `git ls-remote origin 'refs/adr/*'` lists every number given out; tests cover duplicate numbers, index drift, bad status, broken links, `draft-*` on `--main`, and the `Proposed`-package warning | built |
| 2 | Audit [0052](0052-parametric-humanoid-starter-figure.md) against `packages/human` for explicit user acceptance | Slice 1 | User records decision and `0052` header reflects it | undecided |

## Alternatives considered

- **Numbering at merge (`draft-<slug>.md` until `main`):** Fails because commits, code comments, `compat/checks.toml`, and dependent ADRs cite the number long before `main` (one renumbering had to patch 10 files and left stale commit messages), and still races between two mergers.
- **Date prefixes (`YYYYMMDD-slug.md`):** Breaks 88 sequential ADRs and collides under same-day bursts (12 ADRs on `2026-12-25`).
- **Committed lockfile on `main`:** Creates merge-conflict churn and fails when parallel threads branch off the same commit.

## Limits & risks

- **Pre-mortem — ref reservation skipped:** An agent forgets `git update-ref refs/adr/NNNN` and picks `max + 1` from `docs/decisions/`. *Mitigation:* `check_adrs.ts` fails on duplicate numbers, and the orchestrator reserves numbers in task briefs.
- **Pre-mortem — review theater:** Reviewers skim prose and rubber-stamp. *Mitigation:* every review brief names exact packages/ADRs to inspect and requires file:line citations.
- **Pre-mortem — `AGENTS.md` drift:** Process rules evolve fast (as [0056](0056-testing-what-changed.md) did within a day). *Mitigation:* keep `AGENTS.md` to 3 lines pointing here; treat `0092` as the single source of truth.
- **Thin evidence:** the reservation commands were tried with two worktrees, a bare remote and a second clone, with a race between them, but not yet on a second host.

## As built

### Slice 1

- **Tests** are in `tools/check_adrs.test.ts` (`bun test tools`), on small folders of made-up ADRs, and are the check `check-adrs` in `compat/checks.toml`. The checker's own result is not: it says nothing about a platform, and each new ADR would make it stale.
- **The index is only written without errors,** as it would tell of a wrong status or of two ADRs with one number.
- **Anchors (`#as-built`) are not checked,** only the files that links lead to. Nor does the checker look at `refs/adr`, as it needs no network.
- **`0001` to `0098` are reserved,** each with the slug of its file. `0090` was given out and never used. To push many at once, `git push --atomic origin 'refs/adr/*:refs/adr/*'`: without force, git refuses all of them if one number was taken by somebody else.
- **[0091](0091-steps-of-figures.md) went back to `Proposed`.** Its writer had marked it `Accepted`, and nobody has a yes of the user for it. [0089](0089-content-packs-vfs-and-streaming.md) has one.
- **Words that only the old index had** are now in the titles of 0077, 0078, 0083, 0084 and 0087.
