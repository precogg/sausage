# Let the Player Show You: sausage ask

Do not write a script that plays the game into some situation. A person with a gamepad does it in seconds:

  sausage ask "Run at the crate and jump late, so that you hit its edge"

A row in the game shows your words. The player records, looks at it, records again if it was not right, and sends it. Or it has just happened: F6 sends the last 10 seconds at once, or as many of them as can run again. You get what they pressed and when, the state at the start and end, and a folder:
  trace.jsonl   the state every 0.1 s, one JSON object per line: at (ticks, 60 per second) and state
  filmstrip.png 12 moments of it in one picture; pictures/ has each alone, named by its tick
  take.json     the exact start and input

The moment then repeats in the game, from the same state with the same input. Work like this:
  1. Look at filmstrip.png and read trace.jsonl to see what goes wrong.
  2. Edit the code. It reloads by itself.
  3. sausage loop wait     Waits for your edit to build and the moment to end, and tells the new end, or the compiler's words, or the trap.
                           The end is short: what is long is only named. --find WORDS shows the values whose path has the words, --json has the whole state.
                           .sausage/dev/trace.jsonl has the new states, to compare with the take's.
                           .sausage/dev/filmstrip.png has the recording above and your code below, and the command says from when on they differ.
  4. Repeat. The player watches it change. sausage loop stop gives the game back.

- `sausage look` shows the game as it is now. Use it to check a color, a menu or a camera; no recording needed.
- No picture shows that something flickers. So `look`, `request --look` and `loop wait` also look for surfaces that lie in one plane, and warn with render.z_fight: which files, where in the picture, the world and the mesh, and how far to move one. With --json they are in `fights`. `sausage dev` warns of them too, two seconds after new code or files. `sausage look --fights` saves .sausage/dev/fights.png, grey with those places in magenta. Mend each one: it costs the player a flicker on every move of the camera.
- Ask for one short thing, say where to start, and say what you want to see.
- It waits 100 s (--timeout SECONDS), then exits with 4. The row stays: sausage ask --wait goes on waiting, --cancel withdraws it.
- The player may skip it (ask.refused). Do not ask the same again.
- sausage loop play FOLDER brings a take back later, also after a restart.
- It needs `sausage dev` with a window. If none runs, ask the user to start it.
