# ADR 0011: Ask the Player

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0010](0010-record-and-loop.md)
- **Amended by:** [ADR 0107](0107-dev-deck.md) (the card becomes a row of the deck, and F6 can send the last 10 seconds)

## Context
An agent that wants to see a situation in a game writes a script that plays it there. Such scripts are long and break with every change. A person with a gamepad does the same in seconds, and often sits in front of the running game.

[browse](https://github.com/anomalyco/browse) has this for web pages: its `demonstrate` tool shows a card in the page, waits while the user does it, and gives the agent the steps. In a game we can give more than steps: a tape is the exact start and input, so it can run again under new code.

## Use
```sh
sausage ask "Run at the crate and jump late, so that you hit its edge"
# edit the code
sausage loop wait
```

A card in the game shows the words. The taskbar entry flashes when the window is not in front.

| | Keyboard | Gamepad | |
|---|---|---|---|
| Asked | F5 | SELECT + A | record |
| | F7 | SELECT + Y | skip |
| Recording | F5 | SELECT + A | done; it repeats, to look at |
| | F6 | SELECT + B | back to where the recording started |
| Repeating | F5 | SELECT + A | send |
| | F6 | SELECT + B | back to where the recording started |
| | F7 | SELECT + Y | skip |

The agent's command ends when the player sends or skips. It gets every change of a stick or button with its time, the states at both ends, and a folder in `.sausage/dev/takes/`. The loop goes on, now for the agent's edits.

## Decision
1. **The command waits,** as a tool call does. After 100 seconds it exits with 4 and the card stays, as many agents stop a command after two minutes. `sausage ask --wait` joins again, also after the answer came.
2. **`sausage loop wait` closes the circle.** It waits until the newest edit is built and the first pass under it has ended. Its answer is that end, the compiler's words, or the trap. Without it an agent would have to read the events of a `sausage dev` it did not start.
3. **A take is a folder of text.** `take.json` has the checkpoint and the input, with equal ticks as one entry. `trace.jsonl` has the state every 6 ticks. `sausage loop play FOLDER` takes it back, in a later session and with a changed `GameState` too.
4. **One question at a time.** The same words again join the first. Other words get `ask.busy`.
5. **While a question is open, a gamepad's SELECT belongs to the card.** The game does not see that seat's buttons until all are up, so sending a take is not also a jump.
6. **Without a window it is refused** (`ask.no_window`), as nobody could answer.
7. **New games get an `AGENTS.md`** that says to ask before writing a script. `sausage guide ask` has the details.

## Event
`asked`: `answer` is `sent`, `refused` or `cancelled`. With `sent`, which waits for the first pass to end so that its pictures are there, come `take`, `ticks`, `did`, `start` and `end`.

## Checks
- `examples/dev_proof`: asks, records, starts over, records, sends, then edits and waits for the result.
- `packages/runner/src/ask_tests.blood`, `packages/cli/src/loop_tests.blood`.
- By hand, with key presses in a virtual window, including a take played again after a restart.

## Limits
- **Takes are not cleaned up,** and lie in `.sausage/`, which git ignores. Copy one elsewhere to keep it.
- **A take has the physics snapshot's limits:** one version of Jolt, one machine (ADR 0009). After an engine update an old take with physics may be refused.
- **A game that uses SELECT, or TAB on the keyboard,** cannot show that while asked.
- **SELECT on a gamepad was tested with made-up input,** not yet with a real one.
