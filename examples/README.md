# Examples

All 23 examples in `examples/`, grouped by how they are run. Build native dependencies once from the repository root (`bun tools/build_deps.ts` and `blood pkg fetch`) before running them.

## Standalone Sausage projects

These are complete game projects with their own `sausage.toml` and `workspace.blood` (not workspace members of the engine root). Run them with `sausage` from inside each folder:

| Example | What it demonstrates | Run |
|---|---|---|
| [`fireflies`](fireflies/README.md) | Small complete 4-player game built on the exact `sausage new` spine (`sausage guide spine`) | `cd examples/fireflies && ../../build/sausage dev` |
| [`sandbox_scene`](sandbox_scene/README.md) | Dual-parity `.bp.toml`/`.scene.toml` blueprints, live 3-way merge, scene physics, 3D nav baking, steppable jobs, and `sausage editor` | `cd examples/sandbox_scene && ../../build/sausage dev` |
| [`sandbox_nav`](sandbox_nav/README.md) | Two-floor house with doors, ladders, off-mesh links, flow-field swarms, and navigation overlays | `cd examples/sandbox_nav && ../../build/sausage dev` |
| [`sandbox_touch`](sandbox_touch/README.md) | Sticks, a map to pinch and a list for fingers, in a browser and as an app for Android, and what to try by hand on a phone | `cd examples/sandbox_touch && ../../build/sausage run --web` |
| [`touch_round`](touch_round/README.md) | A round that is played with fingers: a view, a stick and a button on the glass, and the world, with `sausage touch` in place of a touch screen | `cd examples/touch_round && ../../build/sausage dev` |
| [`sandbox_android`](sandbox_android/README.md) | Flat Android app that keeps its texture while its windows go and come, without Gradle or Java | `cd examples/sandbox_android && ../../build/sausage build --target quest` |

*(For a full multi-arena showcase game built the same way, see [`games/ragball/`](../games/ragball/README.md).)*

## Engine sandboxes & feature labs

Workspace members built and run directly from the repository root with `blood run examples/<name>`:

| Example | What it demonstrates |
|---|---|
| [`sandbox_human`](sandbox_human/README.md) | Parametric humanoid figures (presets, wardrobe, faces, accessories, held props), active-ragdoll locomotion, jumping, traversal, mantling, and moving platforms |
| [`sandbox_ragdoll`](sandbox_ragdoll/) | Articulated active-ragdoll lab and physics oracle |
| [`render_proof`](render_proof/) | Custom `.saus.wgsl` surface shaders, glass (`-- --glass`), mesh batching (`-- --batches`), offscreen render targets in UI, and frame-load benchmarks |
| [`sandbox_render_graph`](sandbox_render_graph/) | Custom low-level render graph directly on `packages/gpu` |
| [`geo_proof`](geo_proof/) | Procedural 3D architecture built in Ring 0 with `packages/geo`, rendered from six sides |
| [`sandbox_ui_seats`](sandbox_ui_seats/) | 4-seat split-screen and shared couch focus navigation in `packages/ui` |
| [`sandbox_ui_stage`](sandbox_ui_stage/) | 2D UI stages, affine transforms, vector canvases, masks, text controls, and themes |
| [`sandbox_ui_kit`](sandbox_ui_kit/) | A reading room of `packages/ui_kit` and `packages/ui`: a table of 100,000 rows, a page with links, a search and notes; checks itself on the GPU at densities 1 and 2, and opens a window with `-- --window` |
| [`sandbox_audio`](sandbox_audio/) | Multi-bus audio mixer, DSP, and offline sample verification (`SDL_AUDIO_DRIVER=dummy` for headless) |
| [`sandbox_net_chaos`](sandbox_net_chaos/) | Host + 3 guests synchronized over `netlab.Chaos` at 100 ms RTT and 2% packet loss |
| [`sandbox_netcode`](sandbox_netcode/) | Full `packages/netcode` session: 8 machines, 22 figures, packet loss, and rewind over both `netlab` and live ENet |
| [`sandbox_voice`](sandbox_voice/) | Spatial/radio voice comms through Opus over a lossy link (`bun tools/build_deps.ts --with voice`) |
| [`nav_shapes`](nav_shapes/) | `packages/nav_bake` stress test across 6,216 ramps, stairs, bridges, walls, and 1,000 heaps |
| [`native_backends`](native_backends/) | Headless smoke test combining JoltPhysics, ENet, and `SDL_GPU` in one binary |

## Internal proofs & test harnesses

| Example | Purpose |
|---|---|
| [`hot_reload`](hot_reload/) | Low-level `cdylib` hot-reload seam proof (`core.HotState` + `packages/host`) |
| [`dev_proof`](dev_proof/) | End-to-end integration proof driving `sausage dev`, live code/asset reload, DVR, editor, and engine version isolation (run specific scenarios, e.g. `blood run examples/dev_proof -- --code`) |
| [`pack_finder`](pack_finder/) | Malformed `.patty` pack fuzz/corpus harness for `packages/assets` |
