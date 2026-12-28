# ADR 0013: Pictures of Play

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0010](0010-record-and-loop.md), [ADR 0011](0011-ask-the-player.md)

## Context
An agent that gets a recording could read its states, but not see it. Whether a jump looks right, a color fits or a menu overlaps is not in the numbers.

A window keeps no copy of its frames, and drawing the frame again is cheap: the runner has everything the game last drew.

## Use
| Command | Picture |
|---|---|
| `sausage ask "WHAT"` | `<take>/filmstrip.png`: 12 moments of the recording. `<take>/pictures/<tick>.png`: each alone |
| `sausage loop wait` | `.sausage/dev/filmstrip.png`: 6 moments, the recording above and the newest code below. The answer says from when on they differ, or that they are the same |
| `sausage look [FILE.png]` | the game as it is now, as large as its window |

## Decision
1. **The runner draws the last frame again into a texture** and reads that. So it works in a window and without one, and the card, the red dot and the bars are not in the picture.
2. **Pictures are of ticks, not of screen frames.** At 12 evenly spread ticks of the first pass, the game draws once more for the picture alone. The size is the one the window had at the recording. So the same code gives the same picture, and before and after show the same moment.
3. **The runner writes raw pixels, and the agent's command makes the PNGs.** Compressing would stop the game for a moment while the player watches.
4. **The longer side is 640 pixels.** Three columns of these are about what a vision model takes in at once. `sausage look` has every pixel.
5. **A take is answered when its first pass has ended,** as its pictures are made then. That is at most the length of the recording.
6. **A pass that traps keeps its pictures.** In the comparison, the last one stands in for those that are missing, and says so.

A picture takes about 1 ms of the game's time (RTX 3070, the scaffolded game). `Fs.write` made that 14 ms, as it waits for the disk; the runner writes without.

## Event
`looped` for a first pass, and `trap` in a loop, have `pictures` and `before`: the folders of this pass and of the recording. `looked` has `pictures`: the raw file.

## Checks
- `examples/dev_proof`: a take has its pictures, an edit that moves something is seen from the first one on, and `sausage look` works.
- `packages/cli/src/pictures_tests.blood`, `packages/runner/src/pictures_tests.blood`, `packages/observe/src/png_tests.blood`.
- By hand in a virtual window: the filmstrips and the picture were looked at, and an edit that was undone gave no difference.

## Limits
- **`draw` runs once more per picture.** It gets the state read-only, so this changes nothing unless it draws something random.
- **A target the game itself draws into** (`render_to`) shows what it held last.
- **Small text is hard to read** in a filmstrip. Use `sausage look`.
- **Fast things between two moments are not seen.** `trace.jsonl` has the state every 0.1 s.
