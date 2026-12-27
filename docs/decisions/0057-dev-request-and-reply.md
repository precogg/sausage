# ADR 0057: Requests to the Running Game, in the Project's Own Words

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0008](0008-build-run-dev.md), [ADR 0010](0010-record-and-loop.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md)
- **Builds on:** [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0042](0042-game-dev-commands-and-domain-tape-records.md)

## Context
An agent could watch the game that `sausage dev` plays (`state.json`, `sausage look`), record it and ask a person to play it, but not steer it. To put a game at a given moment (a menu with two picks made, a held kickoff, a ball on the right hash), a project had to write a separate program with its own copy of the game. That program cannot reach the window, the physics world or the state that is playing. Writing to `state.json` changes nothing.

What a game needs is a way to give it a structured command between two ticks, also while it stands still, and to get a reply that says which request it answers, at which tick, and what went wrong. A refused command must leave the game playable. The picture must show the state that was acknowledged, and replays must stay true. The words of the command belong to the project. The engine only carries them.

## Decision

### 1. The game names one function
```toml
[targets]
request = "game.on_request"   # or "on_request": a function of the game package
```

```blood
pub fn on_request(mut s: sim.GameState, body: str) -> str fails { core.Diagnostic }
```

`body` is JSON text, and the result is the reply as JSON. Text that is not JSON becomes a JSON string. The function gets only what a checkpoint puts back: the state, Physics, Assets to read, and Telemetry. It gets no show, and no Render, Audio, AssetLoader, Window, Haptics or other device. What a request changes there could not be undone when it fails, nor made again by a replay. The show follows the state at the next tick or draw, as after a rewind. The glue test checks that none of these reaches the function. A name that is not `package.function` is `project.bad_value`, with the field.

The generated glue exports `sausage_game_request` only when the manifest names a function. The host looks it up as optional. `HOT_ABI` stays 3, and a library without it is still a game.

### 2. One path: the request file, the runner and the glue
Requests travel the same way as `ask`, `loop` and `look` (ADR 0008): a file of its own in `.sausage/dev/requests` (`<time>-<pid>.json`, written aside and renamed, so callers at the same moment do not replace each other; `sausage dev` takes the oldest and removes only what it took), a line on the runner's stdin, an event on its stdout, and an answer file named by the request's id.

```sh
sausage request '{"go":"menu"}'          # between two ticks; prints the reply, then "request ID, tick N[, held][, edited]"
sausage request --hold [JSON]            # stand still first, and stay
sausage request --step 2 --look [F.png]  # two ticks on while held; a picture of the frame after them
sausage request --resume                 # go on
sausage request --outcome ID [--look FILE.png]   # wait for the reply to a request that timed out; its picture goes there
sausage --json request ...               # {ok, request, tick, held, halted, edited, undone, reply | diagnostic, picture}
```

- Runner: `{"cmd":"request","request":ID,"message":BODY,"hold":"hold"|"resume"|"","step":N,"path":RGBA}`. It does the parts in this order: stand still, hand over the body, step, go on. Then it draws a frame, writes `state.json`, takes the picture, and sends `{"event":"replied","request":ID,"edited":B,"ok":B,"reply":R|"diagnostic":D,"tick":N,"held":B,"halted":B,"undone":B}`.
- **One request at a time, start to finish,** in the order of section 3. The next request waits for the next frame.
- **Lines.** The runner and `sausage dev` read their pipes as bytes and decode whole lines only, so a character split between two reads arrives whole. A line longer than 1 MB on the runner's stdin is dropped (`runner.line_too_long`), and the body limit is checked in the runner too (`request.too_long`). A reply that the game writes on several lines is sent on one.
- `sausage dev` answers only the request with that id, which is the correlation.
- Words that are not JSON become one JSON string (`sausage request inspect all` sends `"inspect all"`). Exit codes are 0 for a reply, 1 for a refusal, 2 for wrong words and 4 for no reply in time (`--timeout`).
- **No reply in time.** If `sausage dev` has not taken the request, `sausage request` removes it and says it will not happen (`request.withdrawn`). If it was taken, it may still happen: the message names its id, and `sausage request --outcome ID` waits for its reply. It is not sent again.
- **Silence.** `sausage request` also watches `state.json`, which the runner writes every second. After ten silent seconds a request that nobody took is withdrawn (`loop.nobody_plays`, with its id: it will not happen). One that was taken is waited for as long as `--timeout` says, and then named as above: a stalled runner may still carry it out.
- **One `sausage dev` takes the requests.** It holds a lock of the operating system (`flock`) on `.sausage/dev/requests.lock`, which the system lets go of when the process ends, however it ends. The file also says its process id, for messages, but the id holds nothing: a file left behind with the id of another program blocks nobody. Another `sausage dev` in the same project plays without requests, says so (`dev.requests_taken`), and does not clear the folders. It tries the lock again every time it looks for requests, so it takes them over once the first has ended. The file is never removed: whoever waits must lock the same file.

### 3. The order of one frame
The runner's frame is one function, `Play.frame` (`packages/runner/src/frame.blood`). `play` only reads stdin, polls the window and keeps time, so tests drive the frame without a process or a clock. In order:

1. **Commands.** It takes the commands that came in, up to and including the first request. The rest wait for the next frames, one request each.
2. **Each command, in its order.** Those that change what goes on are gathered instead of done: `record`, `play`, `stop`, the stop of an `ask`, and the function keys of `key`. The request is kept for step 4.
3. **Transitions.** The window's function keys join them. The controls (F6 to F9, the strip, scrubbing keys), the card's answer and the tape's new mode are carried out. So a `play` sent before a request has started the loop when the request comes, and the loop refuses an edit (`request.looping`).
4. **The request, if there is one:** hold, body, steps, resume (sections 5 and 6). No tick of the clock runs in this frame. A request that was taken always gets one answer: when something before it in the frame fails, such as `play` with nothing recorded, its reply says so with that diagnostic, and nothing of the request was done.
5. **Else the ticks the clock wants,** each as `Play.tick` has it: the input (the tape's when it loops, after a rewind at the end of a pass), the game's tick, the DVR's push of that tick, the edits recorded after that tick, what the tape hears and looks at, the DVR's checkpoint, the loop's picture, and the end of a full recording.
6. **Draw:** the overlay, a checkpoint each second without a DVR, and the game's draw. A trap writes its crash take here.
7. **After it:** present, `state.json`, the replies with their pictures, then what was refused.

So the reply's tick, the state, `state.json` and the picture are of the same moment, after the frame's transitions and before any later command.

### 4. Which history an edit belongs to
An edit made between tick N and tick N+1 belongs to tick N, after the tick's own work. All histories agree on that:

- **DVR:** `{tick: N, body}` with a checkpoint of N taken after the edit. Going through N from an earlier checkpoint makes it again, after N's tick and before anything looks at N.
- **Recording:** `{at: N - start, body}`. A pass makes it after its tick `at`, once the DVR has that tick, so a pass leaves the DVR with the same edit at the same tick. An edit at the very start (`at` 0) is made right after the rewind. When a loop starts over, the DVR forgets the edits it has at the start tick, which the pass makes again, and keeps a new checkpoint of that tick after them: each pass leaves them there once.
- **A recording's start** is the checkpoint taken when it began, before any edit after it. When an edit in the past begins a recording again (the tick lies before the old start), that recording begins with the state before the edit, and the edit is its request at 0. So a loop makes it once. Checkpoints hold the game's own loudness, never the pause's mute: an edit while the game stands still is made with the mixer as loud as the game had it.
- **A crash take** gets the DVR's edits as requests of its tape, at the same ticks.

### 5. A request is all or nothing
`host.Session.request` takes a checkpoint, calls the export, and reads a `core.HotReply` (`ok`, `reply`, `diagnostic`). A refusal, a trap, or a reply it cannot read puts the state and `Outside` (physics, mixer) back to that checkpoint. This also undoes what the function changed before it refused, so a game does not have to validate before it writes. A trap halts the session at that checkpoint, as any trap does, and the caller goes back to it; the runner does at once, as for new code (`Play.ask_game`, [ADR 0071](0071-each-load-its-own-across-reloads.md) section 3), also for a request that a loop or the timeline does again: `on_reload` runs on that state in a new instance with a new show, and what it does stays. So the game does not stop. The diagnostic is the game's own, so the field and the fix are its own. The checkpoint after the call is inside the same attempt, so a state that cannot be saved is undone too.

The runner does the same for the whole request. Before it, it keeps a checkpoint of the tick, the DVR, a recording that is going on, the scrub and hold state, the master gain, the seats and the keys the game bound. The generation of the DVR's checkpoints is not put back: an instance that the request went into stays another one, and going back to the checkpoint of the generation before runs `on_reload` once more. When that `on_reload` traps, the keys, seats, pause and gain go back all the same, the game stays stopped as after new code that traps, and the reply is `request.not_undone`. If any part fails (a hold that cannot be, the function's refusal, a step that traps, the last checkpoint), all of these go back, and the reply says `"undone":true, "edited":false`. A game that was going on goes on, and one that was held stays held at the same tick. A trap in a step still writes its crash take to `.sausage/dev/crashes`, and the diagnostic's path names it. Writing evidence never stops the undo: when the take cannot be written, the request is undone all the same and the message says that no crash take was written. A file the request itself could not write is `request.io_error`, also undone.

### 6. Hold and step are the DVR's pause
Holding is the DVR's pause (ADR 0020). The game stands still at its newest tick, the runner still draws it, and `state.json` still shows it, so inspection and redraw work. Simulation time stops, and so does the presentation time a game keeps in its state. A step to a tick the DVR has replays that tick. A step past the newest tick runs new ticks with nothing pressed and stands still again. A new build keeps a held game at the same tick (ADR 0020), so the next request meets the new code.

### 7. Replays stay true: requests are recorded
After a request, the runner compares the checkpoints before and after it: the state, the bodies, and what the mixer was told without what its clock moved (`print_of`). When they differ, the request was an edit:

- **DVR.** It keeps the request with its tick (`Dvr.note`), together with a checkpoint of that tick taken after the edit. Going through that tick again repeats the request, in scrubbing, in `sausage dvr export` and in crash takes. A checkpoint of that tick already has it. `state.json` counts the requests in `dvr.requests`.
- **Branch.** An edit while held at a past tick goes on from that tick. What came after is forgotten, as with F5 from the past: in the DVR, and in a recording that is going on, whose inputs, recorded moments and requests after that tick are cut too. A tick before the recording started records again from there.
- **Order.** Where an edit goes in each history, and when a replay makes it again, is section 4.
- **Tape.** A recording keeps it as `{at, body}`, and `take.json` has `requests`. Older takes have none. Each pass of the loop makes it again at the same moment, through the newest code. A request the new code refuses leaves that pass as it was and is reported once. A loop refuses a new edit (`request.looping`): it would no longer repeat what was recorded.

A question that changes nothing is not recorded and cuts nothing. A request that changes only physics bodies is an edit. What is not recorded: the show, telemetry the function tells, and anything outside the state and physics. The function cannot reach the rest (section 1).

### 8. Without the function
`sausage request JSON` checks the manifest first and prints `request.no_handler`, with the function's signature for this game's state and the line to add. If the manifest has the line but `sausage dev` has not been restarted, the runner says the same from the missing export. Hold, step, resume and look need no function.

### 9. Nothing ships
The transport is in `cli`, `runner`, `host` and the generated glue, which `check.ship_imports_dev` already keeps out of `app/`. `on_request` is ordinary game code, and the shipped program never calls it. `core.HotReply` and `core.hot_reply` sit next to `hot_save`, in Ring 0, and are as inert without a host.

## Checks
- `packages/observe`: whole lines also when a character is split between two pieces, and lines that are too long are dropped and counted.
- `packages/core`: a reply and a refusal both reach `hot_read` as one piece of JSON.
- `packages/runner` (`request_tests.blood`, against `tests/game.c`):
  - A question is not recorded.
  - An edit is recorded. A refusal and a trap leave the state and the bodies unchanged.
  - An export across the edit keeps it, and played back as a loop it ends where the original did.
  - A recording with an edit ends the same in every pass, and a loop refuses edits.
  - While held, the reply comes after the frame. An edit in the past branches and stays held, steps run new ticks, and going back over them gives the same state.
  - Unknown words are refused, and `resume` goes on.
  - A library without the export says `request.no_handler`, and can still be held and stepped.
  - The DVR's and the tape's bookkeeping, and `as_json`, also of a reply on several lines.
  - All or nothing: an edit with a step that traps is undone, with one crash take, and the game is not held. A hold with a bad body is not held. A held edit in the past with a trapping step stays held at the same tick. A body over 64 kB is refused. A change of bodies alone is an edit.
  - An edit in the past of a recording cuts the recording, and its loop ends the same.
  - A loop makes an edit before it looks at the tick, also at its first tick.
  - One request a frame: a tick in the reply is the tick of the state, and commands after it wait.
  - The frame, driven by the test without a process: a request runs no tick, its reply and `state.json` are of its tick, and the command after it comes in the next frame. A `play` before a held edit starts the loop first, which refuses the edit, and the reply is of the loop's start.
  - After a pass that ends with an edit, back one tick and on again shows the edit (the DVR has it at its own tick).
  - An edit before a recording began records again from the state before it, and the loop makes it once (`{"add":5}` adds 5, not 10).
  - A crash take that cannot be written: the request is undone, and says so.
  - A `play` with nothing recorded before a request in the same frame: the request is answered, with `loop.nothing_recorded`.
  - An edit at the start of a recording, three passes: the DVR has it once at the start tick, and an export from before it has it once.
  - An edit before a recording began, with resume, then a loop and a stop: the master gain is what it was, and the first pass ends the same.
- `packages/cli`: the manifest field and its shorthand, the glue with and without the function, with a show and without any device reaching the function, the words of `sausage request`, the diagnostic without a function, that a reply goes only to the request with its id, that many callers at once each leave a request of their own and are taken in order, that a request without an answer in time is withdrawn when nobody took it and else named, and `--outcome`; ten seconds without `state.json` withdraw a request nobody took and wait the whole `--timeout` for one that was taken (with a clock that moves only while it waits); and the lock: five descriptors of their own (as five processes have) on a file that names a running program, 200 times: one gets it each time.
- `examples/dev_proof -- --request`, headless, on a game made by `sausage new`:
  - Without the function: `request.no_handler`.
  - Hold: the tick stands still. An edit is replied to at that tick.
  - A refusal names its field and fix, and changes nothing, not even what the function changed first.
  - `--step 2 --look` runs two ticks and saves a PNG.
  - After a new build the game is still held with its edits, and the new code replies. Resume goes on.
  - Edits while the game goes on are replied to at their own tick, with different pictures.
  - A refusal inside `--hold --step 2` undoes all of it, and the game is not held.
  - Eight callers at once each get their own reply.

## Limits
- **Holding needs the DVR.** With `--dvr 0` the pause has nothing to stand on: `dvr.empty`.
- **The function cannot reach the show or devices.** A request that should move a camera or play a sound changes the state, and the show follows. Resources are loaded by the show, not the request.
- **Two `sausage dev` in one project still share `state.json`, takes and the build folder.** Only requests have an owner; run a second game from a copy of the project.
- **One body is at most 64 kB.** A larger setup belongs in a file that the game reads.
- **Requests are polled,** every 50 ms by `sausage` and once a frame by the runner, so a reply takes at least that long, and only one request is carried out a frame. A held game still draws every frame.
- **Steps press nothing.** To play through, use `sausage ask` or a recording.
- **Public or joined online matches** are the game's to refuse. The engine has no network in `sausage dev` yet (ADR 0008).
- **Not tried on Windows.** The C loader change is the same `GetProcAddress` lookup as the other exports.
