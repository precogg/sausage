# Optional Packs That Come Later

For a web build, game.json lists startup packs and optional downloads separately. Publish both sets under packs/ with the manifest.

A pack with install = "optional" (`sausage guide packs`) need not be there when the game is installed. The game can offer it, and get it while it runs. Until then its files say so: platform.Assets.stat(name).availability is .Unavailable, with the pack in pack_id.

What a store or an installer puts beside the program is found there; Steam is at the end of this topic. For all else a player has a folder of their own, packs/ beside mods/, as nothing may be written beside a program that was installed. app/ of a new game names it, and each start takes what is there. A game made before has this line without its second argument:

  let files = assets.Session.open_own(start.mods(folders), start.later_packs(folders))?

Without the second argument a game looks for none there, and a game that has no optional pack looks nowhere either way.

packages/content brings packs into that folder. It has no network: LocalDelivery copies them from another folder, such as a stick. Put content among the deps of app/, and start its thread beside the loop of the game:

  let delivery = content.LocalDelivery.open(files, "store", "later")?
  defer { if !delivery.close() { std.sys.Stdio.eprintln("the thread was left alone") } }
  delivery.start()?
  provide { content.Local(delivery.handle) } {
  content.Delivery.request_pack("hats", content.NOW)?

Then once a frame, between two frames and never in a tick, take what came. `loader` is the sdl3.Loader. When there are other files, run on_reload as after a saved file, and give an assets.AssetStore the new list with set_catalog(files.files()):

  if delivery.tend(files) && loader.follow(files)

- The frame in which a game takes a pack is longer, by about 3 ms when it has 2,000 files with it and by 30 ms with 11,000. tend says true once for each arrival; a game with many files keeps that in a variable, and calls follow when a long frame does not show, such as behind a menu.
- The first folder is where the packs come from, under the names that `sausage build` gave them (hats.patty). The second is start.later_packs(folders).folder.
- start needs `provide { std.sys.Threads.Live }` in main. A program without threads takes delivery.worker() and calls its step. The layers of std.sys.Fs and std.sys.Clock around start may have no state, as the thread can outlive them.
- close waits up to 2 seconds. It is false when the thread did not end by then, as its drive does not answer: the thread is left alone, the game can end, and nothing is lost.
- The service content.Delivery is for app/: request_pack(id, priority) with LATER, SOON or NOW, cancel_pack(id), pack_state(id), packs() for a menu, owner_of(name) for the pack that has an asset, and poll(mut events) for what changed. pack_state and poll take no heap and never wait for the disk. `sausage dev` has no app/, so game/ does not ask it: put the player's wish into the state, and let app/ read it after the tick.
- A pack is Unknown (the game has none of that name), NotOwned, Available, NeedsUpdate, Queued, Downloading with done and total, Stalled with a reason, Corrupt, Arrived (checked, and not taken yet) or Resident. packs() has `problem` with it, for a log.
- An optional pack of another build of the game, or one without its patch, stops nothing, beside the program or in the player's folder. Its files count as not there, the state is NeedsUpdate, and files.pack_problems() has content.build_mismatch or content.missing_pack once, with the pack and what was expected. A store may bring a game and its packs one after the other, so a start in between is normal. When the right pack or the patch comes, it is taken like any other. A pack that the game cannot do without still stops the start.
- All of a pack is compared with what the program knows of it before the game sees any of it. One that is cut, damaged, changed by hand or not what its name says is thrown away. After three damaged ones it is Corrupt until it is asked for again.
- Stalled goes on by itself once it can: NoSpace, NoPermission, OtherCopy (another copy of the game is at it), SourceGone, Disk, or Paused. The worker looks again after 2 seconds, and then less and less often.
- A pack that needs another one, or has a patch, brings that along, and the game gets them together.
- What was asked for is forgotten when the game ends. Ask again at the next start.
- Nothing that is wrong with such a pack ends the game: files.pack_problems() has it, and take_pack_problems() what is new.
- An assets.AssetStore waits for a file of a pack that is not there: its batch is .Waiting, waits_for(batch) names the packs, and it goes on by itself once they came. go_without(batch) ends that, with stand-ins. A transition ends when its batch waits, and the old scene stays.
- Online: a pack with rules changes what the game plays by. Call files.hold_sim(true) while others are in the game and files.hold_sim(false) after that, and it waits for the end: held_packs() names it. Without that the session ends with netcode.files_changed. What [content] cosmetic_only names comes at any time.
- `sausage dev --simulate-missing hats` plays without a pack, and hats:20 lets it come after 20 seconds, as a saved file does. Commas go between several. Going back in time ends there (dvr.other_packs), and a take that was played with other packs is refused (loop.other_packs).
- Tests: provide { content.DeliveryProbe(box) } plays any state to a menu. content_dev.SmallGame makes a game with packs, and content_dev.ContentChaos is a disk that is full, cut or wrong when you say so. Both are for test_deps only; `sausage build` refuses to ship them.
- See docs/decisions/0089 in the engine.

## From Steam

A pack can be a DLC, and a player can choose mods in the Workshop. Say in sausage.toml which app id a pack has. A patch comes with its pack:

  [steam.packs]
  hats = { dlc_app_id = 5010 }

In Steamworks, give each DLC a depot with its file of build/<game>.packs/, such as hats.patty, and its patches if it has any, at that same path beside the program. Leave them out of the depot of the game itself. That Steam puts it there is all that a start needs. To ask for it while the game runs, app/ needs content and steam (allow_ffi) among its deps, and this layer, which joins the two:

  /// Steam's DLC and Workshop, in the words of packages/content.
  priv layer SteamShop(shop: steam.Content): content.Store needs { steam.Raw } {
      fn off() -> content.StoreOff { let why = shop.why(); content.StoreOff { packs: why.dlc.clone(), mods: why.workshop.clone() } }
      fn packs(mut all: [content.StorePack]) {
          let dlcs = [steam.Dlc {}; 32]
          for i in 0..all.len() { dlcs[i].app = all[i].id.to_u32() }
          shop.dlcs(mut dlcs[0..all.len()])
          for i in 0..all.len() { let d = dlcs[i]; all[i] = content.StorePack { id: all[i].id, owned: d.owned, installed: d.installed, downloading: d.downloading, done: d.done, total: d.total } }
      }
      fn install_pack(id: u64) -> bool { shop.install(id.to_u32()) }
      fn mods(mut out: [content.StoreMod]) -> u32 {
          let items = [steam.Item {}; 256]
          let n = shop.items(mut items)
          for i in 0..std.num.min(n.to_u64(), out.len()) { let m = items[i]; out[i] = content.StoreMod { id: m.id, ready: m.ready(), behind: m.behind(), busy: m.busy(), stamp: m.stamp.to_u64(), done: m.done, total: m.total } }
          n
      }
      fn mod_folder(id: u64) -> str { shop.folder(id) }
      fn fetch_mod(id: u64) -> bool { shop.download(id) }
      fn news() -> content.StoreNews {
          match shop.next() {
              .None => .None,
              .Dlc { .. } => .Packs,
              .Item { .. } | .Subscriptions => .Mods,
              .Result { id, code } => if code == 1i32 { .Mods } else { .ModFailed { id, code } },
              .LookAgain => .All,
          }
      }
  }

Steam's session is open first (`sausage guide steam`). Without one take steam.Content {}: nothing is owned then, and the view says why. Mods that were copied before are there from the first frame on, so the files open with them:

  let from_shop = content.with_workshop(start.mods(folders))
  let files = assets.Session.open_own(from_shop, start.later_packs(folders))?

Then, where the game has its loop:

  provide { SteamShop(from_steam) } {
  let shop = content.Shop.open(files, from_shop.folder)?
  defer { if !shop.close() { std.sys.Stdio.eprintln("the thread was left alone") } }
  shop.start()?
  provide { content.Bought(shop.handle) } {

And once a frame, between two frames:

  if shop.tend(files) && loader.follow(files)

- content.Delivery is the same as for LocalDelivery. A pack is Available when the player owns it, and request_pack asks Steam to install it. Steam may wait with a download while a game runs: after 10 seconds without a byte it is Stalled(Paused). cancel_pack fails, and caps() says so: a download is given up in Steam.
- Corrupt with content.not_as_bought: Steam says that the DLC is installed, but the file beside the program is missing or cannot be used. NeedsUpdate: the file is there, but of another build of the game, or without its patch. Steam may still be updating it; the game looks again by itself, and asks Steam for nothing. When it stays like that, upload the DLC's depot together with the game's.
- Mods need enabled = true under [content.mods] (`sausage guide mods`). An item of the Workshop has exactly one file, the .patty of `sausage pack`. The game never reads it where Steam has it, as Steam writes over it: a thread copies it into workshop/ in the folder of mods, looks at all of the copy, and then it is a mod like any other, with the same checks. A new version that is damaged, or that the rules of the game refuse, never replaces the last good one: that plays on, also at the next start, and files.take_mod_problems() says once why.
- A mod or a pack with rules waits while files.hold_sim(true).
- What Steam has and what became of it: shop.view().format() and session.content().view().format(), and both as JSON.
- Another store: write a layer of content.Store for it. Tests: provide { content.StoreProbe(box) } plays a store that says what you tell it.
- The engine does not make or upload items. Do that with Steam's own tools.
