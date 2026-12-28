# ADR 0073: Host Environment, Form Factor, and Platform Facts (`platform.Host`)

- **Date:** 2026-12-24
- **Status:** Accepted. Built and tested without hardware: nothing here has run on a Steam Deck, in Big Picture or against a real Steam client.
- **Builds on:** [ADR 0026](0026-controller-disconnect-ux.md), [ADR 0028](0028-save-data-and-storage-paths.md), [ADR 0029](0029-window-and-cursor.md), [ADR 0033](0033-sdl3-input-and-os-wrappers.md), [ADR 0058](0058-game-key-bindings-pad-makers-and-key-labels.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0072](0072-a-game-seats-its-own-pads.md)
- **Extended by:** [ADR 0107](0107-dev-deck.md) (in `sausage dev` the safe inset has the deck's height)

## Context

Games built on Sausage ship across desktop PCs, handhelds (Steam Deck and SteamOS devices), living-room 10-foot setups (Steam Big Picture), and consoles. Platform certification (Sony TRC, Xbox XR, Nintendo Lotcheck, Steam Deck Verified) requires every game to answer a small, identical set of environment questions:

- Is this a desktop monitor, a 7-inch handheld screen, or a living-room television?
- May the game show an in-game "Quit to OS" button, desktop windowing controls, or mouse/keyboard settings?
- Is menu Confirm on the South face button (Xbox / Western PlayStation) or the East face button (Nintendo Switch / East-confirm regions)?
- What TV safe-area insets should HUD elements respect?
- Does the platform require pausing offline play when the active controller disconnects?
- Is a system overlay open, or has the OS suspended the process?
- Should focusing a text field summon a platform virtual keyboard?

Before this record a game had no engine contract for these facts:

- `platform.Window` ([ADR 0029](0029-window-and-cursor.md)) reports focus, minimization, occlusion, and display geometry, and accepts `set_text_input`, but does not report form factor, safe-area insets, system-overlay activation, or platform capabilities.
- `packages/sdl3` detects `DeviceFamily.SteamDeck` on controller HID identity ([ADR 0058](0058-game-key-bindings-pad-makers-and-key-labels.md)), which identifies a Steam Deck *controller*, not whether the host is a Steam Deck docked with external pads or a desktop PC running Steam Big Picture.
- `packages/steam` ([ADR 0068](0068-steamworks-shim.md)) already loads `ISteamUtils011` (`IsOverlayEnabled`, `GetAppID`), but did not bind anything that tells of a Steam Deck, `IsSteamInBigPictureMode`, `ShowFloatingGamepadTextInput`, or `GameOverlayActivated_t`.

Without a shared Ring 1 contract, each game reads raw OS environment variables directly in `app/`, cannot test handheld or console behavior under `sausage test` or `sausage dev`, and leaks platform-specific conditionals into gameplay code.

## Decision

### 1. Facts in Sausage, product policy in the game

Sausage reports **what the host environment is and allows**. Each game decides **what its menus, HUD, and flow do with those facts** (for example, which text scale to default to, which unfinished modes to hide in a release build, or how its own pause menu behaves).

### 2. Ring 1 service contract: `platform.Host` (`packages/platform/src/host.blood`)

```blood
namespace platform

@repr(C, u32) @derive(Copy, Eq, std.Json)
pub enum FormFactor {
    /// Mouse-and-keyboard desktop monitor (default).
    Desktop
    /// Portable small screen (e.g. Steam Deck handheld, Switch handheld).
    Handheld
    /// 10-foot television / couch mode (e.g. Steam Big Picture, docked Deck/Switch, console).
    LivingRoom
}

@repr(C, u32) @derive(Copy, Eq, std.Json)
pub enum ConfirmButton {
    /// A on Xbox, Cross on PlayStation.
    South
    /// A on Nintendo Switch, Circle where system Confirm is East.
    East
}

/// Safe-area margins on each edge, in the pixels of `InputFrame.view_w`, which `draw` and `ui.View.begin` count in too.
@repr(C) @derive(Copy, Eq, std.Json)
pub struct SafeInsets {
    pub left: f32 = 0.0f32
    pub top: f32 = 0.0f32
    pub right: f32 = 0.0f32
    pub bottom: f32 = 0.0f32
}

/// Live platform and form-factor facts for the current frame.
/// Like `WindowState`, these come from outside the simulation and are not recorded on tapes.
@repr(C) @derive(Copy, Eq, std.Json)
pub struct HostFacts {
    pub form_factor: FormFactor = .Desktop
    pub confirm_button: ConfirmButton = .South
    /// True on PC / Steam Deck / Big Picture; false on consoles where the OS Home menu exits.
    pub can_exit_to_os: bool = true
    /// True where windowed/borderless/resize/V-sync controls are meaningful.
    pub has_window_controls: bool = true
    /// False on consoles without a pointing device or hardware keyboard.
    pub has_pointer: bool = true
    pub has_keyboard: bool = true
    /// True on small handheld displays where default UI text should scale up.
    pub small_screen: bool = false
    /// True where platform certification mandates pausing offline play on active-pad disconnect.
    pub disconnect_must_pause: bool = false
    /// Recommended HUD safe-area inset (zero on desktop; non-zero on consoles / 10-foot TVs).
    pub safe_insets: SafeInsets = SafeInsets {}
    /// True while a system overlay (Steam overlay, console Guide/Home) is over the game. Not merely a lost focus.
    pub overlay_open: bool = false
    /// True while the host is suspended or backgrounded by the OS.
    pub suspended: bool = false
    /// Convenience flags for Steam-specific presentation (e.g. Deck vs. Big Picture defaults).
    pub on_steam_deck: bool = false
    pub in_big_picture: bool = false
    /// True while these are a preset's facts (section 4), not this machine's.
    pub emulated: bool = false
}

pub service Host {
    fn facts() -> HostFacts
}
```

- **Default desktop behavior is unchanged:** `HostFacts {}` matches today's desktop PC behavior (`Desktop`, `South`, `can_exit_to_os: true`, `has_window_controls: true`, `has_pointer: true`, `has_keyboard: true`, zero insets).
- **Not part of `HotState` or simulation tapes:** Just as [ADR 0029](0029-window-and-cursor.md) keeps `WindowState` out of deterministic game state, `HostFacts` is read by presentation, menu navigation, and app-loop lifecycle logic. Gameplay simulation remains deterministic and unaffected.
- **Rejected: compile-time `#ifdef` / feature flags in game code.** Blood has no preprocessor, and conditional compilation lets untested platform branches silently rot. Keeping `HostFacts` as a typed Ring 1 service means every target path type-checks on every Linux/Windows build and can be unit-tested directly.
- **Rejected: putting game feature flags (e.g., `hide_online_menu`) in `HostFacts`.** What screens a game ships is game policy, not a platform fact.

### 3. Detection on Desktop, Steam Deck, and Steam Big Picture (`packages/sdl3` + `packages/steam`)

Desktop builds run `sdl3.Host` (no Steam SDK required), optionally refined by `steam.Host` when `steam.Session` is open:

1. **Zero-SDK environment detection (always available in `sdl3.Host`):**
   - `SteamDeck` → `on_steam_deck`. `SteamTenfoot`, `SteamGamepadUI` or `SteamOS` → `in_big_picture`. Steam sets them to `1`; empty and `0` count as unset. We found none of them in Valve's documentation, so they are a convention, not a promise.
   - `GAMESCOPE_WAYLAND_DISPLAY`, or `XDG_CURRENT_DESKTOP=gamescope` → Gaming Mode, which gives each game the whole screen: `has_window_controls = false`. A Deck in Desktop Mode has windows like any PC.
   - **Handheld or docked:** a Deck whose *display* is at most 1366×864 is in the hands (`.Handheld`, `small_screen`, no insets). On any other display it is docked (`.LivingRoom`, 2.5 % insets). The size is the display's and not the window's, because a small window on a television is no handheld.
   - Big Picture on another PC is `.LivingRoom` with the same insets.
   - A connected `DeviceFamily.SteamDeck` pad changes none of this: it drives glyphs only.
   - What follows from the signals is the pure `platform.PcSignals.facts`, the same for every backend.

2. **Optional Steamworks refinement (`packages/steam`, extending [ADR 0068](0068-steamworks-shim.md)):** four more flat-API functions of the already loaded `ISteamUtils011`, and two callbacks:
   - `SteamAPI_ISteamUtils_IsRunningOnSteamHardware(self) -> ESteamHardwareType`. **`IsSteamRunningOnSteamDeck` is gone from SDK 1.65**, the one the shim is pinned to. The shim refuses a library that lacks any symbol, so asking for the old one would have turned Steam off for every player. A Steam Machine or Steam Frame is not a Deck.
   - `SteamAPI_ISteamUtils_IsSteamInBigPictureMode(self) -> bool`
   - `SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput(self, mode, x, y, w, h) -> bool` and `DismissFloatingGamepadTextInput(self) -> bool`
   - `GameOverlayActivated_t` (331) and `FloatingGamepadTextInputDismissed_t` (738).

   When a `steam.Session` is open, `steam.Host` goes over `sdl3.Host`, and `steam.Window` over `sdl3.Window`:

   ```blood
   provide { sdl3.Window(screen.handle), sdl3.Host(screen.handle) } {
       provide { steam.Host(session.handle), steam.Window(session.handle, screen.opens_keyboard()) } { ... }
   }
   ```

   - `on_steam_deck` is true when either says so.
   - Off a Deck, Steam's answer about Big Picture *replaces* the environment's: a player can enter and leave Big Picture while the game runs, and the environment stays as it was at the start.
   - `overlay_open` is the overlay callback alone. It is not `|| !window.focused`: Alt+Tab opens no overlay, and a game that shows "overlay open" or mutes for it would be wrong. `HostFacts.system_has_focus(window)` takes the two together (section 5).
   - Asking for the facts runs Steam's callbacks, so a game that never polls `platform.Online` still hears of the overlay.

3. **Console backends (future Ring 2 packages):**
   Each console backend provides its own `Host` layer with fixed platform truths:
   - **Switch:** `can_exit_to_os = false`, `has_window_controls = false`, `has_pointer = false`, `has_keyboard = false`, `confirm_button = .East`, `disconnect_must_pause = true`, `form_factor = Handheld` vs. `LivingRoom` (docked), `small_screen = (form_factor == .Handheld)`, `safe_insets` from console display API.
   - **PlayStation / Xbox:** `can_exit_to_os = false`, `has_window_controls = false`, `has_pointer = false`, `has_keyboard = false`, `confirm_button` from system assignment (`.South` on Xbox, system setting on PlayStation), `disconnect_must_pause = true`, `form_factor = .LivingRoom`, `safe_insets` from console display API.

### 4. Testing and `sausage dev` emulation

- **Pure Ring 1 probe (`platform.HostProbe` / `platform.StaticHost`):**
  ```blood
  provide { platform.StaticHost(platform.HostFacts.steam_deck()) } { ... }
  provide { platform.StaticHost(platform.HostFacts.big_picture()) } { ... }
  provide { platform.StaticHost(platform.HostFacts.nintendo_handheld()) } { ... }
  provide { platform.StaticHost(platform.HostFacts.console_tv()) } { ... }
  ```
  Plus a mutable `HostProbe(box_id)` layer so headless tests can flip `overlay_open`, `suspended`, or docked↔handheld mid-match and assert that the game auto-pauses, switches Confirm/Cancel, hides `QUIT`, or adjusts safe insets.
- **Dev override (`sausage dev` and `app`):**
  - `SAUSAGE_HOST_PRESET=desktop|steamdeck|steamdeck-docked|bigpicture|switch|console` overrides `sdl3.Host` from the start, in a shipped program too. Case, spaces and dashes do not matter; an unknown name stops the start with `host.unknown_preset` and the nearest name.
  - `sausage host <preset>` changes what the running game is told, `sausage host off` goes back to this machine, and `sausage host` alone prints the facts, which are `host` in `.sausage/dev/state.json`.
  - A preset sets `emulated`, and `steam.Host` leaves such facts alone except for the overlay.

### 5. Virtual keyboard and focus-loss contract

- `Window.set_text_input(enabled, ime_rect)` remains the single Ring 1 call for text boxes. Games do not call Steam's or a console's keyboard.
- **Only one side opens Steam's keyboard.** SDL already does it on Linux for a game that Steam started in Big Picture, so calling Steam as well would open it twice. `sdl3.Session.opens_keyboard()` says whether SDL will, and `steam.Window` then keeps out of it. Otherwise `steam.Window` shows it on a Deck or in Big Picture when text input goes on, and dismisses it when text input goes off.
- `set_text_input` may be called every tick, so the shim acts on changes only. A keyboard that the player sent away stays away until they type into another box.
- `facts.system_has_focus(window)` is `overlay_open || suspended || !window.focused || window.minimized`: the moment to pause an offline game and to be quiet.
- `Window.displays` / `Window.state` already expose logical/pixel dimensions and refresh rate, so games can pair `facts.form_factor` with `Window.state()` without adding duplicate display fields to `HostFacts`.

### 6. Rings

- **Ring 1 (`packages/platform`):** `FormFactor`, `ConfirmButton`, `SafeInsets`, `HostFacts`, `PcSignals`, `HostPreset`, preset constructors (`desktop`, `steam_deck`, `steam_deck_docked`, `big_picture`, `nintendo_handheld`, `console_tv`), `service Host`, `StaticHost`, and `HostProbe`.
- **Ring 2 (`packages/sdl3`):** `sdl3.Host` reading env vars + `WindowState` + `SAUSAGE_HOST_PRESET`.
- **Ring 2 (`packages/steam`):** optional `steam.Host` and `steam.Window` over another backend's, with their fake in `packages/steam/fake/fake_steam_api.c` and their declarations in `check/sdk_check.cpp`.
- **Ring 2 (`packages/runner`, `packages/guest`):** exposes `platform.Host` to reloadable dev guests, in `on_reload`, `tick` and `draw`, and records `host` in `.sausage/dev/state.json`.

## Limits

- **Not seen on hardware.** The environment, the handheld/docked rule and the keyboard need a look on a real Deck and in Big Picture: check `steam-deck-host` in `compat/checks.toml`.
- **The four functions, the callback ids and `GameOverlayActivated_t` were read from public bindings of SDK 1.65,** not from Valve's headers. Run `bun tools/steam_sdk_check.ts` against the real SDK before a release with Steam.
- Without `packages/steam`, `overlay_open` is never true and Big Picture is as it was when the game started.
- `sausage dev` runs `sdl3.Host` alone; `steam.Host` is for the game's own `app/`.
- `suspended` is never true on a PC.
- A PC cannot ask a television for its overscan. The 2.5 % are a guess, which a game may let players tune.
- A preset changes what the game is told, not the window: give the window a Deck's or a television's size to see the layout. It opens no keyboard either.
- Consoles have presets, but no backend yet.

## Consequences

- Every game on Sausage gets Steam Deck, Big Picture, and console form-factor/capability awareness through one Ring 1 service, with zero OS-specific code in game packages.
- Certification behaviors (Quit visibility, Switch East-Confirm, safe-area insets, overlay auto-pause, handheld text sizing, disconnect pause) can be unit-tested headless via `HostProbe`.
- `sausage dev` can preview what a game does for a handheld, a living room and a console in the same window.
