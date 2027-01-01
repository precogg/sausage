# Steam: platform.Online and the relay

Lobbies, invitations, join requests and presence are platform.Online; moving data between players stays platform.Net. In a game that ships with Steam, app/ depends on steam (allow_ffi) and opens one session for the run. DLC and the Workshop are in `sausage guide delivery`. Steam is loaded when the game starts, never linked: when it is not there or not running, open says why and the game plays offline with platform.NullOnline.

  let session = steam.Session.open(steam.Options { args: std.os.args() })?   // on a diagnostic: log it, play with platform.NullOnline
  provide { steam.Live(session.handle) } { ... platform.Online ... }
  session.listen(port, steam.ListenOptions { lobby })?      // host: lobby members only
  session.dial(owner, port)?                                // guest: the lobby owner's account
  provide { steam.Relay(session.handle) } { ... platform.Net ... }

- Requests (create_lobby, join_lobby, find_lobbies) return an id; the answer comes from Online.poll with it. Poll Online each frame until None: Steam's callbacks run there and nowhere else.
- A host lets in max_peers, one connection per account: the same account dialing again replaces its old peer (Disconnected, then Connected). A peer who leaves the lobby stays connected until session.kick(account). With a lobby max_peers is the number of players, as nobody else is let in; without one take netcode.places(8u32), as over ENet.
- What a peer sent before it hung up arrives before its Disconnected. Poll Net too: past 8192 events or 16 MiB, messages wait in Steam.
- JoinRequested: an invitation accepted, "Join Game" on a friend (set_presence("connect", platform.connect_string(lobby))), or +connect_lobby when Steam started the game. Each comes once.
- An invitation code is lobby data: invite_code(random, 7) on the host, LobbyFilter.text("code", read_invite_code(typed, 7)?) in a search.
- What other players wrote (lobby data, names, connect strings) arrives cleaned. Read ids in it with platform.read_account_id.
- session.kick(account) closes and refuses an account while the relay is open (over netcode use Host.kick, which does so for the session and says why); session.view() shows the relay as JSON.
- The relay keeps platform.Net's promises over Steam's: on a channel, an unreliable message that comes twice, late, or before the reliable one sent ahead of it is dropped or held. All channels share one lane, so a lost reliable message holds up the others' reliable ones; a message is at most 512 KiB.
- Put the Steamworks SDK's redistributable library beside the program (sausage build says so until it is there; it is Valve's, so see `sausage guide licenses`), or name it with SAUSAGE_STEAM_API. For a run Steam did not start, give steam.Options.app_id. Tests use platform.OnlineProbe.
- Steam's overlay, Big Picture entered while playing, and Steam's keyboard on the screen: inside provide { sdl3.Window(screen.handle), sdl3.Host(screen.handle) }, provide { steam.Host(session.handle), steam.Window(session.handle, screen.opens_keyboard()) }. platform.Host.facts().overlay_open then follows the overlay, and set_text_input brings up the keyboard on a Steam Deck and in Big Picture.

Achievements and stats (package awards), with or without Steam:

  s.awards.unlock("first_win")            // awards.Ledger in the state and in the save; in tick, as often as you like
  s.awards.set("wins", s.wins.to_f64())   // the whole value, not a difference
  let teller = awards.Teller.new(catalog)? // app/: an awards.Catalog says each name on Steam's page
  provide { steam.Awards(session.handle), platform.NoKeeper } { teller.step(state.awards, seconds) }   // after the ticks of a frame; teller.finish(state.awards) before session.close()

- The ledger only notes, so a tick that runs again tells Steam nothing. Without Steam: awards.NullStorefront; the next start with it catches up.
- teller.last_diagnostic names what is misspelt, not published or refused; teller.view(ledger).text() shows all.

Saves in Steam Cloud (package save):

  let sync = save.CloudSync.new()          // provide steam.Cloud(session.handle), or save.NullCloud
  sync.start<Progress>(mut saves, "default")?   // before the first menu: fetches what is newer
  sync.poll(mut saves, seconds)            // each frame, after saves.poll
  sync.drain(mut saves, 600, wait)         // before the end

- A row of sync.rows in .Conflict: both computers saved. Show sync.sides(slot), then call settle(slot, .Here), settle(slot, .Cloud) or keep_both(slot). Until then nothing is lost. When sides(slot).from_backup, the save here is damaged and you show its backup: say so. A choice whose write fails (disk full) leaves the row as it was, with row.problem.
- .Stuck: row.problem says why, such as a file that cannot be read now. Nothing is written over it.
- .NewerInCloud: another computer saved while the game runs. settle(slot, .Cloud) fetches it; then load the slot.
- Set a cloud quota on Steam's page, and no Auto-Cloud for the same files.
