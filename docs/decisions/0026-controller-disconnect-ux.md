# ADR 0026: Controller-Disconnect UX and Seat Lifecycle

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0006](0006-native-backends-as-built.md), [ADR 0010](0010-record-and-loop.md), [ADR 0014](0014-game-options.md), [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md)

## Context

Local multiplayer and PC/console games hit a notorious class of edge cases around controller hotplugging:
- **Seat stealing:** `packages/sdl3/csrc/sdl3_shim.c` currently fills `pads[0..3]` eagerly on `ADDED`/`REMOVED`, allowing an idle pad to steal a disconnected player's seat, while `in->active = i == 0 || s->pads[i]` hides Seat 0 gamepad disconnects behind keyboard availability.
- **Cert & couch-coop expectations:** Unplugging an *active* player's pad in local play must pause gameplay (`Clock.WORLD`), zero out held sticks/buttons immediately, name the disconnected seat, allow reconnecting either the same pad or any spare pad ("Press Confirm to reclaim"), suppress the wake/confirm button edge on resume so the player does not accidentally fire an action on tick 1, and never pause for *idle* unassigned pads. Online play requires a non-blocking HUD banner instead of a hard pause.
- **Testability:** Games rarely test disconnect flows because doing so requires physically yanking USB cables.

## Decision

Move **seat-to-device mapping and disconnect policy out of Ring 2 C into Ring 1 Blood**, following the headless + optional stock UI split established in [ADR 0014](0014-game-options.md).

### 1. Package Placement and Three-Ring Boundary

- **Ring 2 (`packages/sdl3`):** Becomes a pure hardware reporter with zero seat policy. Instead of re-seating pads inside `sdl3_shim.c`, it reports raw connected gamepad slots (up to 8, including `VirtualPad`s) plus keyboard/mouse state in the single batched per-tick `platform.InputFrame`. Each raw device carries:
  - `device_id: u32` (monotonic SDL connection instance ID; `0` = none),
  - `device_fingerprint: u64` (hash of SDL GUID + serial + vendor/product so reconnecting the *same* physical pad is recognizable),
  - `device_family: DeviceFamily` (`None | KeyboardMouse | Xbox | PlayStation | Nintendo | SteamDeck | GenericPad` — shared with [ADR 0015](0015-rich-text-prompts-and-i18n.md)),
  - `connected: u32` (`0` or `1`).
- **Ring 1 (`packages/input`, headless; zero `allow_ffi`, zero `ui` dep):** Owns `SeatManager` (fixed `[SeatState; 4]`), `DisconnectPolicy`, input sanitization, and `DisconnectPromptModel`, alongside the Ring 1 input-binding layer anticipated by [ADR 0014](0014-game-options.md).
- **Ring 1 (`packages/input_ui`, optional stock overlay; depends on `input`, `ui`, `text`):** Renders a default `sausage_ui` blocking modal or non-blocking corner banner driven by `DisconnectPromptModel` and localized `{bind:...}` prompts ([ADR 0015](0015-rich-text-prompts-and-i18n.md)). Games may theme it or bypass it completely and render bespoke UI from `DisconnectPromptModel`.

### 2. Seat Lifecycle State Machine

Each of the 4 logical seats (`SeatId = 0..3`) runs an explicit, deterministic state machine:

```text
Unoccupied ──(join / auto-seat)──▶ Active(binding: KeyboardMouse | Pad { device_id, fingerprint, family })
                                      │
                       (pad unplugged while joined & Active)
                                      ▼
                                 Disconnected(lost_fingerprint, lost_family, elapsed_real: SimTime)
                                   │      │      │
       ┌───────────────────────────┘      │      └──────────────────────────┐
       ▼                                  ▼                                 ▼
  Same fingerprint               Spare pad presses               Policy-allowed action:
  reconnects                     Confirm / Start                 - Switch to Keyboard (Seat 0)
       │                                  │                      - Drop Seat Out (coop P2–P4)
       ▼                                  ▼                                 ▼
  Reconnected (optional          Active(new_pad)                     Active(KeyboardMouse)
  ConfirmToResume gate)          (held edges suppressed               or Unoccupied
                                  until released)
```

- **Active vs. Idle seats:** Games mark which seats are joined in the active session (`seats.set_joined(seat, true)`). Unplugging an `Unoccupied` or lobby-idle pad emits a `DeviceRemoved` event and clears its slot without pausing or showing a modal.
- **Seat 0 Keyboard vs. Gamepad:** `SeatManager` tracks `active_source` (`KeyboardMouse` vs `Gamepad`). If Seat 0 is playing on keyboard/mouse and an unused pad unplugs, nothing pauses. If Seat 0 was actively playing on a gamepad and it unplugs, `SeatManager` enters `Disconnected` and (when `allow_keyboard_fallback` is true) offers **"Continue on Keyboard"** explicitly instead of silently switching.
- **Input hygiene:** While `Disconnected`, the seat's gameplay `SeatInput` is strictly zeroed (no stuck axes/triggers). On resume, `suppress_until_release` masks any button held at resume time until released.

### 3. Configurable Policies (`DisconnectPolicy`)

Plain `@derive(Copy, Eq, std.Json, core.HotState)` struct, switchable per game mode (Title, Local Match, Drop-In Coop, Online Match) with stock presets (`local_match()`, `local_coop_dropin()`, `online_match()`, `menu()`):

```blood
@derive(Copy, Eq, std.Json, core.HotState)
pub enum DisconnectAction { PauseModal, NonBlockingBanner, SilentFallback }

@derive(Copy, Eq, std.Json, core.HotState)
pub enum ResumeMode { AutoImmediate, ConfirmToResume, Countdown(u32) }

@derive(Copy, Eq, std.Json, core.HotState)
pub struct DisconnectPolicy {
    pub action: DisconnectAction = .PauseModal
    pub resume: ResumeMode = .ConfirmToResume
    pub allow_keyboard_fallback: bool = true
    pub allow_drop_out: bool = false
    pub allow_any_pad_reclaim: bool = true
    pub auto_rebind_same_device: bool = true
    pub debounce_ms: u32 = 150u32
}
```

- **Declarative `Clock.WORLD` pause ([ADR 0018](0018-unified-time-timelines-and-feel.md)):** `SeatManager.step(raw_frame, real_dt)` advances debounce/countdown timers on `Clock.REAL` and returns `SeatStepResult { pause_world: bool, events: [SeatEvent; 8], ... }`. A helper `seats.apply_to_clocks(mut clocks)` sets a dedicated pause bit on `Clock.WORLD` without clobbering user pause, keeping UI, audio fades, and network heartbeats alive on `Clock.REAL`.
- **Zero-alloc steady state:** `SeatManager.step` and `prompt_model()` are `@budget(max_heap_allocs: 0)` in private test wrappers. Invalid policy values (e.g., excessive `debounce_ms` or `allow_drop_out` on Seat 0 in a 1-seat session) emit structured `core.Diagnostic`s or normalize canonically.

### 4. Headless Presentation, Testing, Tapes & Observability

- **Headless view model (`DisconnectPromptModel`):** Exposes `visible`, `blocking`, `disconnected_seats: [SeatPrompt; 4]`, `ready_to_resume`, `countdown_remaining`, and semantic actions (`choose_keyboard_fallback(seat)`, `choose_drop_out(seat)`, `confirm_resume()`).
- **Stock overlay (`packages/input_ui`):** Uses [ADR 0015](0015-rich-text-prompts-and-i18n.md) locale keys (`seats.disconnected`, `seats.reconnect_hint`, `seats.kb_fallback`, `seats.resume_hint`) so `{bind:confirm}` automatically displays the right Xbox/PlayStation/Nintendo/Keyboard glyph per seat.
- **Deterministic testing & Tapes:**
  - Pure Ring 1 unit tests feed synthetic `platform.InputFrame`s directly into `SeatManager.step` (no SDL3 required).
  - End-to-end SDL3 tests use `sdl3.VirtualPad` (with optional `attach_pad_with_identity(fingerprint, family)`).
  - Because raw device slots live inside `platform.InputFrame`, recorded Loop-Tapes ([ADR 0010](0010-record-and-loop.md)) and Rolling DVR ([ADR 0020](0020-live-timeline-and-rolling-dvr.md)) capture mid-match disconnects and reconnects verbatim, while live desk unplugs never corrupt a replaying tape.
- **Observability & Dev Fault Injection:** `SeatManager.view()` writes all 4 seat states, unseated devices, active policy, and `pause_world` to `.sausage/dev/state.json`. Dev-only `packages/runner` accepts `{"cmd":"pad.disconnect","seat":1}` and `{"cmd":"pad.reconnect","seat":1,"same_device":true}` so developers and agents can verify disconnect UX and capture screenshots with zero physical controllers.

## Consequences

- Seat assignment and disconnect handling are 100% deterministic, Ring-1 testable, and identical across live hardware, `VirtualPad`, and recorded tapes.
- Games get console-cert-grade disconnect UX out of the box with zero boilerplate, while retaining full control over visual presentation and online/local policies.
- `packages/sdl3` becomes simpler (no seat-stealing heuristics in C), and games that do not opt into `packages/input` can use a tiny `input.default_frame()` adapter preserving existing 4-seat ergonomics.

## As Built (Ring 1)
- **One step, two inputs.** `SeatManager.step(raw_pads, frame, real_dt)` takes the 8 `RawPadState` beside the frame. `frame.seats[0]` is the keyboard and mouse; seats 1 to 3 of the frame are not read. The result has `frame` for the game and `ui` for the prompt, because a seat without its pad still has to reach the prompt's buttons with the keyboard.
- **The seat is empty at once, the pause waits.** `Disconnected` begins, and input ends, in the step that misses the pad. Event, pause and prompt come when `elapsed_real` reaches `debounce_ms`. A pad that is back before that has its seat without a prompt.
- **Spare pads** are those at no seat, at a seat that has not joined, or beside a seat 0 that plays with the keyboard. The same pad is known by its fingerprint and only when it arrives, so a second pad of the same make does not jump into the seat. Pads without a fingerprint need a press.
- **A press is a new press.** A button that is down when a pad arrives confirms nothing. When the prompt closes, held buttons are masked for every seat, also for the one that pressed "resume" for somebody else.
- **`Countdown(n)`** is in seconds and runs once every seat has its device.
- **The world's pause.** `ClockTree` has one pause switch for each clock, not bits. `apply_to_clocks` therefore remembers what the switch was and puts it back. A game that changes its own pause under a prompt calls `SeatManager.set_world_paused`; a direct `ClockTree.set_paused` would be overwritten.
- **`SeatManager` can be in `GameState`.** It holds fixed arrays, and packs, migrates and encodes as lists.
- **`input_ui`** draws in a `ui.View<input.PromptAction>` of its own. `packages/ui` has no pictures in its text yet, so a prompt is the label of the button in brackets: `[Cross]`. Buttons that give a seat away appear 600 ms after the loss, so that whoever hammers a button does not send a partner home. A banner has a button only for seat 0.
- **Open:** raw pads from `packages/sdl3`, `VirtualPad` identities, raw pads in tapes, and the `pad.disconnect` and `pad.reconnect` commands of `packages/runner`. Until then `input.default_frame` returns the frame that `sdl3` fills today.
