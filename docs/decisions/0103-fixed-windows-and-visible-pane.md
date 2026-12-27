# ADR 0103: Fixed windows and the visible pane of a UI stage

- **Date:** 2026-12-26
- **Status:** Proposed
- **Built:** yes
- **Builds on:** [ADR 0029](0029-window-and-cursor.md)

## Context

The SDL backend in `packages/sdl3/csrc/sdl3_shim.c` always enables
interactive resizing. Games with a choice of windowed and fullscreen modes
may want to own the windowed size themselves. The dev runner needs to
exercise the same choice.

Even a fixed window can change its drawable area. A fitted stage keeps
its design rectangle centered. In `packages/ui/src/view.blood`, anchors
stay inside that design and the safe area, while the camera picture
already accounts for all the space around it. An edge bar needs that
second rectangle for drawing and input.

## Decision

- Ring 2, Core, native host lifetime. Add a trailing `resizable` argument
  to `sdl3.Session.open`, default true. Pass it to SDL at creation.
  The game can still change modes and receive new pixel dimensions.
- Ring 2, Dev, host lifetime. Forward `sausage dev --fixed-window` to
  the runner. No guest ABI, state or reload changes.
- Ring 1, Core, reloadable UI. Expose `View.picture()` as a read of
  the current pane in stage coordinates. It allocates nothing and leaves
  fitting, safe anchors, clipping and hit testing unchanged. Place
  decorative edges against this rectangle and keep important controls
  clear of unsafe insets.

## Limits & risks

A desktop can impose a different size. A layout that relies on a fixed
aspect ratio would still break. The UI test in `space_tests.blood`
clicks a bottom bar beyond the fitted design on both tall and wide
outputs. The CLI and runner tests cover the opt-in and default.
The window policy changes only when the host starts.
