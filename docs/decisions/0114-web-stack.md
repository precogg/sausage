# ADR 0114: A Web Stack: Whole Games in the Browser, Alone and Together

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0062](0062-netlab-chaos-and-multi-peer-harness.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0079](0079-netcode.md), [ADR 0110](0110-metal-shaders-by-default.md)
- **Amends:** [ADR 0074](0074-core-and-optional-modules.md): the future `physics_box3d` and `box3d` over the C library become one Ring 1 package over `bbox3d` (on acceptance)

## Open questions

1. **Own frame loop instead of JSPI?** bgpu's own page stops WebAssembly to wait for the browser (JSPI), which [caniuse](https://caniuse.com/wf-wasm-jspi) lists for Chrome and Edge only. If the page does all waiting before the game starts and then calls one function per frame, JSPI is not needed. It costs a second form of a game's main loop. *(Recommended: yes. It worked in a trial, see [Evidence](#evidence).)*
2. **`bbox3d` as the physics of web games?** The other way is to compile Jolt with Emscripten, which keeps one feel everywhere but brings a second toolchain and C++ into the page. A game on `bbox3d` has to be tuned for it, and `SixDof` joints are missing. *(Recommended: `bbox3d`, and also as a choice for native games.)*
3. **Browser play over WebRTC first, WebTransport later?** WebRTC lets one player's tab be the host, as in our netcode today. WebTransport needs a dedicated server, which no Sausage game has yet. *(Recommended: WebRTC first; WebTransport stays `undecided` until a game wants dedicated servers.)*
4. **Who runs the rendezvous and relay servers?** Two browsers need a small server to find each other, and some pairs of networks need a relay (TURN) that carries all their traffic. *(Recommended: Sausage ships a small rendezvous server for each game to run, and takes the relay's address and login from the game. We host neither.)*
5. **Stop after slice 3 if it falls short?** The libraries are days old. *(Recommended: yes. Slices 4 to 8 start only when slice 3 meets its proof.)*

## Context

Sausage draws through `SDL_GPU` ([device](../../packages/sdl3/csrc/gpu.c)), simulates with Jolt and talks over ENet. None of the three reaches a browser as we use it:

- **`SDL_GPU`:** we vendor SDL 3.4.23, which has Vulkan, Direct3D 12 and Metal. An [experimental WebGPU backend](https://github.com/libsdl-org/SDL/pull/16020) was merged on 2026-11-28 for a later release. Its author lists busy waiting, a leak and missing thread safety, and it [requires Asyncify](https://github.com/libsdl-org/SDL/pull/16853).
- **Jolt and our C shims** need a libc, which Blood's `wasm32-unknown-unknown` target does not have.
- **ENet** needs UDP sockets, which a page cannot open.

The rest is in good shape for it. Games reach all of this through services in [`packages/platform`](../../packages/platform/src/services.blood), and only a game's `app/` says which layers implement them. Shaders are WGSL already.

Three libraries in pure Blood now fill the gaps: [bgpu](https://github.com/Joseluk/bgpu), a port of wgpu by the author of `bnaga`; [bbox3d](https://github.com/Joseluk/bbox3d), a rework of Box3D; and [baudio](https://github.com/Joseluk/baudio), a mixer with a browser bridge.

### What other engines do

- **Godot 4** first required threads on the web, and so the headers for cross-origin isolation. Authors often [cannot set these on game portals](https://godotengine.org/article/progress-report-web-export-in-4-3/). Since 4.3 a build without threads exists, and it is [the preferred default](https://docs.godotengine.org/en/stable/tutorials/export/exporting_for_web.html), at the price of worse audio latency. We adopt: no threads.
- **Unity** [says](https://docs.unity3d.com/Manual/WebGPU-limitations.html) that not all devices have WebGPU and that texture formats differ by browser. Its users mostly complain about [memory on iOS Safari](https://discussions.unity.com/t/webgl-memory-increment-issue-and-crash-on-ios/894771), where the page just reloads. We adopt: a memory budget, and no promise for phones.
- **Bevy** offers WebGL2 and WebGPU, and [kept WebGL2 as the default](https://bevy.org/news/bevy-webgpu/) for reach. We reject WebGL2: it would be a third shader dialect and a second set of limits for the renderer.
- **Thin evidence:** the Unity threads are anecdotes from users, and the Bevy post is from 2023.

### Evidence

Tried on 2026-12-28 on Linux with Blood 0.0.25, bgpu 0.1.4 (`b8861d3`) and bbox3d 0.2.3 (`324e58d`). The trial code is not in the repository; slices 1 to 3 repeat it as tests.

| Question | Result |
|---|---|
| Does our renderer compile to WebAssembly? | Yes, unchanged. `render`, `gpu`, `platform` and `core` over `gpu.Probe` ran 3 frames in Node, with no imports from the host. 1.8 MB, 0.5 MB with gzip |
| Does `bbox3d`? | Yes, with no imports. 1.1 MB, 0.4 MB with gzip |
| Same result as native? | One scene, 512 boxes for 300 steps: the height of the last box has the same 32 bits. No other value was compared |
| How much slower? | That scene took 66 to 69 ms in Node and 17 to 19 ms native: about 3.7 times |
| Does bgpu draw without JSPI? | Yes. With `WebAssembly.Suspending` and `promising` deleted from the page, 120 frames of a triangle, one call each, gave no errors, and exactly the expected half of the pixels. Only the adapter and the device had to be awaited, before the start |
| How large is bgpu? | The triangle is 4.2 MB, 1.5 MB with gzip. Shader validation is part of it |

**Not shown by this:** the triangle was drawn with a software adapter in headless Chromium, into a texture that stood in for the canvas. There a WebGPU canvas loses its device even in a page without WebAssembly. No real GPU, no visible canvas, no Firefox and no Safari were tried.

## Decision

### 1. The stack is what `app/` depends on

A game gets a second program for the web, a package such as `web/`, next to `app/`:

```toml
[targets]
ship = "app"
web = "web"
```

Its `package.blood` says which backends it uses, as ADR 0074 (Rule C) wants. There is no `stack = "web"` switch that could disagree with it. `sausage new --web` writes both programs.

| Service | Native | Web | Ring | Tier |
|---|---|---|---|---|
| `Gpu` | `sdl3` | **`gpu_bgpu`** over bgpu | 2 | Optional |
| `Physics` | `jolt` | **`box3d`** over bbox3d | 1, as it has no FFI | Optional |
| `Window`, `Input`, `Host`, `Assets`, `AssetLoader`, `SaveStore`, `OptionStore` | `sdl3`, `assets` | **`web`** | 2 | Optional |
| `Audio` | `audio` | **`web_audio`** over baudio | 2 | Optional |
| `Net`, `Sockets`, `Online` | `net`, `steam` | **`net_web`** over WebRTC | 2 | Optional |

- **`box3d` and `gpu_bgpu` also run natively.** So most of their tests need no browser, and a native game may choose them.
- **`sausage check`** refuses a web program that reaches a package with native archives (`check.not_for_web`), and names the web package to use.
- **`sausage build --web`** writes a folder of static files: `index.html`, the module, the page's script and the packs. **`sausage run --web`** serves it on localhost.
- **Versions are pinned** by tag, commit and hash in `package.lock`, as `bnaga` is. `cook` and `gpu_bgpu` must use the same `bnaga`.

### 2. One call per frame, and no waiting

The page awaits everything that takes a promise: the adapter, the device, the module and the first pack. Then it calls the game:

```text
sausage_start() -> handle      once
sausage_frame(handle, now_ms)  from requestAnimationFrame
sausage_stop(handle)           when the page is left
```

`web.Loop` holds what a native `play` keeps on its stack, in `std.hot` boxes. bgpu's `Device` is linear, so it is taken out with `try_box_claim` and put back with `box_put`, as `bgpu-native` does. `core.FixedStep` already limits how many steps one late frame may run.

What would block follows these rules:

- **`Gpu.read_texture`** returns 0, with `gpu.cannot_wait` from `failure`. Only the renderer's search for z-fighting uses it today ([fights.blood](../../packages/render/src/fights.blood)).
- **`Gpu.pipeline_state`** with `wait` answers `Made` as soon as the browser took the description. The browser may still stall at the first draw, so boot draws once with each pipeline.
- **WebGPU's own errors come late.** They are kept, and the next `failure` has them.

### 3. Drawing: `packages/gpu_bgpu`

- **Shaders:** `cook` gets a fourth format, `wgsl`, beside `spirv`, `msl` and `dxil`. `bnaga` writes it with the bindings that this backend expects, so authors still write `@slot(n)`. `ShaderFormat.Wgsl` and `GpuDriver.WebGpu` are added at the end of their enums, so older numbers keep their meaning. A web build ships only `wgsl`.
- **Uniforms:** `DrawCall`'s runs of words go into one ring buffer per frame, bound with dynamic offsets that are multiples of 256 bytes.
- **Differences told through `GpuCaps`:** 1 or 4 samples per pixel only. `Rg11b10Float` as a target is an optional feature in WebGPU; without it the texture is refused with a diagnostic.
- **Mipmaps** are drawn by the backend, as WebGPU does not make them.
- **PNG files** are decoded by the page before they are asked for, through `AssetLoader`. `create_texture_from_png` uses a decoder in Blood.

### 4. Physics: `packages/box3d`

It implements all of `Physics`, in batches and with the same ids and refusals. What does not map one to one:

| Contract | In bbox3d |
|---|---|
| `Fixed`, `Hinge`, `SwingTwist` | weld, revolute, spherical with cone and twist limits |
| `SixDof` | **Missing.** Refused with `physics.unsupported_joint`. [`cook`](../../packages/cook/src/rig.blood) makes one for each rig joint with uneven limits, and [`human`](../../packages/human/src/traversal.blood) for climbing hands |
| `set_pairs`, `group` | the `should_collide` hook, and negative group numbers |
| `Upright` | a dynamic body with fixed rotation |
| Snapshots | `World.save_state` and `load_state`, in a format of its own. Neither engine reads the other's |

A shared contract, `physics_contract.check_world`, runs against Jolt and `box3d`. It checks promises (ids, refusals, contacts in order, `clear`, zero allocations per step), not equal motion. Ragdolls will feel different.

### 5. The page: `packages/web` and `packages/web_audio`

- **No threads,** so no special headers, and any static host or game portal works. `effort` and `jobs` run on the one thread.
- **Input:** keyboard by physical key, mouse, touch as a pointer, and pads through the browser's Gamepad API. `key_label` is empty where the browser does not tell the layout.
- **Assets:** the first pack loads before the start, behind a progress bar in HTML. Others load on demand; `AssetLoader` already answers later.
- **Saves:** read from IndexedDB into memory before the start, and written behind. `poll_status` says `Ok` only once the browser has stored them. A player can still clear them, and some browsers do so by themselves, so games should offer export.
- **Audio:** baudio runs in an AudioWorklet as a module of its own. It starts at the first click or key, as browsers demand. A bus rack that it cannot build is refused with a diagnostic, not dropped.
- **The page's script** is part of the product, not a repository script. It is TypeScript, bundled by `bun` at release, with no packages.
- **Inspection:** `web.Stats` (frame time, memory, late errors, adapter, bytes loaded) as text and JSON, also as `sausage.stats()` in the browser's console.

### 6. Together: `packages/net_web`

Our netcode has one host with authority and guests without physics (ADR 0079). WebRTC data channels fit that: a tab can be the host, and the traffic is always encrypted.

- **The services stay as they are.** Each peer has two data channels: one reliable and ordered, one unordered with `maxRetransmits: 0`. A small header keeps the channels and the order that `send_unreliable` promises, as `steam.Relay` does. It must pass `netlab.check_transport`.
- **Meeting:** a room is a lobby of `platform.Online`, as with Steam ([ADR 0068](0068-steamworks-shim.md)). `create_lobby` asks the rendezvous server for one. Its `u64` id is shown to players as a short code such as `K7QF2M`, and a link with `?room=K7QF2M` arrives as `JoinRequested`. `Sockets.host` then listens in that room, and `connect("room:K7QF2M", 0)` joins it. The server passes on only the messages that set up a connection and the lobby's few data keys, never game traffic. What a storefront has and a room has not (friends, invitations, presence, public search) is refused or empty.
- **The server** is `tools/rendezvous.ts`, run by `bun`. It limits rooms per address, members per room, message size and a room's age, and keeps nothing on disk.
- **Trust:** what a peer sends is as hostile as over ENet, and goes through the same checks in `netcode`. The host is trusted. `account_of` is 0. Peers can learn each other's IP address unless the game sets `relay_only`, which needs a relay.
- **A hidden tab** gets no animation frames, and [Chrome limits its timers](https://developer.chrome.com/blog/timer-throttling-in-chrome-88) to about one per second, even with an open data channel. A host that switches tabs would freeze the match. So a hosting page takes its ticks from a worker's messages while it is hidden. Whether every browser leaves these alone is not known; slice 6 measures it. If not, guests see "the host is away" instead of a broken match.
- **Browser and native players cannot meet yet.** ENet and Steam do not speak WebRTC. A dedicated native host over WebTransport would join them. Blood has QUIC and HTTP/3 with datagrams, but on macOS and Linux only, with `ngtcp2` and OpenSSL as new native dependencies, and has no WebTransport sessions that we could find. It is slice 9, `undecided`.

### 7. Development stays native

`sausage dev` keeps its window, reloads and loops. Its runner links Jolt today ([package.blood](../../packages/runner/package.blood)), so a web game would be tuned on the wrong engine. It gets `box3d` through ADR 0074's Rule D when the web program depends on it. Code does not reload inside the browser.

### Budgets

For the example of slice 3, as proofs and not only as wishes:

- Code at most 3 MB with gzip, and the first pack at most 7 MB.
- At most 512 MB of WebAssembly memory.
- 60 frames per second at 1280x720 on a laptop with an integrated GPU, in Chrome.
- No heap allocation in a steady tick (`@budget(max_heap_allocs: 0)`), measured natively.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/box3d`, the shared physics contract | — | Contract passes on Jolt and `box3d`; 512 boxes give the same bits native and in WebAssembly, for all bodies; zero allocations per step | planned |
| 2 | `packages/gpu_bgpu` on native Vulkan, `wgsl` in `cook` | — | `render_proof` matches the SDL_GPU picture within 2 of 255; frame times of both side by side | planned |
| 3 | `packages/web`, `sausage build --web` and `run --web`, `check.not_for_web`, `examples/sandbox_web` with physics and UI | 1, 2 | Runs on a visible canvas and a real GPU in Chrome, Firefox and Safari, or the ADR says which one fails and why; budgets met. **Go or stop** | planned |
| 4 | `packages/web_audio` | 3 | A scripted mix matches its native one; sound starts at the first click in each browser | planned |
| 5 | Saves, options, packs on demand | 3 | A save survives closing the tab right after `Ok`; a full or refused store gives a diagnostic | planned |
| 6 | `packages/net_web`, `tools/rendezvous.ts` | 3 | `netlab.check_transport` passes between two tabs; `sandbox_netcode` runs with a tab as host and 7 guests; a hidden host tab is measured for 10 minutes | planned |
| 7 | Relay, `relay_only`, limits of the rendezvous server | 6 | Two networks without a direct way meet over a relay; hostile messages and floods are refused | planned |
| 8 | `sausage dev` with `box3d`, `sausage new --web`, guide text | 3 | `dev_proof` scenario: reload and loop on `box3d` | planned |
| 9 | WebTransport to a dedicated native host | 6 | To be written when a game wants it | undecided |

Slices 1 and 2 are useful without the web and can be built side by side. The merger adds a browser platform to `compat/checks.toml` with slice 3.

## Alternatives considered

- **`SDL_GPU` on its new WebGPU backend, with Emscripten.** One backend everywhere. But it is experimental and unreleased, needs Asyncify, and Blood targets `wasm32-unknown-unknown`, not Emscripten.
- **bgpu for native games too, in place of `SDL_GPU`.** One graphics API at last. But bgpu's repository dates from 2026-12-22, and our Vulkan and Metal paths work and are proven. Slice 2 gives the numbers to ask again later.
- **Calls to WebGPU without bgpu.** Our `Gpu` contract is small, and it would save most of bgpu's 1.5 MB. But we would write and check our own binding, and native tests of the same code would be gone. This is the way out if size fails slice 3.
- **Jolt through Emscripten.** See open question 2.
- **WebSockets for play.** They work everywhere and need no relay. But one lost packet delays all behind it, and they need a server that carries all traffic.
- **WebTransport first.** Better for dedicated servers, but no player's tab can be a host, and TLS certificates and new native libraries come first.
- **Streaming the picture from a server.** Costs a GPU per player.

## Limits & risks

- **Pre-mortem, the libraries stop or change:** one person wrote all three, within days. *Mitigation:* pins, one package around each, the shared contracts, and an MIT licence that allows a fork. Slices 1 and 2 come before anything that only the web needs.
- **Pre-mortem, it runs in Chrome only:** then most of the reach is gone. *Mitigation:* slice 3 tries three browsers and is where we stop. Dropping JSPI removes the one blocker that we know.
- **Pre-mortem, two games in one:** a team tunes on Jolt and ships on `box3d`. *Mitigation:* slice 8, and advice in the guide to use one physics engine for all of a game's targets.
- **Pre-mortem, nobody can join:** some networks allow no direct connection. *Mitigation:* a diagnostic that says so (`net.no_route`) and suggests a relay. How many players that affects is unknown to us.
- **Speed:** WebAssembly took 3.7 times as long for physics, on one thread. Large ragdoll scenes such as Ragball's are not promised.
- **Not in this ADR:** phones, WebGL2, threads, voice, mods, Steam features, and matches between browser and native players.
- **Security:** a page runs in the browser's sandbox and needs `wasm-unsafe-eval` if its site sets a content policy. The rendezvous server is the only new thing that listens on the internet.

## As built *(departures, measurements and surprises only; seed `### Slice N` on acceptance)*
