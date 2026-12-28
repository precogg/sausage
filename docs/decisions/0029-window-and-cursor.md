# ADR 0029: Window, Display, and Cursor Niceties

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0006](0006-native-backends-as-built.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0014](0014-game-options.md), [ADR 0028](0028-save-data-and-storage-paths.md)

## Context

Desktop players notice missing window and cursor polish within seconds: exclusive fullscreen blackouts on Alt-Tab, windows spawning off-screen after unplugging a second monitor, blurry or 2×-misaligned UI clicks on HiDPI/Retina displays, trapped cursors on focus loss or pause, GPU fans screaming while minimized, and screensavers kicking in during gamepad-only play.

Inspecting `packages/sdl3` also reveals a latent HiDPI bug: `sausage_sdl_create` omits `SDL_WINDOW_HIGH_PIXEL_DENSITY`, and `sausage_sdl_poll_input` reads `SDL_GetMouseState` in **logical points** while `view_w/h`, `Viewport`, and `UiQuad` are in **swapchain physical pixels**. Meanwhile, `SDL_EVENT_QUIT` hard-sets `InputFrame.quit = 1` with no close-request interception, and `gpu.c` does not expose `SDL_SetGPUSwapchainParameters` for VSync / Mailbox / Immediate present modes.

## Decision

Introduce a unified Ring 1 **`platform.Window`** service (including display queries and cursor control), backed by Ring 2 **`sdl3.Window`** and a pure Ring 1 **`platform.WindowProbe`** for headless tests.

### 1. Clean Split with Options ([ADR 0014](0014-game-options.md))

- **`packages/options` owns intent & persistence:** Desired `VideoOptions` (`Windowed | Borderless | Exclusive`, resolution, preferred monitor, `PresentMode: VSync | Mailbox | Immediate`, `fps_cap`, `background_fps_cap`, `mute_on_unfocus`, `pause_on_unfocus`) and last-known `WindowRect` in `StorageLayout.config_dir` ([ADR 0028](0028-save-data-and-storage-paths.md)). **Borderless desktop fullscreen** (`SDL_SetWindowFullscreenMode(w, NULL)`) is the default fullscreen mode for instant Alt-Tab.
- **`platform.Window` owns execution, validation, and live truth:**
  - `displays(mut out: [DisplayInfo]) -> u32` reports connected monitors (name, physical bounds, usable bounds, refresh rate, content scale).
  - Applies mode/rect with **Postel safe fallback**: if a saved monitor was unplugged or a saved rect falls outside usable bounds (`SDL_GetDisplayUsableBounds`), clamps and centers onto the primary display and emits a non-fatal `core.Diagnostic` (never spawns off-screen).
  - `state() -> WindowState` returns authoritative pixel size, logical size, `pixel_density`, `content_scale`, `focused`, `minimized`, `occluded`, `active_display`, `mode`, `present_mode`, `keep_awake`, `desired_cursor`, and `effective_cursor`.
  - `poll_events(mut out: [WindowEvent]) -> u32` emits batched events: `Resized`, `DisplayScaleChanged`, `DisplayChanged`, `FocusChanged`, `Minimized`, `Occluded`, `CloseRequested`.
  - `WindowEvent`s are host/presentation-side and are **not** recorded into deterministic gameplay loop-tapes—resizing or Alt-Tabbing never breaks replay determinism.

### 2. Canonical HiDPI Coordinate Rule

- Enable `SDL_WINDOW_HIGH_PIXEL_DENSITY` in `packages/sdl3/csrc/sdl3_shim.c`.
- **Physical pixels everywhere in `platform.Render` & `SeatInput`:** `sdl3_shim.c` multiplies `SDL_GetMouseState` by `SDL_GetWindowPixelDensity()` so `SeatInput.mouse_x/y`, `platform.Viewport`, and `platform.UiQuad` all share one consistent physical-pixel coordinate space with zero shader changes in `packages/render`.
- `packages/ui` scales layout metrics and font sizes by `window.state().content_scale * access.ui_scale`, updating smoothly on `DisplayScaleChanged` (e.g., dragging a window between a 100% and 200% monitor).

### 3. Cursor State Machine and Hardware Cursor Registry

- **`CursorMode`:** `Normal` | `Hidden` | `Confined(Option<core.Rect>)` (`SDL_SetWindowMouseRect`) | `LockedRelative` (`SDL_SetWindowRelativeMouseMode`, delivering unbounded `mouse_dx`/`mouse_dy`).
- **Desired vs. Effective mode (never traps the player):**
  - The game declares its *desired* `CursorMode`.
  - Host overrides (`!focused`, `dev_overlay_open`, `game_halted`) automatically force the *effective* mode to `Normal`, immediately releasing grab/relative lock on Alt-Tab, `sausage dev` `ask` cards, or traps without fighting game state.
  - **Click-to-recapture default:** Regaining focus keeps `effective_cursor == .Normal` until the player clicks inside the client area (or resumes), avoiding Linux/Wayland and macOS title-bar drag races.
- **Custom cursors:** `create_cursor(rgba, w, h, hot_x, hot_y) -> CursorId`, `add_cursor_variant(id, scale_2x_rgba, ...)` (backed by `SDL_AddSurfaceAlternateImage` for crisp 200% hardware cursors), `set_cursor(id)`, and `set_system_cursor(SystemCursor)`. Hardware cursors are the default (zero frame lag), with an opt-in software-cursor `UiQuad` fallback for animated/shader cursors. `CursorId` is an opaque host-owned handle surviving hot-reload.

### 4. Desktop Quality-of-Life Niceties

- **Close-request interception:** `SDL_EVENT_WINDOW_CLOSE_REQUESTED` emits `WindowEvent.CloseRequested`. If the game opts into `set_intercept_close(true)`, it can prompt for unsaved changes and call `Window.confirm_close()` when ready (default `false` closes immediately; `sausage dev` `Ctrl+C` / stdin `quit` always exits immediately).
- **Attention flash:** `Window.flash(Brief | UntilFocused | Cancel)` promotes existing `SDL_FlashWindow` to a Ring 1 service method (no-ops when focused or headless).
- **Screensaver / idle-sleep inhibition:** `Window.set_keep_awake(active: bool)` (`SDL_DisableScreenSaver` / `SDL_EnableScreenSaver`). Host default keeps the display awake during active focused play (including gamepad-only play) and re-enables sleep when paused, unfocused, or minimized.
- **Window title & icon:** `set_title(title: str)` and `set_icon(rgba, w, h)`.
- **Background politeness:** Host loop wires `FocusChanged(false)` / `Minimized(true)` / `Occluded(true)` to `options.mute_on_unfocus`, `options.pause_on_unfocus`, skipping GPU draws when minimized/occluded, and capping unfocused pacing to `background_fps_cap` (default 30 Hz).
- **Zero-alloc hot path:** `state()`, `poll_events(mut out)`, and `set_cursor_mode(...)` take fixed slices / `Copy` structs (`@budget(max_heap_allocs: 0)`).

### 5. Observability and Headless Testing

- `WindowState` (`@derive(Copy, std.Json)`) is published under `"window"` in `.sausage/dev/state.json`.
- `platform.WindowProbe` (pure Ring 1, `std.hot` box pattern matching `AudioProbe`) lets headless tests inject `FocusChanged`, `Minimized`, `DisplayScaleChanged`, `CloseRequested`, and monitor disconnects to verify audio muting, cursor release, close prompts, and off-screen rect clamping deterministically.

## Consequences

- Fixes the latent HiDPI mouse-vs-swapchain mismatch before Retina/fractional-scale UI ships.
- Unifies window, display, present-mode, and cursor control into one lean `platform.Window` service forwarded cleanly through `guest.Table`.
- Delivers expected PC polish (instant Alt-Tab, safe multi-monitor restore, click-to-recapture, background FPS cap, close interception, gamepad keep-awake) out of the box.
