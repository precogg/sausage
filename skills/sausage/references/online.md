# An Online Game Under `sausage dev`

One player hosts and runs the rules; the others send what they press, and draw what the host tells them. Under `sausage dev` the players stay together while you edit, look at a trap, loop, or go back in time. `sausage guide net` has the parts one by one.

## Browser rendezvous

Each game runs its own signaling server and relay. Start the Bun server in the engine directory with `bun tools/rendezvous.ts --origins https://game.example`. Proxy wss://signal.example/v1/ws to 127.0.0.1:8787 and check /v1/health. Set ALLOWED_ORIGINS to a comma-separated allowlist if you omit --origins. Per-IP limits cover connections, messages and room guesses. Use --client-ip-header only behind a trusted proxy that overwrites that header and blocks direct access. Rooms live in memory until they expire, the host leaves or the service restarts.

For coturn, set TURN_URLS to the relay URLs and TURN_SECRET to its static-auth-secret in the server environment. Keep this secret out of builds and logs. The server signs short-lived credentials with HMAC. TURN_TTL_S defaults to 300. With --relay-only, test relay connectivity before inviting players.

## Scaling signaling and TURN with Cloudflare

1. Route /v1/ws through Cloudflare Workers. Enforce the origin allowlist and per-IP limits before upgrading. The v1 client sends create_room or join after the upgrade. Have the Worker read that first message, allocate a unique room code or validate the join code, then forward messages to the Durable Object named for that room. Keep the socket pinned to its room until leave.
2. Use one Durable Object per room so different rooms can run around the world. Serialize admission there, check host tokens, and forward offers, answers and ICE candidates only between accepted peers. Cap pending joins and room size. Expire idle rooms with alarms and close the room when its host leaves. Keep game traffic on WebRTC.
3. For global anycast relay, use Cloudflare Realtime (Calls) TURN. Its token API replaces coturn's shared-secret HMAC. Store the TURN key ID and bearer token as Worker secrets. When sending peer_accepted or handling an authorized get_ice, mint short-lived credentials server-side. POST JSON with ttl set to 300 to https://rtc.live.cloudflare.com/v1/turn/keys/{key_id}/credentials/generate-ice-servers with the key token as Bearer authorization.
4. Map the returned iceServers to ice_servers, set ttl_s and expires_at (Unix seconds), and preserve relay_only. Return only that peer's ICE configuration. Rate-limit refreshes and recheck membership after awaiting the API. Test expiry, reconnects and forced relay. Monitor upgrade refusals, room counts and relay bytes.

See [Cloudflare TURN credentials](https://developers.cloudflare.com/realtime/turn/generate-credentials/) and [Durable Object WebSockets](https://developers.cloudflare.com/durable-objects/best-practices/websockets/).

## What a game needs

In game/package.blood and sim/package.blood, as a dependency:

  Dep { name: "netcode", source: .Path { path: "../.sausage/packages/netcode" } }

In sim/package.blood also `platform`, as game/package.blood has it. In app/package.blood both, and the sockets:

  Dep { name: "net", source: .Path { path: "../.sausage/packages/net" }, allow_ffi: true }

In sausage.toml, under [targets]:

  show = "game.Show"
  request = "game.on_request"

In GameState (sim/src/state.blood):

  /// 0 plays alone, 1 hosts, 2 is a guest.
  pub role: u32 = 0u32
  pub port: u32 = 0u32
  pub link: platform.LinkId = platform.LinkId {}
  pub seats: netcode.Seats = netcode.Seats.new(4u32)
  pub places: Vec<core.V3> = Vec.filled<core.V3>(4u64, core.V3 {})
  /// Why it ended, in words for the player.
  pub problem: str = ""
  /// Of a guest for whom the host had no turn yet: how often it dialed again, and the tick at which it does so next.
  pub again: u32 = 0u32
  pub dial_at: u64 = 0u64

All of game/src/online.blood:

  namespace game

  priv const SEATS: u32 = 4u32
  /// Raise it when an older game may not join any more.
  priv const CONTENT: u64 = 1u64
  /// What a guest has to know to join, "" for nothing. If strangers can reach the port, draw 5 letters or more by chance for each
  /// session, and keep them out of the state, as takes have that in them.
  priv const CODE: str = ""
  /// How often a guest dials again by itself. Then its player decides.
  priv const AGAIN: u32 = 5u32

  /// Made anew by each build. `sausage dev` keeps what the session needs to go on, by the number of its link.
  pub struct Show {
      pub link: platform.LinkId = platform.LinkId {}
      pub host: Option<netcode.Host> = .None
      pub guest: Option<netcode.Guest> = .None
      pub net: netcode.TickInput = netcode.TickInput.new()
      pub command: netcode.Row = netcode.Row.new()
      pub row: netcode.Row = netcode.Row.new()
  }

  /// The same for a host and its guests.
  priv fn schema() -> netcode.Schema {
      let stick = netcode.Field.Scalar { min: -1.0f32, max: 1.0f32, step: 0.0078125f32 }
      netcode.Schema {
          kinds: [netcode.Kind { name: "hero", slots: SEATS, fields: [.Place { reach: 64.0f32, step: 0.00390625f32 }] }].to_vec(),
          command: [stick, stick].to_vec(),
      }
  }

  @derive(std.Json)
  priv struct Asked { host: Option<u16> = .None, join: Option<u16> = .None }

  /// `sausage request '{"host": 7777}'` in one game, `sausage request '{"join": 7777}'` in the other. A menu sets the same.
  pub fn on_request(mut s: sim.GameState, body: str) -> str fails { core.Diagnostic } {
      let a = try { std.json.decode<Asked>(body)? } catch { std.json.Bad { .. } => fail core.Diagnostic { code: "game.bad_request", message: "nobody knows that request", expected: "{\"host\": PORT} or {\"join\": PORT}", actual: body.clone(), fix: "name a port" } }
      s.role = if a.host.is_some() { 1u32 } else if a.join.is_some() { 2u32 } else { 0u32 }
      s.port = (a.host ?? a.join ?? 0u16).to_u32()
      s.link = platform.LinkId {}
      s.problem = ""
      s.again = 0u32
      s.dial_at = 0u64
      "{}"
  }

  /// Once in each tick, in every role. `mine` is where the stick of this machine's player points.
  pub fn online(mut s: sim.GameState, mut show: Show, mine: core.V3) needs { platform.Sockets, platform.Assets, platform.Telemetry, platform.Keeper, std.sys.Random } {
      if s.role == 0u32 { return }
      try { connect(mut s, mut show)? } catch { d => { s.problem = d.message.clone(); s.role = 0u32; return } }
      // It waits to dial again.
      if !s.link.valid() { return }
      show.command.clear()
      show.command.put_f32(mine.x)
      show.command.put_f32(mine.z)
      provide { platform.NetOver(s.link) } {
          if show.host.take() is .Some(h) { be_host(mut s, mut show, mut h); show.host = .Some(h) }
          if show.guest.take() is .Some(g) { be_guest(mut s, mut show, mut g); show.guest = .Some(g) }
      }
  }

  /// The link opens once. The session over it is made anew by each build, which goes on where the last one was.
  priv fn connect(mut s: sim.GameState, mut show: Show) needs { platform.Sockets, platform.Assets } fails { core.Diagnostic } {
      if !s.link.valid() {
          for old in platform.Sockets.links() { platform.Sockets.close(old) }
          if s.tick < s.dial_at { return }
          // 40 places for the 8 machines that may play: whoever calls has one until its code is known, and may not keep a friend out.
          s.link = if s.role == 1u32 { platform.Sockets.host(s.port.to_u16(), netcode.places(8u32), 2u32)? } else { platform.Sockets.connect("127.0.0.1", s.port.to_u16(), 2u32)? }
      }
      if show.link == s.link { return }
      show.link = s.link
      show.host = .None
      show.guest = .None
      if s.role == 1u32 { show.host = .Some(netcode.Host.open(schema(), netcode.HostOptions { content: CONTENT, files: platform.sim_files(), code: CODE, seats: SEATS, link: s.link })?) }
      else { show.guest = .Some(netcode.Guest.open(schema(), netcode.GuestOptions { content: CONTENT, files: platform.sim_files(), code: CODE, link: s.link })?) }
  }

  priv fn be_host(mut s: sim.GameState, mut show: Show, mut h: netcode.Host) needs { platform.Net, platform.Assets, platform.Telemetry, platform.Keeper, std.sys.Random } {
      let tick = s.tick.to_u32()
      let got = [0u32; 1]
      if s.seats.of_player(0u32, 0u32).is_none() { let _ = s.seats.sit(0u32, [0u32], tick, mut got) }
      h.command(0u32, show.command)
      h.hear(tick, s.seats, mut show.net)
      // The guests were told, too. It goes on hearing, so that this gets there.
      h.watch_files()
      if h.problem() is .Some(d) { if s.problem.is_empty() { s.problem = d.message.clone() } }
      s.seats.follow(show.net.news, tick)
      for n in show.net.news { if n.change == .Asked { let _ = s.seats.sit(n.member, [n.local], tick, mut got) } }
      for seat in 0u32..SEATS {
          // The rules: all that they know of the network is `show.net`.
          if show.net.command(seat, mut show.command) is .Some(_) {
              let way = core.V3.new(show.command.f32(), 0.0f32, show.command.f32())
              s.places[seat.to_u64()] = s.places[seat.to_u64()].add(way.scale(0.1f32))
          }
          show.row.clear()
          show.row.put_v3(s.places[seat.to_u64()])
          h.put(0u32, seat, show.row)
      }
      h.send(s.seats)
  }

  priv fn be_guest(mut s: sim.GameState, mut show: Show, mut g: netcode.Guest) needs { platform.Net, platform.Assets, platform.Telemetry, platform.Keeper } {
      g.hear()
      g.watch_files()
      if g.problem() is .Some(d) {
          // Refused before it was a member: somebody tries many codes, so the host had no turn for this one yet.
          if d.code == "netcode.refused" && g.member().is_none() && s.again < AGAIN {
              s.again += 1u32
              // In 1 to 2 s. The tick is the seed: when it runs again it draws the same, and a machine at another tick draws another.
              let dice = core.Rng.from_seed(s.tick)
              s.dial_at = s.tick + dice.range_i32(60, 121).to_u64()
              s.link = platform.LinkId {}
          } else {
              s.problem = d.message.clone()
              // Its mods are not the host's: which ones to get, and which to take out.
              if g.files_differ().is_some() { s.problem.push(": "); s.problem.push(d.fix) }
              s.role = 0u32
          }
          return
      }
      // Not after a reload: then it still has its seat.
      if g.state() == .Watching && s.tick % 30u64 == 0u64 { g.ask(0u32, 1u32) }
      g.command(0u32, show.command)
      g.send()
      g.advance(1.0f32 / 60.0f32)
  }

  /// Where everybody is, for `draw`.
  pub fn heroes(s: sim.GameState, mut show: Show) -> Vec<core.V3> {
      let out: Vec<core.V3> = []
      if show.guest.take() is .Some(g) {
          for seat in 0u32..SEATS { if g.sample(0u32, seat, 0.0f32, mut show.row) != .Nothing { out.push(show.row.v3()) } }
          show.guest = .Some(g)
          return out
      }
      for seat in 0u64..SEATS.to_u64() { if s.seats.seats[seat].use != .Open { out.push(s.places[seat]) } }
      out
  }

In game/src/game.blood, `tick` and `draw` get `mut show: Show` after the state, and so does `on_reload`; `tick` needs platform.Sockets, platform.Assets, platform.Telemetry, platform.Keeper and std.sys.Random. Its last line is:

  online(mut s, mut show, core.V3.new(input.seats[0].move_x, 0.0f32, input.seats[0].move_y))

`draw` shows `s.problem` when it is not empty: it tells the player why the game is not online any more.

And beside them, for a loop or the timeline, which turn the state back but not the show:

  pub fn on_rewind(s: sim.GameState, mut show: Show) {}

app/ provides net.Sockets with net.Raw, platform.NoKeeper and std.sys.Random, and tests/ provide platform.NullSockets, platform.NoKeeper, std.sys.Random and, where a test loads no files, platform.NoAssets.

## Two games on one machine

Each player has a folder of its own, such as a second worktree, as two `sausage dev` in one folder get in each other's way. Run `sausage dev` in both, then in the first `sausage request '{"host": 7777}'` and in the second `sausage request '{"join": 7777}'`. Restart `sausage dev` once after you added net. Edit in one, or save the same edit in both: they may run different code for a moment, as long as the schema and CONTENT are the same.

## What the others see

- A saved edit, a new field of the state, a build that fails or traps in its first tick: nothing, when the host does it. When a guest does it, it has no picture for a moment, or until the host plays on if that stands still, and the host's game gets the news Back.
- The host traps, holds, scrubs or loops: the game stands still for the others (Guest.state() is Stalled), for an hour at most, and goes on with the fix. A guest that does it is Absent for the host after 5 s, and Back when it plays on. Everybody keeps the seat.
- Another schema or CONTENT: the guests are sent away. Save it in both, and join again.
- Another file in assets/: nothing. Without mods nobody compares the files under `sausage dev`, as they change with every save. With `sausage dev --mods FOLDER` they are compared when somebody joins, and what changes after that is only told in the log.
- What only the host's process has, such as the link, ends with it: after `sausage dev` was restarted, host and join again.

## What gets lost

- After a trap the game goes on from the last checkpoint, up to a second before it, and after a loop from the tick at which you stopped it. What it had heard after that tick has not happened for it, and nobody says it again. After such a jump the host has the news Back for everyone who is here: say again what they have to know.
- What is pressed while a game stands still. So send how often a button was pressed so far, and not that it is down: the next command makes up for all that were lost. Count nothing while the state is Stalled. A guest that trapped has a lower count again: take a step back as none.
- Host.say and Guest.say answer false in the first tick of new code, and when the one it is for is not connected: try again in the next tick.

## Finding a fault

Record on the host, which runs the rules: `sausage dvr export --last 5 --name fault`, then `sausage loop run fault` plays it with what every player did, and needs no network. A guest's take has what it pressed and was told, and not the rows that it drew, so nothing that is drawn may get into the state.
