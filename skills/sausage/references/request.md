# Steer the Running Game: sausage request

A game may take requests in its own words while `sausage dev` plays it: put it somewhere, change what is there, tell what it has. To only read its state, use `sausage dvr state` (topic dvr), which needs nothing of the game. Name one function under [targets] in sausage.toml:

  request = "game.on_request"     # or just "on_request"

  pub fn on_request(mut s: sim.GameState, body: str) -> str fails { core.Diagnostic }

`body` is the JSON that was sent, and what it returns is the reply, as JSON. The schema is the game's; the engine only carries it. The function gets only what can be put back: the state, platform.Physics, platform.Assets to read, and platform.Telemetry. Not the show, the renderer, sound or the desktop: those follow the state at the next tick or draw. Refuse with a core.Diagnostic that names the field and the fix.

  sausage request '{"go": "menu"}'        Between two ticks; prints the reply, then its id and tick
  sausage request inspect all            Words that are not JSON arrive as one JSON string
  sausage request --hold [JSON]          Stand still first, and stay; the game is still drawn
  sausage request --step 2 [--look]      Two ticks on while held, nothing pressed; --look [FILE.png] saves the frame after it
  sausage request --resume               Go on
  sausage request --outcome ID           Wait for the reply to one that timed out; --look FILE.png puts its picture there

- One request at a time, start to finish: hold, body, steps, resume, a frame drawn, the picture, the reply. No other tick runs in between, so the tick, the state, state.json and the picture are of one moment. What was sent before it is done first, also record, play and stop; what comes after it waits for the next frame.
- All or nothing: if the function refuses or traps, or a step traps, the state, the physics, the mixer, the DVR, a recording and the hold are as before, and the reply says undone. A trap in a step still leaves its folder in .sausage/dev/crashes.
- Exit codes: 0 reply, 1 refused, 2 wrong words, 4 no reply in time (--timeout SECONDS). A request nothing took in time is withdrawn and will not happen. One that was taken may still: the message names its id for --outcome. Do not send it again. Without a sign of `sausage dev` for ten seconds, one nobody took is withdrawn (loop.nobody_plays); one that was taken is waited for until --timeout.
- An edit is a request after which the state or the physics bodies differ. It is kept by the DVR and by a recording, and made again when they go through that tick, so replays stay true. A question that changes neither is not kept. Telemetry the function tells is not made again. An edit while held in the past goes on from there: what came after is forgotten, in the DVR and the recording.
- An edit between tick N and N+1 belongs to tick N, in the DVR and in a recording, and replays make it there. An edit in the past that begins a recording again begins it before the edit.
- A loop refuses edits and steps (request.looping): stop it, or edit while recording.
- One `sausage dev` in a project takes requests (.sausage/dev/requests.lock). A second one plays without them and says so (dev.requests_taken); it takes them over when the first ends, also when it was killed: the lock is the operating system's, and goes with the process.
- A new build keeps a held game where it is; the next request meets the new code.
- Without the function: request.no_handler, with the line to add. Hold and step need none.
- `sausage --json request ...` prints one object: ok, request, tick, held, edited, undone, reply or diagnostic, picture.
- A body has at most 64 kB. Nothing of this is in the program that ships.
