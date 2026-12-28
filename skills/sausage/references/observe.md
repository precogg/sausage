# Headless Observability & Multimodal Visuals

- Game Tape: structured per-tick NDJSON/binary log with actor queries and first-divergence diff_tapes().
- UI Tree Dump: View.dump_tree() exports rects, labels, and multi-seat focus as JSON.
- Audio Probe: platform.AudioProbe has every cue with its tick, without a device. See the topic audio.
- Contact Sheets: observe.compose_sheet(observe.Pen.pixels(), tiles) puts pictures side by side, each under its label and subtitle; Sheet.tiles says where each is. observe.Pen.new(text.read_font(bytes)?) writes in a monospaced font instead. observe.diff_frames() shows where two pictures differ.
- States: observe.state_at(json, "actors[3].pos")? reads one path, observe.state_rows(json, observe.StateQuery { find: "pos.x", room: 50u64 })? a part of the tree, and observe.diff_states(a, b)? the fields that differ. `sausage dvr state` and `sausage dvr diff` do it for the running game.
- Turntable: observe.turntable_cameras(observe.Turntable { bounds })? gives six cameras around a box, by name. Render each with render_to and v.viewport(w, h), and put the pictures on a sheet.
- Video: observe.VideoWriter.open(path, observe.VideoSpec { width, height, fps, audio_rate }) pipes raw RGBA8 frames (and optional stereo f32 PCM from audio.Mixer.open(.Offline)) straight into FFmpeg for .mp4, .webm, or .gif without temporary PNGs.
