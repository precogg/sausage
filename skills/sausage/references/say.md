# Tell the Player, and Point at It: sausage say

  sausage say "It clips the wall here" --at 23410 --arrow 0.61,0.40,0.55,0.48 --label 0.61,0.38,"inside the wall"
  sausage say "Is the jump better now?" --wait
  sausage say --wait 7f3a-12      Go on waiting for the reply to that message
  sausage say --clear 7f3a-12     Take it back; --clear --all takes back all

The words appear in the bar of `sausage dev`. They stop nothing and cover nothing. `Show me` (F3) holds the game, goes to the tick and shows the drawing; `Reply` lets the player type an answer, and the × puts the message away. To have something played for you, use `sausage ask` instead: `sausage guide ask`.

- It prints the id of the message at once. --wait then prints the reply, or ends after 100 s (--timeout SECONDS) with exit code 4. The message stays, and a late reply is kept: --wait ID gets it, also after `sausage dev` started again. The number of the id is enough while the same `sausage dev` runs. Without an id it is the one open message, and with several open it is say.which.
- Exit code 1 with say.dismissed: the player put it away. Go on without a reply, and do not say the same again.
- --at TICK is a tick that is still kept, as `sausage dvr state` and trace.jsonl name them. A drawing without it belongs to the tick that is on the screen as the message comes in, and --json tells which: ok, id, tick, shown, and with --wait reply and reply_tick. Words alone belong to no tick.
- `shown` is bar, or line when the deck is collapsed, or off. In the last two nobody has read it yet.
- When the player goes back and plays that moment another way, `Show me` says `Played over`, and the drawing is not shown on what is there instead.

Places are parts of the game's picture, from 0 to 1, from its upper left. With --in 1280x720 they are pixels of a picture that large, such as `sausage look` makes and `sausage frame` counts in:
  --arrow X,Y,X,Y      from where to where
  --ring X,Y,RADIUS    the radius as a part of the height
  --box X,Y,W,H        or --bbox LEFT,TOP,RIGHT,BOTTOM, as `sausage frame` prints them
  --pen X,Y,X,Y,...    a line through these points
  --label X,Y,TEXT     all after the second comma is text, 80 characters of it at most
  --marks FILE         a JSON list of the same: [{"arrow":[0.6,0.4,0.5,0.5]},{"label":[0.6,0.38,"inside the wall"]}]
Give each as often as you like, 64 marks and 2048 points in all.

- Look at your own drawing before you count on it: `sausage look --window` has the deck and what it shows.
- One short sentence, 400 characters at most. It is plain text: nothing in it is run or opened.
- It needs `sausage dev` with a window (say.no_window). If none runs, ask the user to start it.
