# Interfaces: packages/ui

Declare the whole view anew each frame, in on_draw or draw:

  v.begin(w, h, safe)
  v.stage("menu", ui.StageSpec {}) { mut v =>          // 1920 by 1080 on any screen; the pointer follows
      v.anchor("box", .Center, ui.Insets.zero()) { mut v =>
          v.transform("tilt", core.Transform2D.skew_deg(-8.0, 0.0), core.V2.new(0.5, 0.5)) { mut v =>
              v.col("list", ui.Box { gap: 12.0, style: theme.panel() }) { mut v =>
                  v.button("play", "Play", ui.Box { style: theme.button(v.ctx.fonts) }, .Play)
                  v.slider("music", "Music", "70 %", 0.7, 0.05, { x => .Music(x) })
              }
          }
      }
  }
  v.finish_draws(seats, mut msgs)      // seats: ui.NavTracker.sample(input.seats[i])
  v.ctx.draws.submit()                // needs platform.Render; before render_frame

- finish(seats, mut msgs, mut quads) gives the older quads for render_frame: upright boxes and text only.
- Containers: row, col, grid, overlay, anchor, pane (split screen, one seat each), pin_world, stage, transform, clip_rect, clip_shape (a mask in any shape), scroll.
- Widgets: text, rich (from text.Kit), button, pressable, image, bar, rect, stepper, slider, toggle, tabs, text_input (call v.keyboard(input) after begin), canvas.
- Text boxes in the state: keep writing: ui.Writing = ui.Writing.new() and name: ui.TextBuf = ui.TextBuf.new("") in it; v.ctx.writing = s.writing before begin, s.writing = v.ctx.writing after finish_draws, then platform.Window.set_text_input(v.editing() is .Some(_), v.editing()) in tick. Writing goes on after a reload, a rewind and in a tape. A pad ends it with confirm or cancel. Without v.keyboard a seat that writes is told (ui.no_keyboard).
- Controls you draw: v.custom_choice(key, box, ui.Choice { at, count, wrap, off }, { i => .Pick(i) }) { mut v => ...your look...; v.part("less", .Less, box) { ... }; v.part("more", .More, box) { ... } } has the keys, pad and pointer of a stepper; custom_stepper(key, box, back, on) and custom_slider(key, box, value, step, on_change) with a .Track part too. custom_button(key, box, press, left, right) is a pressable that also does something with left and right, as a row of a tree that folds. A toggle or a tab you draw is a pressable.
- v.canvas(key, box) { mut c => ... }: polygon, star, ngon, disc, wedge, gradient, polyline, curve, bezier, arc and ring. Stroke has joins, caps, dashes and progress from 0 to 1.
- Later things lie on earlier ones. A clip is an upright rectangle, also in a turned card: use clip_shape there.
- Shaders: ui.Paint.shader(platform.Render.add_ui_fx(bytes), params) in Style.paint, ImageSpec.fx or c.set_paint. Set ctx.time and ctx.reduced_motion.
- A layer over a pane's finished 3D picture, such as frost at its edges: first in that pane, v.pane("frost", rect, .None) { mut v => v.rect("r", ui.Box { w: .Fill, h: .Fill, style: ui.Style.plain().with_bg(ui.Color.white()).with_paint(frost) }) }. It comes after tone mapping and every effect of the camera, at any render scale, and its colors are what its shader wrote; box_px(f) in the shader is the pane's size in pixels.
- Fonts: ctx.fonts.add("body", metrics), then Style.font and size, or a theme: ui.ThemeTokens.from_toml(text, path, 60).
- Letters with an outline, a shadow or a text shader: Style.text_paint = ui.TextPaint.outlined(color, 3.0).with_shadow(color, 0.0, 4.0), or ui.TextPaint.shader(platform.Render.add_text_fx(bytes), params); text, button and every control draw it. In a theme: title = { font = "display", size = 64, outline = "#000", outline_px = 3, shadow_offset = [0, 4], shader = "chrome" }, after ctx.fonts.add_shader("chrome", id). It replaces the effects of text that is laid out by hand; fitting to a width, wrapping and alignment still go through text.Kit and v.rich.
- Things that go to their new place by themselves: v.motions(key, ui.Box { w: .Fill, h: .Fill }, mut s.moves, now) { ... v.glide(key, box, ui.Glide { enter_at: .Some(rect), exit: ui.Shift { y: 300.0, alpha: 0.0 } }) { ... } }. Each glide goes from where it showed to where layout puts it, comes in from where it is told, and leaves as a copy that nobody can press. Keep a ui.Motions in the state; now is the game's time.SimTime. Directions go by where things will be, the pointer by where they show. Keep the textures and fonts of what leaves loaded until it has left.
- Seats: each of four has its own focus, in v.ctx.focus. v.focus_set(key, ui.FocusSet { rule, alone: true }) { ... } is what several choose from at once, a place each; ui.NavRule { across: .Order } goes through it in the order it was declared. v.own(id, seat) is one seat's. v.seats_on(id) says whose focus is where, and ctx.sent who sent each message.
- Dialogs: v.dialog(key, open, mut state, .None) { ... } shuts off all else while open and gives each seat its focus back when shut. Keep a ui.DialogState, as a ui.ScrollState, in the state.
- Long lists: v.virtual_list(key, area, ui.ListSpec { count, row_h }, mut s.list, key_of, find_row) { mut v, i => ... } declares only the rows near the window, all of one height. s.list is a ui.ListState in your state. key_of gives a row's key, a number that goes along when the row moves, such as an entity's id; find_row is the way back, and none for a row that is gone. The focus stays on its row when that is scrolled away or moved. s.list.reveal(row) and s.list.focus_row(row, seat) bring a row into sight. If you save the state or read s.list.scroll after finish, take let list = v.id(key) right before v.virtual_list, in the same container, and call v.sync_list(list, mut s.list) after finish: outside of that container v.id(key) is the id of something else. A focus_override to a row far away needs that row in extra_rows, and its id from ui.list_row_id. packages/edit/src/outliner.blood does all of it.
- Directions without drawing: ui.nav_step(spots, from, dir, seat, rule) is what a view does.
- Mistakes are in ctx.faults, each with its fix. v.dump_tree() is the view as JSON; v.emit_debug_draws() draws every outline, clip and focus.
- examples/sandbox_ui_stage in the engine shows all of it.
