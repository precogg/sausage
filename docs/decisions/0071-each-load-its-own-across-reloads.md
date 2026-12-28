# ADR 0071: Each Load Is Its Own, and a Build Takes Over What the Last Had as a Whole

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0008](0008-build-run-dev.md) (choice 1), [ADR 0017](0017-asset-files.md) (choice 8)
- **Amends:** [ADR 0043](0043-show-and-data-assets.md) (choices 1, 2 and 5: every `on_reload` gets a new show; choice 3: a trap goes back as for new code)
- **Builds on:** [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md)

## Context
`sausage dev` runs the game through `runner.Memory`, which remembers what the game loads, so that `on_reload` can ask for
everything again after each edit without filling the GPU. It did so by content alone: the same bytes always gave the same
id, also to two loads in one build. The shipped game has no such layer, and there each load is a resource of its own.

A game dressed two figures in the same colours. Each slot loaded the same small palette and made equal materials of it,
got one id twice, and later released it for one slot. The runner freed the one thing, the other slot went on drawing with
a dead id (`skipped_meshes`, an invisible body), and its own release was refused with `texture.unknown`.

The first fix gave each load its own slot, and patched the takeover: a build that failed got the old holds back, a changed
slot got its first content back when it was handed out again, and a rewind freed what `on_reload` had taken. A review found
nine ways in which that still handed one id to two owners, changed what the old build had, or grew: a failed takeover kept
the new tick of what it took; restoring a picture the old build had changed undid that change, and lost it if the GPU
refused; a show's lazy load and a later load in a branch got one id; a show made anew in `on_reload` leaked what its ticks
loaded at every saved asset; a refused file upload left owners at different versions that undoing did not mend; a pair
whose other half the game changed never got file edits again; an empty fragment shader was "restored" as a refusal; a
cached material named a released picture; and the first tick of a new build counted as `on_reload`.

The second version made a takeover a transaction and gave every `on_reload` a new show, and handed out again after a
rewind only what a tick repeated exactly. A second review found that a count of waiting slots and a tick number cannot say
who owns something: a replayed tick destroyed a changed picture that a later checkpoint named; when the show and the state
loaded the same in one tick and the state let go of its own, going back gave the state the show's; a waiting material was
handed out without the check of what it names; and two equal loads in one tick grew with every pass of a loop. It also
found that a request that trapped in a game without a show committed an empty takeover, which freed all the state had; that
a takeover before the renderer heard of the last one dropped what was left to do; that a failed candidate's frame stayed
as the one shown again; that a queued change the renderer refused had answered `true` without a trace; and that a trap in
`on_reload` of `start_again` left the keys it bound.

A third review, of the merged dev tools, found that there was more than one way into a new instance. The host renewed the
instance inside `Session.request` when a request trapped, so requests that a loop or the timeline did again ran `on_reload`
in a new show with no takeover at all. A trapped request in a game with a show did take over, but the host then loaded the
state of before over what `on_reload` had done, as ADR 0043 says, and that state named a changed picture that the takeover
had just released; undoing the request then also put the generation of the checkpoints back. A loop kept the checkpoint
its passes begin at after the timeline had gone into other instances, and loaded it with ids of one that was gone.

A fourth review found that the exact going back after a trap could not be had safely. To put the state of before back over
what `on_reload` did, a takeover had to keep everything and offer nothing (a "restored" takeover). That one still carried out
a release that `on_reload` had queued against what the old state named; it left what a trapped step of a game without a
show had loaded held, without a count, so that it grew with every trap; and an undone request went back to a checkpoint of
the generation before a trap without `on_reload`, and named a picture the trap's takeover had let go of.

## Decision

### 1. A list for each content
`Kept.assets` maps a content (kind, how it was loaded, the bytes' hash, the file it came from; a pair has both halves; a
target and a baked picture have their size) to what was loaded with it, in order:
`Slot { id, hold: Free | Held, at, nth, bytes, spent, changed, serial, offered, taken, parted, fresh }`. `Kept.owners` maps each id
back to its content. A release forgets its slot alone; a second release reaches the renderer, which refuses it and tells.
`replace_rgba`, the `reload_*` calls and drawing into a target mark that slot `changed` (`FRAG`, or `VERT` for
`reload_surface_vertex`).

### 2. Every `on_reload` gets a new show
`Session.start_again` (a saved asset that only the game can take) and a fresh `Session.rewind` (a loop or the timeline that
starts from what another build saved) now put the state into a new instance of the same build, as new code and a trap
already did. The old instance closes, and its show with it.

`start_again` keeping the show (ADR 0043) was what spoke against this. But a memory under a show that lives on cannot tell
whether that show still holds what its ticks loaded. Two real games do opposite things: one keeps an asset store in its
show across `on_reload`, so its cached ids must stay held; the other replaces its show in `on_reload`, so those ids are
unreachable and must be reused or they leak. No rule over a living show is right for both: it either hands an id to two
owners or grows with every saved asset. With an empty show, both are right, and `on_reload` runs as it does in the shipped
game. What is lost: show state such as a camera or a running effect starts again when a saved asset needs `on_reload`.

### 3. A takeover is a transaction, and there is one way into an instance
Only `Session.rewind` (of a halted game, or `fresh`), `Session.start_again` and `Session.reload` make a new instance.
`Session.request` does not: a request that traps halts the session at the checkpoint before it, as a trap anywhere does,
and the caller goes back. In the runner, `Play.enter(into)` is the one way into another instance of the build there is,
and back in time: `Into.Back(keyframe)` and `Into.Again`. `Play.load` is the way into a new build. Every other way in
goes through them: `put_at` and `go_back` of the timeline, `Play.rewind` of a loop, `Play.undo`, `Play.start_again`,
and `Play.ask_game`, which hands the game a request, live (`Play.edit`) or done again by a loop (`replay_requests`) or the
timeline (`redo_requests`), and goes back with `enter` when it traps.

**Rule: whenever the game gets another instance, it goes in as for new code.** That is after any trap (a tick, a request, a
step, a request done again, and the undo after one), at a checkpoint of another generation, past the limit of section 4,
and for `Again`. The last good state is loaded into a new instance, `on_reload` runs on it with a new show, and what it
did stays, also to the state. There is no second load of the checkpoint after it. So the state's ids are always those that
`on_reload` just got, the build takes over, the generation goes up, and what nobody took again is released. A game without
a show gets `on_reload` too, so there is one path. A checkpoint carries the generation it was made in (`Keyframe`), and
`enter` decides from that alone; no caller says whether it is fresh. Within the same instance and generation (the
timeline, a loop, an undo without a trap) the game goes back in place, as section 4 says.

| Where | Goes back as | Takes over |
|-------|--------------|-----------|
| `Play.load`, new code | a new build | always; also the build's first tick |
| `enter(.Again)`, a saved asset | new code | always |
| `enter(.Back)` of a game a trap stopped, of another generation, or past the limit | new code | always |
| `enter(.Back)` else | a rewind in the instance there is | never |

What a game loses: a trap resets the show, which hears `on_reload` and not `on_rewind`, and what `on_reload` changes in the
state stays changed after a trap. Its one duty is the convention below: `on_reload` loads again every asset id that the
state keeps. Until 2026-12-24 a trap went back exactly, with the state of before loaded again over what `on_reload` did
(ADR 0043, choice 3); the takeover that this needed is gone.

Inside, a build takes over: `Play.taking_over(tick)` before, which calls `Kept.take_over`, and `Play.took_over` after,
which calls `Kept.started`. It takes over only when the call returned and `on_reload` really ran to its end:
`host.Session.starts()` counts that. If `on_reload` traps, the game stays halted with its diagnostic, as with new code, and
the takeover is undone. One that did not take over puts back the keys there were, also when it bound others before it
trapped, and an undone request puts back the keys, the seats and the pause from before it, also when the `on_reload` of
its going back trapped.

`host.Session.instance()` counts instances, and `took_over` notes the one there is. A tick, a request and `enter` check
that the game is still in it; one that is not began some other way, which nothing the runner keeps knows of, and is
refused as `dev.untracked_instance`, a fault of the runner.

Each takeover begins a generation (`p.dvr.build`): the checkpoints from before are of the one before, and going back to
them runs `on_reload` too. An undone request keeps the generation there is: it never goes down. A loop's pass begins at
the checkpoint that `on_reload` made at its start (`Tape.from`), which is of the generation it was made in; in another,
the pass begins there as for new code. After new code or new assets it begins at the start of the recording, which is of
no generation (`NO_GENERATION`), and makes `Tape.from` again.

While it runs, nothing the old build has changes. Every slot nobody changed is offered, and the nth load of a content gets
the nth offered one. A load of a changed content gets a new resource. Releases, `replace_rgba`, the `reload_*` calls and
rebakes of what was there before wait, in order, with copies of their bytes; the call answers `true`. What the new build
made itself changes at once. All releases wait, so a waiting rebake still finds its target.

- **It took over.** What it took is `Held`; what it did not take and nobody changed is `Free` for the next loads, in later
  ticks too; what was changed, and what it let go of, is released. The record knows all of that at once; only the renderer's
  part is left, in `Kept.due`, which `settle` does before anything else the game asks of `Memory`, in `swap_assets`,
  after each commit in `Play.frame`, and once a frame. So another takeover may begin before it ran, and nothing is lost.
- **It failed.** Everything it made is released, what waited is dropped, and the record, ticks included, and the frame to
  show again are as they were.

A waiting change that the renderer refuses after all had answered `true`. Staging it at once and swapping it in at the
commit would take a second form of every reload in the renderer; instead the refusal is loud: `memory.change_refused`,
beside the renderer's own diagnostic, and the stale bar until the next save that works. The record counts the thing as
changed, so it is not handed out to another build.

Targets are drawn into, so a build that takes over gets new ones, and those of the last go when it took over. A baked
picture is the nth of its size and gets the new picture then. The first `poll` of a build that takes over starts its first
tick: what it loads after that is known by that tick.

### 4. Going back in the same instance
**Rule: inside one instance an id is never handed out a second time. After the game goes back, every load makes a new
resource, and nothing that exists is freed or destroyed except by the game's own release. Free slots exist only after a
takeover, for an instance whose show is new.**

Nothing can tell who still has what a later tick took: the show, a checkpoint, or nobody. So it stays. That is growth: a
loop whose ticks load and do not release grows with each pass. `Kept.go_back(t, loads)` counts what was taken after the
checkpoint, once each, in `undone` and `undone_bytes`: what ticks after t took, and what was taken at t itself after the
checkpoint was made. A tick number cannot tell the second, so `Kept.loads` counts every load and never goes back, each slot
has its number (`nth`), and each checkpoint has the count there was (`Keyframe.loads`; `Tape.from` is a `Keyframe` too). Past `UNDONE_LOADS` (256) or `UNDONE_BYTES` (64 MiB), the next time the game goes
back (a loop starting again, the timeline, an undo) it goes into a new instance instead, as for new code: `on_reload`
runs, with a new show, and what it does not take is free for the loads after it. A loop then begins its pass in a new show,
which hears `on_reload` and not `on_rewind`, and is compared with what was recorded as every pass is. The game's own
loads in the passes after take what is free, so the memory stays near what one pass left past the limit.

### 5. Files that change
An edited file reaches every id made of it whose content is not the new one yet, whoever holds it. Of a pair, each half
goes alone, and only where the game did not change that half. All are shown first. When the engine refuses one, those
already shown get the old bytes back; one that cannot (the old bytes are not at hand, or are refused too) moves to the new
content in the record, so that the next edit, or the one that undoes this, reaches it. Only after all succeeded do the
lists move to the new content, in the order they were loaded.

### 6. Materials and kept sets
Each slot has a `serial`. A material or kept set remembers the serials of what it names. One is handed out again only if
all of those are there under the same serial; else it is released, and the renderer makes it anew, and tells what is
wrong. At the end of a takeover, free ones that are no longer whole are released.

### 7. Sounds and cursors stay shared
The shipped mixer gives the same id to the same bytes (ADR 0016), and the shipped window to the same cursor pixels. They
stay in `Kept.shared`, and `unload_sound` ends a sound for everyone.

### 8. Inspection
`Kept.memory()` gives a `runner.MemoryView`: contents, loaded, held, free, changed, undone, undone_bytes, shared. It is
`memory` in `.sausage/dev/state.json`.

**Amended 2026-12-25.** Until then only the tick number decided, and what was loaded at the very tick that a loop starts
over at was never counted: by `on_rewind`, or by a request that every pass makes again before its first tick. Each pass left
it on the GPU, and no limit was ever reached. On the timeline the same happened with `on_rewind` at a checkpoint. It was so
for every kind with an id for each load: pictures, targets and baked pictures, meshes, surfaces and pairs, materials, text and
UI effects, poses and kept sets. Sounds and cursors are shared by content (section 7) and streams go back with the mixer's
snapshot, so they had no such hole. What `on_reload` loads at that tick is behind the checkpoint, and is not counted.

## Consequences
- In one build, dev behaves as the shipped game does for meshes, pictures, surfaces and pairs, materials, text and UI
  effects, poses and kept sets. A build that asks for the same again gets the same ids and loads nothing, and so do the
  ticks after it. What the game changed is loaded anew once, and the changed one goes.
- Going back costs memory until the limit, and a pass of a loop gets other ids than the one before for what its ticks
  load: a state that keeps such ids differs from the recording there. When unsure, the runner keeps a thing alive.
- **Convention:** `on_reload` asks again for every render id the state keeps. An id kept in `GameState` across a takeover
  and not asked for again is `Free` afterwards, and a later load may get it. The show is new, so it cannot keep any.
- **Releases are not undone by going back.** A state that held an id at tick t and released it later holds a dead id
  after going back to t; the replayed release is refused and told. Changes made with `replace_rgba` stay too, until the
  replayed tick makes them again.
- A waiting change answers `true` before the renderer sees it; a refusal is told loudly when the build took over. A target
  drawn into after it was baked, in the same takeover, gives the baked picture of the later drawing.
- An `on_reload` that polls input starts its first tick early.
- After a trap the state is what `on_reload` made of the last good one, and the show is new. A game that keeps an id in its
  state and does not ask for it again in `on_reload` holds a dead or reused id after a trap, as after new code.
- `runner_tests`, `memory_tests`, `takeover_tests` (a test for each finding of the first two reviews), `dvr_tests` and
  `request_tests` (a loop past the limit, keys after a trap in `start_again`, a trapped request in a game without a show),
  `instance_tests` (the third review: a trapped request and a trapped tick of a game with a show that holds a changed
  picture in its state, requests done again that trap, a loop after the timeline went into other instances, keys after an
  undone step, the generation after an undone request, a tick in an instance the runner did not see begin),
  `play_tests` (the fourth review, and a random walk through `Play` itself) and `memory_model_tests` prove it. The walk
  drives tex.c, a game that keeps the ids of pictures in its state, with and without a show, through ticks that load,
  change, release and trap, requests and steps that trap, loops, the timeline, saved assets, new code and limits on both
  sides; after each step every id in the state must be live with the size the state thinks, what is held must stay within
  its holders and what was undone, the GPU must have what the record has, the instance must be the one the runner saw
  begin, no checkpoint may be of a later generation, no rumble may be left, and an undone request must leave the keys and
  the pause as they were. Its run in the tests has 3 seeds of 200 steps; by hand it ran 60 seeds of 1500 steps with a show
  and without (34832 traps, 67064 generations, 10676 loops, 16170 visits of the timeline). The model holds the show, the state and each checkpoint's state, and checks that nothing
  is handed out twice in an instance, that each holder sees what it should, that a material names its picture, that the
  GPU has exactly what the model knows is alive, that the record counts what the model counts, and that what is alive stays
  within the most there ever were of holders and of loads after checkpoints gone back to, those at the checkpoint's own tick
  among them. It traps live and as ticks run again,
  and goes back to checkpoints of generations before. Its run in the tests has 8 seeds of 400 steps; by hand it ran 28
  seeds of 3000 steps, also after this rule (5117 traps, 11440 checkpoints of generations before).
