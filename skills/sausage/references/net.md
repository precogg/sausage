# Networking: net and netlab

A game talks over platform.Net: receive or poll(), send_reliable, send_unreliable, send_unordered, drop_peer, peer_count and account_of, with peer 0 for everyone. account_of is who the transport vouches for: the Steam account over the relay, and 0 over ENet. In the game it is net.Live over ENet: net.Endpoint.host(port) or net.Endpoint.connect(addr, port). A reliable packet comes once, whole and in the order of its channel; an unreliable one may be lost, and one that comes late or twice is dropped, so it never comes before the reliable one sent before it on its channel. An unreliable packet over 1348 bytes goes reliably, as ENet sends it. No packet has more than 512 KiB: a longer one is not sent, and counts in failed_sends.

A game that decides itself when to host or join needs platform.Sockets, and keeps the link's number in its state. `sausage dev` keeps the socket and its peers through every reload:

  pub link: platform.LinkId = platform.LinkId {}                          // in GameState
  if !s.link.valid() { s.link = platform.Sockets.host(7777u16, 40u32, 2u32)? }   // port, peers, channels; or connect(address, port, channels)
  provide { platform.NetOver(s.link) } { talk(mut s) }                    // talk needs platform.Net

- Open more places than players: whoever calls has one before it says who it is, so with 8 places 8 silent callers keep every friend out. netcode.places(8u32) is the number for 8 machines (40), and netcode ends the silent ones.
- Name net in app/package.blood with allow_ffi: true, and provide net.Raw and net.Sockets in app/. Tests that stay offline provide platform.NullSockets. `sausage dev` finds net by itself; restart it when you add net.
- on_reload and tick may need platform.Sockets; draw may not. Poll until the kind is .None, on every tick.
- A link is not state: a loop, the timeline or a trap neither closes nor opens one. A tick that runs again sends nothing and hears nothing: poll has nothing for it, and what comes meanwhile waits. host and connect give it the link that it had. Keep what a tick hears with platform.Keeper, under the number of the link (below), or it goes another way when it runs again; netcode does that by itself.
- While a game stands still its peers stay connected. After a second only their reliable packets are kept, up to 16 MiB for each peer and 64 MiB for a link; a peer that says more is disconnected (net.queue_full), and of all together the one that said the most. So is one that leaves 16 MiB of what it is sent without an acknowledgement, so send a slow peer less.
- Sockets.info(link).open is 0 for a link that is closed; Sockets.links() has all that are open. .sausage/dev/state.json shows them under modules.net.

netcode is a session over that: one host simulates, guests send commands and draw rows of its state, with seats, tickets to come back, and blending. It works over any platform.Net, and in tests over netlab. packages/netcode/src/host.blood and guest.blood begin with the smallest host and guest; examples/sandbox_netcode in the engine is a whole small game over it, with a prediction, a guest that comes back and a state that goes back; docs/decisions/0079-netcode.md has the reasons. `sausage guide online` has all the code that a small online game needs, and how to work on one. Its hear, send and close need platform.Keeper: `sausage dev` provides it, and app/ and tests/ provide platform.NoKeeper. Host.hear also needs std.sys.Random, which `sausage dev` provides to a game that uses net; draw nothing else from it. Put netcode in the package.blood of game/ and of sim/, netcode.Seats in the state and the Host in the show, as an Option that on_reload opens: it is made anew for each build. Give HostOptions.files and GuestOptions.files what the game reads, platform.sim_files(), and call watch_files after each hear, which needs platform.Assets: whoever has other mods is then told which (`sausage guide mods`). Give HostOptions.link and GuestOptions.link the link in your state. Then a session outlives every reload, and a loop, the timeline and `sausage loop run` give each tick the commands, news and messages it had, and send nothing. What guests say with Guest.say is on the takes, so it must have no secrets. A join code should be 5 letters or more, drawn by chance: wrong ones are limited to two a second over all connections. While somebody tries many, a guest may get netcode.refused before it was ever a member: dial again after 1 to 2 s, a few times, as the game of `sausage guide online` does. Host.kick keeps a Steam account out until the session ends; over ENet nobody knows who a peer is, and only a new session with another code keeps it out.

What a tick hears from outside is not in its input, so a take would lack it. platform.Keeper puts it there, as bytes that only your game reads (docs/decisions/0086-online-play-under-sausage-dev.md):

  let how = platform.Keeper.tick(5u32, mut bytes)      // 5 is a number of your own for this source
  if how.source is .Live { hear(mut bytes) }           // now; else bytes has what this tick heard then
  if !(how.source is .Kept) { platform.Keeper.keep_tick(5u32, bytes) }   // before the rules run: also a tick that traps has it then

- Loops, the timeline, exports, crash takes and `sausage loop run` give each tick its bytes again. .Takeover is the first tick of new code: it gets the bytes of the tick before, and must not hear anything new, since the old code goes on if it traps.
- Keeper.note(5u32, data) in a live tick, and Keeper.noted(5u32, mut data) in on_reload, carry up to 64 KiB from one build to the next. A note is never saved, so it may have secrets. What you keep with keep_tick is on the takes, so it must have none.
- 64 KiB in a tick at most. on_reload and tick may need platform.Keeper, with a number for each source. app/ and tests/ provide platform.NoKeeper: every tick is live, and note says false.

In tests, netlab plays a host and its guests in one process, over a network that loses packets on purpose, the same for the same seed. It does what ENet does with each datagram that gets through: tries again, acknowledgements, pings and timeouts, on the lab's clock. It is for tests and dev/ only; `sausage check` refuses it in what ships.

  let lab = netlab.Lab.open(3u32, seed, netlab.Faults.link(100.0f32, 2.0f32))?   // 100 ms round trip, 2 % lost
  defer lab.close()
  for _ in 0..1200 {
      for i in 0u32..lab.nodes() {
          provide { netlab.Chaos(lab.net, i), platform.TelemetryProbe(lab.ear(i)) } { games[i.to_u64()].step() }
          lab.track(i, actor, games[i.to_u64()].place)?
      }
      lab.advance()                                   // one tick of 60 Hz on the network's clock
  }
  let r = lab.report(netlab.Compare { from_tick: 30u64 })
  assert r.converged() && r.guests.all({ g => g.p95_error < 0.5f32 }) && r.max_payload_kbps() < 8.0f32

- Node 0 is the host; each guest has dialed it. Give each node a state of its own: they share nothing but the network.
- netlab.Faults has rtt_ms, jitter_ms, drop_pct, duplicate_pct and reorder_pct. lab.set_faults(from, to, f)? changes one direction while it runs; lab.disconnect(guest)? and lab.reconnect(guest)? end and start a connection, with new peer ids.
- What a node tells with observe.event goes into its take. The report has, for each guest, the mean, p95 and largest distance from the host's places on the same tick (Compare.lag_ticks for a game that shows the past), whether its events are the host's (converged needs at least Compare.min_events of them, 1 unless you say 0, and a sample of the guest's for each of the host's), the first where they part, and KB/s for each link. r.show() prints it; lab.view() is all of it as JSON, the same to the byte for the same seed.
- netlab.Network is the network alone, for code that sends without a lab: connect, send, poll, advance(microseconds).
- examples/sandbox_net_chaos in the engine is a whole small game over it.
