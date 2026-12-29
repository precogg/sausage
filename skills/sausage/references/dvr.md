# Go Back in Time: F8, F9, F10 and Takes

`sausage dev` always keeps the last 30 seconds, with what happened in them and what they cost.

In the game, by key or by the buttons of the bar below:
- F8 holds it and opens the tape: marks, cues, windows and areas, what each tick cost, and how fast the clocks ran. Click or drag on it, or use Left and Right (60 ticks with Shift), Home and End, to go to any tick; it is shown exactly as it was. - and = zoom. [ and ] mark a part, L runs that part again and again, Space runs from the shown tick on, Enter saves the part as a take, F5 goes on from the tick that is shown, F8 from where the game was.
- While it is held, a game with an inspector can be flown through and its things clicked: `sausage guide inspect`.
- F9 opens the tape while the game plays, and closes it. The bar tells of the tick under the mouse.
- A click on `Frame cost` opens `This frame`: each part of the shown tick with what is usual for it, the gauges, the last lines of the log, and switches for what is measured. The costs are processor time. `render.gpu_submit` hands over the picture of the game and that of the deck together, and `render.ui_overlay` is what preparing the deck took.
- After a crash the tape is open too. `Look 1 s before` goes back that far, and Space runs up to the tick before it.
- F10 shows the state as a tree under the tape, also without the tape: click to fold, or on the field to find paths by words; the wheel scrolls. While the game stands still it lists what differs from the tick before, or from the one where you clicked `Compare with this tick`.
- A click on a value, or on the mark before a row, watches it: it gets a lane on the tape, whose × takes it away. A dot is a value that was read, ten a second while the game plays and one a second before that. Between two dots nobody has looked. Point at the lane to read them. Held at a tick, it has the value of that very tick.
- While it is held, what everybody has chosen that is in force at that tick stands at the right of the tape, whoever chose last first, in a window that is wide enough.

From a terminal:
  sausage dvr state [PATH] [--at TICK]          The state, or one path such as actors[3].pos, now or after a kept tick. --find WORDS searches paths, --depth N unfolds, --most N rows; --json has the whole value
  sausage dvr diff [FROM [TO]] [--last SECONDS] [--find WORDS]   The fields that differ between two kept ticks, with both values; alone, what the last tick did. Exit code 0 also when they differ
  sausage dvr timeline --actor 7 --at 412       What was in force after that tick: what the actor chose, when, why and about whom. Or --tag decision --last 5 for all that was chosen; --kind, --from, --to, --most N
  sausage dvr world [--select ID]               What a held game says is in its world, and all about one thing; needs an inspector (`sausage guide inspect`)
  sausage dvr look [OUT.png] [--cam EX,EY,EZ,TX,TY,TZ] [--fov D] [--frame ID]   A picture of the held world from any side, while the window keeps its own camera
  sausage dvr branch                            Play on from the tick that is shown, as F5 does
  sausage dvr export --last 5 --name fall       The last 5 seconds, or --from TICK --to TICK, in .sausage/dev/takes/fall
  sausage tape timeline DIR [--json]            Clocks, windows, cues, areas and marks, over the ticks
  sausage tape timeline DIR --diff DIR2         The first place where they differ, and exit code 1
  sausage tape timeline DIR --kind event --tag ai --actor 7 --from 100 --to 200   The records that fit all of these, one a line; with --json one array of them. --at TICK as above
  sausage tape perf DIR [--json] [--tick N]     p50 to max of all that was measured and the slowest ticks, or one tick in full
  sausage tape video DIR [OUT.mp4] [--fps 60] [--width W --height H] [--silent]   Render a take headlessly to video (needs ffmpeg)
  sausage loop run TAKE [--out DIR] [--json]    Play a take with the code there is now, without a window, GPU or sound, and compare every tick with the recording. Exit code 1 when it goes another way, 4 when it traps
  sausage tape diff A B [--json]                The first tick and field in which two takes differ, with both values, and exit code 1
  sausage test --max-allocs N [--take TAKE] [--warmup TICKS]   After the tests, no tick of the game may allocate more than N times on the heap; the first 60 do not count
  sausage perf enable physics,32=ai             Also: disable CHANNELS, and hud compact|expanded|off for the tape, the tape with `This frame`, or neither
  sausage dev --perf=frame,sim --dvr 60         Channels are frame, sim, physics, render, audio, vfx, allocs, net, and 32 to 63 for a game

Reading a state changes nothing: the game goes on as if nobody had looked. A tick from before a reload, from before assets were loaded, or after a tick that heard something over a link and did not keep it (`sausage guide net`), may be refused (dvr.not_repeatable); the refusal names one that can be read.

A take has take.json for `sausage loop play DIR`, trace.jsonl with the states, timeline.jsonl, perf.jsonl, logs.jsonl and perf_summary.json. ticks.bin is there too when the game kept what it was given from outside (platform.Keeper, `sausage guide net`). timeline.jsonl is the same for the same input on any machine. A trap saves one in .sausage/dev/crashes/tick_<T>, with crash.json.

A take is a test. Keep one with `sausage loop run TAKE --out tests/takes/jump`, which starts it with what on_reload leaves, and run `sausage loop run tests/takes/jump` after each change. It names the first tick and field that went another way, such as actors[3].pos.x, and the first decision that did. If you meant the change, take the pass in .sausage/dev/replay as the new recording. on_reload must keep the bodies that are still the same: removed and added again they get other ids, and physics goes another way from the first tick on. states.jsonl of a take has the state after every tick, trace.jsonl after every sixth.

Tell of things in tick, with Telemetry from the package platform: observe.mark("landed"), observe.cue(name, owner), observe.window(name, owner, true), observe.area(name, owner, true), observe.clock(name, 0.3f32, 0u32).

When somebody chooses, say who, what, why and about whom: if a.mode.go(.Pursue) { observe.decide(observe.Decision { actor: 7u32, choice: "pursue", reason: "it is nearest", target: .Some(4u32) }) }. Tell it once, when it changes: it is in force until that actor decides again. Give `part` when an actor has several things that decide, such as its legs and its aim. Rules in sim/ cannot tell: they keep a time.Machine, and game/ looks at changed() after them, as `trace` in show.blood does. observe.decide_among(d, [observe.Scored { choice: "hold", score: 0.42f32 }, ...]) also says what else there was. It costs no heap with names from your code; a text that a number is put into does, so leave numbers to the scores. What is wrong with one, such as no choice, is said where it is read. In Blood: observe.Decision.of(record).

For your own tools, tell what each actor does with observe.event("ai", id, "state=pursue target=4"): a tag, a number (0 for the whole game) and any text, 220 bytes of it at least. It costs no heap. 96 events fit in a tick; what does not fit is counted in a mark `lost N lines`. On the tape they are a row of their own, as high as there were events in the tick, and the bar names the first of the tick under the mouse. When more came than are kept, the row says how many are lost and up to which tick. To read them in Blood, also in a game that plays its takes back: let t = observe.TimelineIndex.read(text_of_timeline_jsonl)?, then t.between(from, to), t.of_actor(7u32, from, to), or t.latest("ai", 7u32, tick) for the place in t.records of what it was doing then.

In app/ and tests/ they go to platform.TelemetryNoop. To keep the last 512 lines of a shipped game instead, provide observe.Flight(box) over a std.hot box with an observe.FlightRecorder, and call its dump(folder, why) when the game fails.
