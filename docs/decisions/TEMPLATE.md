# ADR NNNN: <Short imperative or noun-phrase title>

- **Date:** YYYY-MM-DD
- **Status:** Proposed
- **Accepted:** *(YYYY-MM-DD, by the user — added on acceptance)*
- **Built:** *(single-slice ADRs only: `no` | `yes`; omit when `## Rollout` exists)*
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md)
- **Requires:** *(optional: prerequisite ADR numbers and slices)*
- **Amends / Extends / Supersedes:** *(optional)*

## Open questions *(mark `Answered on YYYY-MM-DD:` or remove on acceptance)*

1. **<Decision for the user>:** <Trade-off in 1–2 sentences.> *(Recommended: <choice>.)*

## Context

<Problem and code-verified facts from this repo (cite file paths). For Full ADRs: short summary of what other engines do, what developers actually use, avoid and complain about, where evidence is thin, and what Sausage adopts or rejects, with real URLs.>

## Decision

<Design, naming Ring (0/1/2), module tier (ADR 0074: Core, Optional, Dev), and reload tier (ARCHITECTURE.md) separately, plus key APIs/formats and how it meets `AGENTS.md` Hard Invariants.>

## Rollout *(required for multi-slice ADRs; merger updates `State`)*

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/<name>/...` | — | <Concrete test, benchmark, or `dev_proof` check> | planned |

## Alternatives considered *(optional for Light ADRs)*

- **<Option>:** <Why rejected and trade-offs accepted.>

## Limits & risks

- **Pre-mortem:** <How this fails after launch and how we mitigate it.>
- <Known boundaries and thin evidence.>

## As built *(departures, measurements and surprises only; seed `### Slice N` on acceptance)*
