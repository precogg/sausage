# ADR 0080: A Poll That Knows What Waits for the Next Tick

- **Date:** 2026-12-25
- **Status:** Accepted
- **Amends:** [ADR 0033](0033-sdl3-input-and-os-wrappers.md) (section 3, the loop of a program), [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md) (sections 3 and 3a)

## Context

An `InputFrame` has room for 8 keys and 64 bytes of text. The SDL shim keeps what does not fit in its queue, 64 keys and 1 KiB, and hands it out with the next polls. On a screen faster than 60 Hz the window is polled several times before a tick, and the loop joined those frames: `input = input.followed_by(platform.Input.poll())`. Each poll emptied the queue by another 64 bytes, the joined frame had no room for them, and `followed_by` counted them in `dropped`. With two polls for a tick, a paste of 201 bytes came as 129. More than 8 keys between two ticks were lost in the same way. `sausage dev` and the program that ships both did it.

## Decision

**What has no room stays in the window's queue.** `sdl3.Session.poll_after(waiting)` is `platform.Input.poll` for a program that polls more often than it ticks. `waiting` is the frame that no tick has seen yet, and the poll hands out only the keys and text that fit beside it:

```blood
input = input.followed_by(screen.poll_after(input))
```

- There is still one queue, so the order of keys and letters is the shim's, as section 3a of ADR 0067 has it: a key waits until all letters before it are out, and the letters after it wait for it. An Enter after a paste comes with the paste's last letters or later.
- What fits comes at the first poll, as before. A long paste comes at 64 bytes a tick.
- The confirm and cancel of a pad are held back while the queue has letters, and now also while it has keys, during text entry. A key waits there more often than before.
- `sausage dev` calls the same function as the template of `sausage new` and `games/ragball`.
- `InputFrame`, takes and the runner's table for the game stay as they are.

**A game's own `app/` has to change that line**, each time it joins polls. One that keeps `platform.Input.poll()` there still builds, and still loses what does not fit, counted in `InputFrame.dropped`: a poll cannot know by itself whether a tick ran since the last.

## Rejected

- **A longer queue beside the frame in the loop,** filled by `followed_by`. The shim would think that all the text is through, and let a pad's confirm overtake it; and the order of keys and letters would be kept in two places.
- **A larger `InputFrame`.** It moves the limit, and every tick of the DVR and of a tape pays for it.
- **A new function of `platform.Input`.** Every layer of that service would need it, also in games, and in the guest it would mean nothing: a tick is given its frame.

## Checks

`packages/sdl3/src/session_tests.blood` joins one to five polls for a tick: a paste of 201 bytes whose characters do not end at byte 64, with a Backspace, a character of three bytes and Enter after it; 20 keys between ticks; and a pad's confirm behind letters and keys. `packages/runner/src/request_tests.blood` pastes through `Play.frame`, with four frames for a tick.
