# ADR 0102 review

Round 1 reviewed bf831ee1. Findings use the reviewer's numbering.

## Opus 5.6 xhigh

No Critical findings.

- H1 Fixed. Connected recovery requires exact catch-up, otherwise stop. Q1 discloses loss of the session and the amendment to 0086.
- H2 Fixed. Pin a loop return head and defer cuts until promotion.
- H3 Fixed. Detached authority spans fresh input, reloads, links, notes and sinks.
- H4 Fixed. Request transactions compare logical roots before publication and forbid external inputs.
- H5 Fixed. Q4 makes invalidation explicit. Prefer strict refusal until a migration contract exists.
- H6 Fixed. Q5 assigns page ownership to the runner.
- M7 Fixed. Stable effect identities and unsent takeover results.
- M8 Fixed. Compensation recaptures the actual new generation or halts.
- M9 Fixed. Declare transaction bounds and retain the safe suffix on budget refusal.
- M10 Fixed. Bound the held generation's completion queue and report overflow.
- M11 Fixed. Durable leases only, bounded crash capture and incremental fingerprints.
- M12 Fixed. Scope binding checks and isolate transport randomness.
- M13 Fixed. Distinguish external pages from possible future HotState chunks.
- M14 Fixed. Add bounded redacted historical queries.
- L15 Fixed. Exclude process handles from disk and warn about old diff readers.
- L16 Fixed. Name the Ring 2 SQLite proof package, version and dependency script.

The changes to recovery, authority and ownership require round 2.

## Gemini 4 Neon high

- C1 Fixed. A typed history target selects the shared generated host path. Runner-owned pages and a batched ABI keep guest data independent of image lifetime.
- C2 Fixed in 2d483d1f. Hold the return head, replay the safe suffix under exact checks and distinguish budget refusal from traps.
- C3 Fixed. Specify access per hook and include external-only changes in requests, loop comparison, readers and CLI verdicts.
- H4 Fixed. Isolate SQL overlays, maintain incremental digests, cap eviction attempts and reconcile durable leases after restart.
- H5 Fixed. Reserve keys, encode empty batches, compare issues, separate discrete completions from network takeover and gate barriers.
- H6 Fixed. Keep handles off disk and trace editor, tape and temporary owners across collection.
- M7 Fixed. Pin SQLite for the isolated fixture, close handles before publication and deletion, cover video, comparison outputs and module registration.
- M8 Fixed. Expand all five proofs and link the proposed change from 0020 and 0086. Existing online promises still apply to games outside the protocol.
- L9 Fixed. Name module tiers and route state_after through the planner.

## Round 2 · Opus 5.6 xhigh

Reviewed 23c1ec8c. No Critical findings.

- H1 Fixed. Q1 now gates recovery on external commitments after on_reload. Local changes such as recreated body IDs remain diagnostic. Test recovery and return across body recreation.
- M1 Fixed. Slice 2 stages network output and notes and journals ingress for retry. Incomplete recovery requires disconnect or restart.
- M2 Fixed. Continuing at the actual held head preserves authority. Leaving a detached fork requires a fresh session.
- M3 Fixed. Restore bounded object references for large replies and reserve batch space before delivery.
- M4 Fixed. Import initial roots separately from ordinary tick budgets.
- M5 Fixed. Permit bounded runner-only crash bundling and disclose the quota and permission limits in Q2.
- L1 Fixed. Prepare and recheck before disconnect.
- L2 Fixed. Automate return, reload and re-entry for connected views. Keep offline loop editing in place.

## Round 2 · Gemini 4 Neon high

Reviewed 23c1ec8c. No Critical findings.

- H1 Fixed. Q6 adds a trusted project dev_host registration target independent of shipped module discovery. The SQL fixture uses that same path. Reject guest and ship dependency leaks.
- H2 Fixed. Preserve Host.hear with a gated Random layer, restrict direct use and cover netcode and awards in slice 2.
- H3 Fixed in 7b55cecc and clarified here. Stage transport effects and notes, journal failed ingress and retain it across the isolated trial for the first live poll.
- H4 Fixed. Prepare the tick-T view before frame and publish only after frame succeeds. Cover visibility and abort in slice 2.
- M5 Fixed. Both code and asset reload use pinned loop heads, recovery and compensation even when halted.
- M6 Fixed. Leases persist roots and immutable ancestors independently of temporary overlays and the source. Test fresh-process replay after source removal.
- L7 Fixed. Compare compatibility keys separately from budgets and permissions and test inspection limits and DVR reporting.

Both review rounds are complete. The writer addressed the final findings after review. No Critical or High finding remains open. The implementation proofs remain planned.
