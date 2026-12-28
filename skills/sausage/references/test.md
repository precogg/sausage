# Tests

  sausage test                     All of them; assets are cooked first
  sausage test -k jump             Those with this in their name
  sausage test --max-allocs 0      And then no tick of the game may take heap

- Rules: sim/src/*_tests.blood. No devices, so a test is a Round, some wishes and what is true after them:

  let r = Round { left: time.SimTime.ms(1000i64) }
  let facts = run(mut r, Wish { x: 0.5f32 }, 120)
  assert r.taken == 1u32 && facts[0] is .Took { count: 1u32, .. }

- The whole game: tests/src/play_tests.blood. Its Desk has the state and the show, `tap` presses a button of the menus and `play` is one tick with a picture, on faked devices. Copy one of its tests:

  game.on_reload(mut d.s, mut d.show)
  tap(mut d, platform.UI_CONFIRM)
  play(mut d, platform.SeatInput { buttons: platform.BTN_SOUTH })
  assert d.s.events.told() == 1u64 && heard(d) == 1

- `heard` counts sounds. view.last_error(), files.last_error(), show.problems and view.ctx.faults say what the devices did not like: assert that they are empty.
- What somebody really played: a take, `sausage guide play`.
- A picture of the program that ships: `sausage guide ship`.
