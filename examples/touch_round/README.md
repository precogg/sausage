# touch_round

A small round for fingers: a button of a `ui` view starts it, the stick on the glass walks to the fence, the button beside it jumps over, and a tap on the world rings the bell. There is no touch screen needed: `sausage touch` is one.

```sh
cd examples/touch_round
../../build/sausage dev                     # in another terminal
../../build/sausage touch show              # whose each finger is, drawn over the game, and what there is to press
../../build/sausage touch down 1 640 360    # finger 1 is down at 640, 360: view 1, on START
../../build/sausage touch up 1
../../build/sausage touch play round.touch.json   # the same, and the rest of the round, in a window of 1280 by 720
```

[`game.blood`](game/src/game.blood) ends its tick with the three calls that tell `sausage dev` of its fingers. `bun test ./tools/touch_round.test.ts` plays a whole round step by step, and reads the owner of each finger from `state.json` ([ADR 0122](../../docs/decisions/0122-touch-input.md), slice 5). How a game with menus, options and a shipped window uses fingers is not shown here.
