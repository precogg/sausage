# ADR 0106: `dvr expect` and `dvr until` on state paths

- **Date:** 2026-12-26
- **Status:** Accepted
- **Accepted:** 2026-12-26, by the user, with all recommendations
- **Built:** no
- **Builds on:** [ADR 0085](0085-state-inspector.md), [ADR 0057](0057-dev-request-and-reply.md), [ADR 0074](0074-core-and-optional-modules.md)

## Questions answered on 2026-12-26

1. **May a wait miss a condition that lasts one tick?** Yes. Sample the displayed state without advancing the game. For a particular kept tick, use `expect --at`.
2. **Should a missing field keep the wait alive?** No. Fail immediately with the inspector's suggestion. For a list that grows, wait for its `.len` first.

## Context

An agent can tell the game to do something with [`sausage request`](../../packages/cli/src/request.blood), then read a field with [`sausage dvr state`](../../packages/cli/src/state.blood). To check that the change took effect, it still has to parse the answer, compare values and decide when to give up. A fixed sleep both wastes time on a fast run and fails on a slow one.

The inspector already returns a tick and a whole JSON value. [`observe.state_at`](../../packages/observe/src/state_tree.blood) resolves a dotted path, preserves the digits of a large integer and suggests a correction for a typo. Both commands can use it unchanged.

## Decision

Add two words to [`sausage dvr`](../../packages/cli/src/tape.blood). A game with a list of actors could be checked like this.

```sh
sausage dvr until 'actors.len >= 4' --timeout 5
sausage dvr expect 'actors[3].ready == true'
sausage --json dvr expect 'actors.3.mode == "idle"' --at 412
```

`expect` checks once, at the tick on display or at a kept tick given by `--at`. A refusal such as `dvr.not_repeatable` stands. `until` checks now and repeats only after a valid comparison gave false. It accepts no `--at`. Both read through the existing state request. Neither issues a game request, steps, holds, resumes or installs a watch. A request and a check are separate operations. To keep the tick still across them, use `sausage request --hold` first and `sausage request --resume` afterwards.

### One comparison

Parse one argument as `PATH OP JSON`, allowing spaces around the operator to be omitted. Split at the first operator, longest match first. Also accept three arguments, which give the path verbatim even for map keys containing operators. Normalize `=` to `==`. Reject empty paths and trailing input. Construct the same typed Blood `Predicate { path, op, expected }` from either spelling. Resolve the supplied path anew on each sample with `state_at`, including its case, index, dotted key and `.len` rules.

- `==` and `!=` compare two scalars of the same kind. Strings compare decoded text exactly. Booleans and null are distinct kinds. A missing path differs from a present null and fails even with `!=`.
- `<`, `<=`, `>` and `>=` take numbers only. Compare JSON numbers by exact decimal value as written, so `1e0` equals `1.0` and adjacent 64-bit integers stay distinct. Strip insignificant zeros, normalize signed zero, then compare sign, decimal position and significant digits, padding the shorter digits with zeros during comparison. Bound the absolute exponent at 10,000 and the numeric token at 1,024 bytes on either side. Reject overflow or nonfinite input before conversion. Never expand an exponent into a buffer.
- Reject arrays, objects, mixed kinds and invalid operators. No implicit truth test or expression evaluator. A range check on an approximate value uses an explicit threshold.

### A bounded wait

`--timeout` on `until` takes 1 through 86,400 whole seconds, default 10. Use one monotonic deadline from before the first read, even if ticks stop or go backwards. After a false sample wait the longer of 100 ms and twice the time that read and comparison took. Keep only the last result and one request in flight.

[`await_answer`](../../packages/cli/src/loop.blood) currently takes whole seconds and checks the file before the timeout. Factor out a deadline-aware wait for these reads. Cap sleeps at the remaining time, check again after file I/O and comparison, and never succeed on a late result. Keep the existing withdrawal and request ID diagnostics for an unanswered read. Read the state files named in the reply as [`states_of`](../../packages/cli/src/state.blood) does. Schedule their removal as soon as a valid reply names them, including on a failed read or late reply. A taken request can still leave a late answer on disk. Do not retry it. `expect` keeps the ordinary state read timeout.

### What the caller learns

Print one line with the comparison, actual value, tick and number of samples, or one object with `--json`. Here is a successful check.

```json
{"ok":true,"path":"actors[3].mode","op":"==","expected":"idle","actual":"idle","tick":412,"samples":1}
```

Keep scalar JSON types and digits. On failure include `ok: false` and a `core.Diagnostic` with code, path, expected, actual, did_you_mean and fix. Include the last completed comparison when available, clearly identified as such. Preserve upstream codes and suggestions. Use the existing DVR exit codes.

| Exit | Meaning |
| --- | --- |
| 0 | The comparison matched. |
| 1 | A false `expect` (`state.mismatch`) or a refusal such as `state.no_field`, `state.type` or `loop.nobody_plays`. The latter covers both failure to publish the request and withdrawal after ten seconds of silence. |
| 2 | Invalid arguments. |
| 4 | No match observed before the deadline (`state.deadline`) or a read timed out (`state.waiting` if taken, `state.withdrawn` if withdrawn at timeout). |

**Placement.** Ring 1, Dev/CLI only (`packages/cli`). Reload tier outside the ladder, as the command runs in its own process. No change to the game, shipped dependencies, runner protocol, state format, hot path or replay. A later sample can come from a new build or a different point in a loop. Success describes that sample alone.

## Acceptance proof

One change adds both commands and examples to `sausage guide dvr`. CLI tests use scripted replies and a clock under test control to cover first and later matches, a stalled tick, late answers, failure to publish, silence and deadline withdrawals, cleanup after unreadable files, all exit codes and a single JSON object. Check escapes, null, missing paths, type errors, exponent limits and neighboring integers at the top of `u64`.

Extend [`dev_proof --state`](../../examples/dev_proof/src/state.blood) to wait for a future tick, check `actors.599.pos.x` at that kept tick against its known value, then fail a comparison there. Verify a typo fails at once, a false wait on a held tick expires without moving it and the loop still repeats.

## Alternatives considered

- A game-owned request for each assertion would duplicate the inspector and require game code.
- Checking every tick in the runner would catch short pulses at the cost of evaluating watches during play. Use a recorded event for a pulse or inspect a known tick.

## Limits & risks

- **Small case.** A field flips for one tick between two reads. Report the last observation and sample count on timeout. Never claim it stayed false throughout.
- **Large case.** Even one field of 600 actors costs a whole state transfer. Measure bytes, wait latency and impact on play in the existing crowd proof before tuning the polling interval. The backoff limits repeat work, though one slow read can still consume the deadline.

## As built

### Slice 1
