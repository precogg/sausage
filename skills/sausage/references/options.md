# Options and the Save

An option is a field of `Options` in game/src/state.blood. The menu, the text on the disk and the reading of it come from that. What stands above it with /// is its help in the menu.

  pub struct Options {
  @options.Schema(min: 0, max: 100, step: 10, unit: "%")
  pub rumble: u32 = 100u32
  @options.Schema(label: "Fewer Flashes")
  pub fewer_flashes: bool = false

- A field is a bool, a whole number or a fraction with min and max (min_text: "0.5" for a fraction), an enum, a key (options.Binding), or a struct of these. Your own enums and structs derive the same as Options, options.Schema too:

  @derive(Copy, Eq, options.Schema, std.Json, core.HotState)
  pub enum Pace { Stroll, Walk, Run }

- Read it where it counts: show.options.live.game.rumble. The volumes and the like are in show.options.live.audio, access, video and input. `SHOWN` in menu.blood says which pages the menu has.
- An option that changes the rules goes into the round when that begins, in GameState.act, as the rules do not see the show. A rule cannot name packages/options, so give sim/ an enum of its own and turn one into the other.
- They are kept already: GameState.options is their text, and app/src/keep.blood writes it when it differs. `sausage dev` has no files of the player's: there they last as long as it runs.
- What a player reached goes into `Record`, with a default for each field: `sausage guide spine`.
