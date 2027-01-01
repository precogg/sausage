# Play Without a Window, and Look

For an agent or a build server. Nobody has to sit there:

  SDL_AUDIO_DRIVER=dummy sausage dev --headless &     Plays; every saved edit reloads
  sausage pad plug 1                                  A pad that is not there takes the first free seat
  sausage pad tap 1 south                             Presses and lets go: south confirms and jumps, east goes back, start pauses
  sausage pad hold 1 move-up move-right               Until the next hold; `sausage pad hold 1` lets go
  sausage look                                        A picture of now, in .sausage/dev/look.png, and a warning of what flickers (--fights marks it)
  sausage dvr state round.score                       One value of the state; without a path all of it
  sausage dev --stop                                  Ends it, and not the one of another project as pkill does

Wait a moment after a tap before you ask, as a press counts in a tick: sleep 0.2.

A moment in twelve pictures:

  sausage loop record                                 Then hold and tap
  sausage loop play                                   Repeats what was recorded
  sausage loop wait                                   One pass, then .sausage/dev/filmstrip.png and trace.jsonl. After an edit: before and after
  sausage loop stop

A take that stays as a test:

  sausage dvr export --last 5 --name jump             What was just played, in .sausage/dev/takes/jump
  sausage loop run jump --out tests/takes/jump        Plays it from what on_reload leaves, and keeps that
  sausage loop run tests/takes/jump                   After each change. Exit code 1 and the first field that differs

- A wrong name of a button lists all of them. `sausage pad` alone says who sits where.
- The state has to be at the start of what you want to see, such as in a round: tap through the menus, or give the game an on_request (`sausage guide request`).
- Only one `sausage dev` of a project is steered. If one says dev.requests_taken, another still runs: `sausage dev --stop` ends that.
