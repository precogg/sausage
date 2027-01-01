# Wobbly character lab

From the repository root, run `blood run examples/sandbox_human` after the native dependencies are built. On a headless Linux machine with Vulkan, use `xvfb-run -a blood run examples/sandbox_human`.

The default run builds `human.wobbly()` in memory, validates the skinned GSM2 bytes with the renderer and prints `human.inspect(figure)` as JSON. Each file is regenerated on every run.

| Output | Review |
|---|---|
| `/tmp/sausage_wobbly.png` | Five full-body angles and a close portrait in the reference colors |
| `/tmp/sausage_clay.png` | The same views in a solid material for inspecting surface transitions |
| `/tmp/sausage_silhouette.png` | Black silhouette for checking readability |
| `/tmp/sausage_poses.png` | Joint overlay, wave and stride fitting poses |
| `/tmp/sausage_lineup.png` | One mesh with four palettes at about nine metres |

The lab rotates the model under fixed lighting. The skeleton overlay projects joints in front of the body. Wave and stride sample the same clips used for playback.

## Character presets

Run these from the workspace root. The first command renders the five builds at the same camera distance in three poses to `build/presets.png`, twenty-eight hand close-ups to `build/hands.png`, forty portraits to `build/faces.png` and thirty-five outfit comparisons to `build/wardrobe.png`. The other commands launch the interactive lab.

```sh
mkdir -p build
blood run examples/sandbox_human -- --presets
blood run examples/sandbox_human -- --play lean
blood run examples/sandbox_human -- --play examples/sandbox_human/scout.human.toml
blood run examples/sandbox_human -- --play examples/sandbox_human/piper.human.toml
```

Choose `standard`, `wobbly`, `lean`, `stocky` or `big`. With no argument the lab starts Wobbly. A character file starts from Standard unless it specifies a preset. Change [scout.human.toml](scout.human.toml) and relaunch to experiment. Names ignore case, spaces, underscores and hyphens.

| Setting | Choices |
|---|---|
| `head` | `round`, `oval`, `square` |
| `hands` | `fingers`, `mittens`, `stumps` |
| `digits` | 3, 4 or 5 including the thumb. Applies to `fingers` only. |
| `hand_pose` | `open`, `rounded` (default), `closed`, `handle`, `cup`, `pinch` or `point`. Applies to fingers and mittens. |
| `crown` | `cap`, `crop`, `bare`, `puffs`, `sweep`, `bob`, `bun`, `ponytail`, `braids` |
| `ears` | `round`, `pointed`, `none` |

Under `[proportions]`, each number replaces the preset value. A value of 1 means the Wobbly reference dimension.

| Setting | Range |
|---|---|
| `head_scale` | 0.72–1.20 |
| `head_width`, `head_height`, `head_depth` | 0.85–1.15 each, applied after the head shape |
| `chest_w` | 0.80–1.85 |
| `belly` | 0.72–1.65 |
| `torso_len` | 0.95–1.55 |
| `arm_len` | 0.90–1.70 |
| `leg_len` | 0.92–1.75 |
| `thickness` | 0.78–1.50 |

Add a `[face]` table to customize the resting face. Omitted fields use the values below.

```toml
[face]
eyes = "classic" # classic, bold, bright, cool, googly
mood = "happy"   # neutral, happy, focused, shocked, panic, dazed, silly, blink
nose = "button"  # button, round, none
blush = true
```

In the playable lab, press **M** to cycle through all eight moods and back to automatic reactions. **I** prints the current mood and grip along with the controller state. Automatic reactions include smiling during a wave, focusing on a run or climb, surprise in flight, panic on a stumble and a dazed look after a fall. Neutral, happy and focused faces blink briefly without changing their mouths.

The same settings are available in Blood.

```blood
let face = human.Face { eyes: .Bright, mood: .Neutral, nose: .Round }
let spec = human.Spec { face, ears: .Pointed, hands: .Fingers, digits: 4u32, hand_pose: .Open, head: .Oval, crown: .Crop, ..human.Spec.preset(.Stocky) }
let figure = human.build(spec)?
```

Use `human.parse(text)?` to read a file into the same typed spec. The sheet varies palette colors to distinguish the columns. The playable lab applies the character palette. Standard and Lean start with four digits. Wobbly and Big wear mittens. Stocky has stumps.

For empty hands, the playable lab uses `hand_pose` for idle and walking. The hands snap closed when running. A wave opens only the left hand. Both hands open for a reach or vault, close during a hang or pull, and open again for the push onto the ledge. Stumps keep one shape. The wrist and arm continue to animate through each change.

For playback, upload `figure.landmarks.grip_body(false)?` once, preload `expression(mood, blink)?` on the same landmarks and preload `grip_part(hand, pose)?` for each side and pose. The forearm and palm form one surface. Use `motion.mood(balance.phase, balance.leap.phase, balance.traversal.action)` and `motion.blink(mood)` to select the face. Draw the body, face and both forearms with the same transform and joint palette. Read `motion.grip(balance.traversal.action)` each frame or use `motion.grip()` without traversal. The single-mesh `figure.body` export retains the authored pose.

Run `bun examples/sandbox_human/motion.ts motion standard` for a four-digit wave and run in `build/standard-motion.mp4`. Replace `standard` with another preset to compare silhouettes.

Locomotion uses measured leg length, so a longer leg also increases speed. The traversal course and grip thresholds are still tuned for Wobbly.

### Girls and women in the character lab

The comparison in `build/characters.png` shows five complete character files. Each combines ordinary settings, so hairstyles, outfits and accessories can be used on any build.

| Character | Build | Customization |
|---|---|---|
| [Lina](lina.human.toml), schoolgirl | Wobbly | Bob with a flower, collared blouse, skirt and backpack |
| [Zuri](zuri.human.toml), skater | Standard | Braids, bow and hoodie |
| [Ana](ana.human.toml), runner | Lean | Ponytail, wristbands and leggings |
| [June](june.human.toml), mechanic | Stocky | Puffs, goggles, overalls and boots |
| [Vera](vera.human.toml), florist and grandmother | Big | Bun, glasses, flower and skirt |

## Eyewear, caps and shoes

Start with one of the five complete looks. Every item works on all five builds. Change `wearables` before the first TOML table and set `shoes` under `[outfit]`.

| Character file | Headwear | Eyewear | Shoes |
|---|---|---|---|
| [Kit](kit.human.toml) | Baseball cap | Heart | High-tops |
| [Nori](nori.human.toml) | Backwards cap | Hexagon | Skate |
| [Sol](sol.human.toml) | Cycling cap | Shield | Runners |
| [Ren](ren.human.toml) | Trucker | Aviator | Hiking |
| [Iris](iris.human.toml) | Flat cap | Cat-eye | Mary Janes |

```toml
preset = "standard"
crown = "braids"
wearables = ["snapback", "browline"]

[outfit]
top = "hoodie"
bottom = "cuffed"
shoes = "high_tops"
```

Run `bun examples/sandbox_human/motion.ts lookbook` for a rotating preview of all five characters in `build/lookbook.mp4`. The left view shows the whole figure. The two detail views share its pose and rotation. For a single comparison, use `blood run examples/sandbox_human -- --eyewear` or substitute a flag below. The full `--presets` run includes all four comparisons.

| Flag | Output under `build/` |
|---|---|
| `--eyewear` | `eyewear.png` and `eyewear-side.png` |
| `--caps` | `caps.png` with front, side and back views of the eight cap cuts |
| `--shoes` | `shoes.png` with all twelve pairs |
| `--styles` | `styles.png` with portraits, waves and strides |

The mesh details share swatches. Changing `gear` can recolor both a cap bill and a pair of frames.

- **Glasses.** Use `frame` for rectangular and browline rims, `top_accent` for hexagonal and aviator metalwork, and `gear` for cat-eye, heart, shield and wraparound rims. The trapezoid uses `frame` for the rim and `gear` for its lenses. Other dark lenses use `frame`. Clear frames leave the eyes visible through an open rim. Dark lenses use opaque geometry and painted highlights.
- **Caps.** Use `hat` for the crown, `gear` for contrasting panels or bills, `detail` for light panels, `top_accent` for trim and `frame` for vents. The trucker uses dark vent details on a solid shell. Hats tuck the upper hair away. Bobs and braids extend below the brim, and buns and ponytails tie at the nape.
- **Shoes.** Set `shoes` and `sole` for the main colors. Styles also use `detail` for laces and `top_accent` for straps and accents. Sandals expose the foot. Boot shafts follow the calf and the front of each shoe bends with the toes.

The shape references include [Clarity Vision Centre’s frame guide](https://www.clarityvision.ca/whats-new/glasses-frame-types-guide) for rim contours and bridges, [New Era’s fit guide](https://www.neweracap.com/blogs/stories/find-your-fit-which-new-era-cap-is-right-for-you) for crown height and visor curvature, [Altra’s sole guide](https://www.altrarunning.com/en-us/blogs/run-better-blog/what-are-rocker-bottom-shoes) for the runner profile and [G.H.BASS’s loafer guide](https://www.ghbass.com/pages/loafer-guide) for the strap over the instep.

## Wardrobe

Try [Rowan](rowan.human.toml) from the workspace root. The second command records the same outfit to `build/rowan-motion.mp4`.

```sh
blood run examples/sandbox_human -- --play examples/sandbox_human/rowan.human.toml
bun examples/sandbox_human/motion.ts motion examples/sandbox_human/rowan.human.toml
```

Mix any of the three choices independently. The first entry in each row is the default.

| Key under `[outfit]` | Options |
|---|---|
| `top` | `tee`, `hoodie`, `jacket`, `overalls`, `apron`, `bare`, `blouse` |
| `bottom` | `shorts`, `pants`, `cuffed`, `leggings`, `skirt` |
| `shoes` | `sneakers`, `boots`, `slip_on`, `high_tops`, `runners`, `skate`, `hiking`, `rain_boots`, `loafers`, `mary_janes`, `sandals`, `clogs`, `bare` |

The skirt follows the upper thighs and includes leggings in the `socks` color. Standalone leggings use `bottom`. Overalls provide the bib and straps. Choose pants for full-length overalls or shorts for shortalls. The apron uses the accent color for the bib. Bare feet also remove the socks. Outfit changes require rebuilding the skinned parts, including both forearms for long sleeves.

Under `[palette]`, write opaque RGB hex strings such as `"#abc"`, `"336699"` or `"#9360d3"`. Skin also accepts `"tan"`. Omitted colors keep their defaults.

| Group | Palette keys |
|---|---|
| Clothing | `top`, `top_accent`, `bottom`, `cuff`, `hat`, `detail` (drawstrings, buttons and cap badge) |
| Footwear | `socks`, `shoes`, `sole` |
| Character | `skin`, `hair`, `eyes`, `glint`, `blush` |

```blood
let outfit = human.Outfit { top: .Jacket, bottom: .Pants, shoes: .Boots }
let colors = human.Colors { top: 0xcc4834u32, top_accent: 0xffce60u32 }
let figure = human.build(human.Spec { outfit, colors, ..human.Spec.preset(.Stocky) })?
let pixels = human.palette(figure.landmarks.spec.colors)
```

Upload the 4×4 RGBA pixels with nearest filtering. A palette swap alone reuses the same geometry. The clothes follow the existing skeleton, with no separate cloth physics.

## Accessories and sockets

Put `wearables` at the top of the character file, before any tables. Try [Trail](trail.human.toml) with `blood run examples/sandbox_human -- --play examples/sandbox_human/trail.human.toml`. The preset run writes portraits, waves and rear strides to `build/accessories.png`.

```toml
preset = "standard"
wearables = ["hat:beanie", "glasses", "backpack", "scarf"]

[palette]
hat = "dc573e"
gear = "d04d36"
frame = "30273a"
```

For an in-game picker, iterate over `human.CLOSET` for each `(item, name)` and group by `item.socket()`. Each socket accepts one built-in item. The prefix is optional. A single string also works. A clip retains the hairstyle. A hat replaces the upper crown for that build. The `gear` color covers the pack, scarf, bands and goggle rims. The `frame` color covers glasses and straps.

| Socket | Built-in choices |
|---|---|
| `head_top` | `hat:beanie`, `hat:bucket`, `hat:chef`, `hat:top_hat`, `hat:baseball_cap`, `hat:snapback`, `hat:trucker`, `hat:dad_cap`, `hat:five_panel`, `hat:cycling_cap`, `hat:backwards_cap`, `hat:flat_cap`, `hair:bow`, `hair:flower` |
| `face` | `gear:glasses`, `gear:sunglasses`, `gear:goggles`, `gear:rectangle`, `gear:browline`, `gear:cat_eye`, `gear:hexagon`, `gear:aviator`, `gear:trapezoid`, `gear:heart`, `gear:shield`, `gear:wraparound` |
| `chin` | `face:mustache` |
| `back`, `chest_front` | `gear:backpack`, `gear:scarf` respectively |
| `left_wrist`, `right_wrist` | `gear:wristband_left`, `gear:wristband_right` respectively |

Games can use any of these sockets plus `waist`, `left_hand` and `right_hand`. Resolve the socket once. For a separate prop, compose its placement with the animated model-space joint each frame and then apply the character's world transform.

```blood
let socket = figure.socket("right_hand")?
let placement = model[socket.joint.to_u64()].then_apply(socket.place())
```

For a skinned mesh, call `figure.landmarks.bind_prop("right_hand", mut mesh)?` once on socket-local geometry in metres. This writes bind positions and rigid skin weights. Applying the animated socket transform again would double the motion. Hand and wrist +Y point toward the elbow. The other sockets use the bind axes. The skeleton view draws X in red, Y in green and Z in blue. Accessories add no colliders or cloth simulation.

## Held props

Try [Maker](maker.human.toml) with `blood run examples/sandbox_human -- --play examples/sandbox_human/maker.human.toml`. Run `--presets` for the close-ups, waves and strides in `build/props.png`.

```toml
preset = "standard"
hand_pose = "point"

[held]
left = "ball"
right = "hammer"
```

Each hand takes one item. Omit a hand or use `"none"` to leave it free. In this example both hands are occupied, so the resting point pose only appears if you remove an item.

| Item | Grip |
|---|---|
| `hammer`, `flashlight`, `cone` | `handle` wraps the fingers around a shaft |
| `ball` | `cup` curves the fingers around a sphere |
| `coin` | `pinch` brings the thumb and index finger together |

An occupied hand keeps its grip through a run or wave. Reaching, vaulting, hanging and mantling stow the props until the hands are free again. The lab swaps a prebuilt forearm and prop together. Mittens bend as a unit and stumps mount props at the tip. These are visual attachments. They have no collision, pickup or throw behavior.

In Blood, use `human.Spec { held: human.Held { right: .Hammer } }`. For a custom handle, start with an empty hand and author the mesh in metres with its grasp point at the origin and +Y toward the thumb. A shaft radius of 0.03 m fits the reference hand. Bind once before uploading the mesh.

```blood
let part = figure.landmarks.grip_part(.Right, .Handle)?
figure.landmarks.bind_grip(.Right, .Handle, mut tool)?
part.merge(tool)
```

`bind_grip` scales the geometry to the hand and applies the hand socket. For the built-ins, `grip_part` already includes the configured item when its grip matches. Use `held_part(hand, item)?` for the prop mesh alone.

## Physical pickup and throwing

The yard starts with a striped ball and a parcel. Right-click or press the left bumper to take the nearer reachable object. The ball uses the right hand and the parcel takes both. Aim with the camera. Hold left-click or the right bumper to wind up, then release to throw. The meter fills in 0.72 seconds. Use the pickup button again to drop, or reset to respawn both objects.

```sh
blood run examples/sandbox_human -- --play examples/sandbox_human/june.human.toml
bun examples/sandbox_human/motion.ts carry examples/sandbox_human/lina.human.toml
```

The recording follows the same controls through both throws. It writes `build/lina-carry.mp4`. Press **I** during interactive play for the body ID, grip, charge, target and tracking error in metres.

For a game-owned prop, register a dynamic body with its origin at the grasp centre and enable `swept` for fast throws. After the first pose capture, offer an unclaimed body to `actor.pick_up(id, .Both, blockers)`. The blocker mask should include walls and exclude the actor. The game owns selection, exclusive access and body lifetime. Release the object before removing it.

- Choose `.Left` or `.Right` for objects up to 2 kg, or `.Both` for up to 8 kg. The example parcel is 37 cm wide. Two hands aim for a fixed span, so size a custom load accordingly.
- Call `actor.wind_up(dt)` during the hold. On release, call `actor.throw_prop(direction)` with a world-space direction. A launch needs at least 0.18 seconds from pickup. Use `actor.drop_prop()` for an unpowered release.
- Continue calling `steer` or `locomote`, stepping physics and capturing the pose. The controller applies bounded impulses to the prop using measured hand positions and velocities. The object can collide with scenery and break free if obstructed. A fall, vault or ledge grab releases it.
- Draw the object at its simulated pose. Use `actor.carry().grip(motion.grip(action))` for hand poses. In occupied hands the lab substitutes empty cup meshes so authored props disappear until release.

## Play the movement lab

From the repository root with a display available, run

```sh
blood run examples/sandbox_human -- --play
```

Hold W and Shift down the marked lane to step up, vault the rail and grab the far ledge. Tap Space to climb, or E to drop. For open space, turn into either side lane. The blue columns exercise camera obstruction and steering. Reset puts the actor and camera back at the start.

| Action | Keyboard and mouse | First gamepad |
|---|---|---|
| Move relative to the camera | WASD or arrows | Left stick |
| Run | Hold Shift | Hold right trigger or left stick click |
| Orbit | Mouse | Right stick |
| Center behind the actor | Tab | Right stick click or Select |
| Zoom | Mouse wheel | |
| Jump or climb from a hang | Space | South |
| Drop or knock down | E | East |
| Wave | F | West |
| Pick up or drop | Right mouse button | Left bumper |
| Charge and throw | Hold and release left mouse button | Hold and release right bumper |
| Reset | R | North |
| Pause and release the cursor | P | Start |
| Print input, balance and camera JSON | I | |
| Quit | Escape or close window | |

Tap jump for a short hop and hold for full height. The stick has a radial dead zone and controls stride continuously. A jump pressed just before recovery finishes stays buffered for 140 ms. The physics and camera tick at 120 Hz. Looking around rotates movement immediately, while the camera smooths the body motion and retracts against obstacles.

Run `bun examples/sandbox_human/motion.ts play` to record a scripted run through the same controller into `build/wobbly-play.mp4`. The interactive window needs no recording tools.

## Motion preview

Run `bun examples/sandbox_human/motion.ts` from the repository root with FFmpeg installed. Prefix the command with `xvfb-run -a` on headless Linux. The script renders 48 samples per second and writes `build/wobbly-motion.mp4`. It uses about 1 GiB of temporary space.

The sequence starts with an idle wave, moves into a walk with a second wave, accelerates to a run and slows through walk to idle. The final jump and landing are a separate clip study.

Create one controller per actor with `figure.motion()?`. Call `controller.advance(figure, pace, seconds)?` each tick with `.Idle`, `.Walk` or `.Run`. Apply the returned distance in metres along the actor's forward axis and skin `controller.pose`. Call `controller.wave()` to layer a greeting onto the left arm and head. Walk and run share a phase, so a pace change preserves the stepping foot.

The lab moves the half-metre ground marks by the returned distance. Check the toe against a fixed mark as the heel lifts. The lab supplies a gravity arc between `figure.jump.takeoff` seconds into jump and `figure.jump.touchdown` seconds into land. The two clips meet at the apex.

Use `figure.rig.clip(name)` and `figure.rig.sample` for playback. The authored loops include a duplicate endpoint. For each entry in `figure.gaits`, pass elapsed seconds times clip cadence to `gait.contact(phase, right)`. Plant and Roll are the support interval. Keep this metadata alongside the rig when encoding SSA1, which stores stride and cadence only.

## Active ragdoll preview

Run `bun examples/sandbox_human/motion.ts physics` to write `build/wobbly-physics.mp4`. The lab simulates at 120 Hz. At three seconds it releases the motors and applies a chest impulse. The same simulated bodies drive the skin before and after release.

With a floor and a `platform.Physics` provider, create `actor = figure.stand(rig.Place {})`. For each fixed tick, advance the controller, then call `actor.drive(figure, controller.pose, effort)` for each actor. Step the shared world once. Call `actor.capture(figure, controller.pose)?` before rendering and skin `actor.pose` in world space. Keep the controller pose separate. Call `actor.doll.remove()` before closing the world.

Effort ranges from zero (limp) to one (full drive). The bridge drives relative joint rotations. Use this mode for direct motor control.

## Balance and recovery

Run `bun examples/sandbox_human/motion.ts recovery` to write `build/wobbly-recovery.mp4`. A 39 N·s shove at one second prompts a backward step. A 108 N·s hit at three seconds knocks Wobbly down. Watch the torso curl, one arm brace, the feet stagger and the legs extend before the wave resumes. When face down, the controller brings both arms forward instead. The lab prints a JSON probe on each posture change.

For assisted standing, use this order at 120 Hz. With several actors, submit every balance request before stepping the world once, then capture every actor.

```blood
let dt = 1.0f32 / 120.0f32
let _ = controller.advance(figure, .Idle, dt)?
let probe = actor.balance(figure, controller.pose, floor_y, dt)?
platform.Physics.step(dt)
actor.capture(figure, controller.pose)?
```

`balance` submits the joint drives itself and reads the preceding capture. Capture every physics tick even if rendering less often. The first call primes the motors. `probe.centre`, `probe.projected` and `probe.support` are world-space points. Use support only when `probe.feet > 0`. The probe also reports velocity, hip alignment with world up, applied force and torque, posture and seconds in that posture.

Call `actor.knock_down()` once to release the motors deliberately. The controller also yields automatically on excessive displacement or tilt. It waits for a quiet ground contact before attempting to rise. A blocked rise times out and returns to the fallen state to wait for another opportunity.

This controller assumes the Wobbly proportions, a stationary level floor at `floor_y`, and a standing animation target. It uses bounded external impulses to assist balance and lift. It does not provide walking navigation, terrain adaptation or obstacle clearance.

## Physical walk and run

Run `bun examples/sandbox_human/motion.ts locomotion` to write `build/wobbly-locomotion.mp4`. The camera follows a simulated walk, run, walk and stop. The half-metre stripes stay fixed in world space. Compare `desired` and `velocity` in the JSON printed once per second.

```blood
let dt = 1.0f32 / 120.0f32
let probe = actor.locomote(figure, mut controller, .Run, floor_y, dt)?
platform.Physics.step(dt)
actor.capture(figure, controller.pose)?
```

Use `.Idle`, `.Walk` or `.Run`. This call advances the motion controller, applies balance and drives the motors. Step once for all actors and render the captured world pose directly. Applying clip travel again would double-count movement.

The heading starts along the placement's local +Z. After a fall the actor resumes along its recovered heading. Ground contact permits forward assistance and vertical damping. Hip torque stabilizes orientation through flight. Use `locomote` for straight-line travel on a level floor.

## Physical jumping and landing

Run `bun examples/sandbox_human/motion.ts jump` for `build/wobbly-jump.mp4`. Wobbly jumps in place, then runs over a 16 cm obstacle. The lab draws the same box it adds to Jolt. The regression test checks every contact for a collision with the bar.

Call `actor.jump()` once on the press edge before `actor.steer` or `actor.locomote`. Its boolean result says whether the request was accepted. It can wait up to 190 ms for support during a running stride. A standing jump starts with a crouch. With forward momentum the supporting leg pushes off immediately. An accepted request may expire without a launch if support never arrives.

Keep advancing, stepping and capturing as for walking. Inspect `probe.leap.phase` for `Waiting`, `Crouch`, `Flight`, `Landing` and `Ready`. The launch tick reports `impulse` in N·s. During landing, `impact` records downward speed in m/s from the last tick before contact. A drop can go directly to flight with zero launch impulse. A knockdown cancels the jump.

Hip torque helps maintain posture. Landing depth and recovery time vary with impact speed. The obstacle demo uses timed input and requires no automatic obstacle detection.

## Jump height and air steering

Run `bun examples/sandbox_human/motion.ts air` for `build/wobbly-air.mp4`. Playback is at 40% speed. In the first jump, purple holds for full height, red releases 0.10 seconds after takeoff and teal taps. In the running jump the outer actors steer away from their lane markings while red coasts.

Call `actor.release_jump()` on the release edge before the next physics tick. A release during the input buffer or crouch requests the shortest hop. A release on ascent increases downward acceleration until upward motion stops. Repeated releases do not stack. Releasing after the apex leaves the descent alone. Omitting the release preserves the full jump.

During flight, keep passing world-space direction and pace to `actor.steer`. A nonzero direction turns the actor at up to 1.15 rad/s. A moving gait also adjusts horizontal velocity toward the requested direction at up to 2.6 m/s². For a standing takeoff, request walk or run in the air to move toward a landing spot. A zero direction coasts. Ground braking and pivoting resume after contact.

`probe.leap.released` reports an early release. `probe.leap.adjustment` is the world-space change in velocity applied this tick in m/s, separate from the initial takeoff impulse.

## Sprint response

Run `bun examples/sandbox_human/motion.ts response` to write `build/wobbly-response.mp4`. The actor starts from rest, reverses at 2.5 seconds, takes a lateral chest impulse at 5.5 seconds and brakes at eight seconds. The half-metre marks help measure how far the actor carries on before turning.

The controller reports signed `load` for acceleration and braking, `reversing` during a sharp change of direction and a `Stumbling` phase for a lateral loss of balance in motion. Keep sending the desired pace and bearing. The controller handles the temporary drop to a walk and accelerates again if the run request persists.

## Steering and terrain

Run `bun examples/sandbox_human/motion.ts terrain` to write `build/wobbly-terrain.mp4`. Wobbly pivots in place, walks onto a 16% grade, accelerates uphill, turns across the upper landing and runs back down. The yellow lines mark the ends of the slope. The course rises 64 cm over four horizontal metres.

Use `steer` in place of `locomote`. This example uses the default actor layer 1 and fixed terrain bodies on layer 2.

```blood
let goal = human.Steering {
    direction: core.V3.new(1.0f32, 0.0f32, 1.0f32),
    terrain_mask: 2u32,
    floor: 0.0f32,
}
let probe = actor.steer(figure, mut controller, .Walk, goal, dt)?
platform.Physics.step(dt)
actor.capture(figure, controller.pose)?
```

- Supply a world-space direction every tick. Only X and Z set the bearing. A zero vector keeps the current heading. A nonzero direction with `.Idle` turns in place. Pace controls speed.
- Leave `terrain_mask` at zero for a level floor. For uneven ground select walkable layers only. The controller rejects a mask that includes the actor's layer. The first tick uses `floor` until a physics capture is available.
- Inspect `heading`, `turn_rate` in radians per second and `ground` in the JSON probe. The centre hit supplies the height reference. Left and right hits sample the animated ankle targets. A zero body indicates no usable hit. Missing centre hits use `floor`. Missing ankle hits leave the gait unchanged on that side.
- The tests cover forward and cross slopes, turning, a 6 cm step and a split stance.

## Obstacle avoidance and cliff detection

Run `bun examples/sandbox_human/motion.ts navigation` for `build/wobbly-navigation.mp4`. The actor receives a continuous run request. It passes the orange block on the side with room, brakes at the far edge, then turns and runs toward the second edge. The yellow markings are visual guides. The controller queries Jolt collision shapes.

```blood
let goal = human.Steering {
    direction: core.V3 { z: 1.0f32 },
    terrain_mask: 2u32,
    obstacle_mask: 4u32,
    guard_edges: true,
}
let probe = actor.steer(figure, mut controller, .Run, goal, dt)?
```

Put the actor on layer 1, walkable surfaces on layer 2 and solid obstacles on layer 4 for this example. Keep the floor out of the obstacle mask. Enable either feature independently. The edge guard requires a nonzero terrain mask.

Inspect `probe.path.action` and `probe.path.direction` each tick. `Clear` follows the requested bearing. `Detour` walks around a blocker and returns to the original bearing when clear. `Approach` slows to a walk. `Blocked` and `Edge` brake to a stop. `obstacle` contains the forward sweep hit and `unsafe_at` marks the first unsafe ground sample at the previous support height.

The guard samples at 22 cm intervals out to 1.32 m, so very narrow gaps can fall between samples. It treats a drop greater than 16 cm between samples as unsafe. It cannot guarantee a stop after an external shove or a late direction change. Explicit jumps bypass the guard until landing. For a route around a large wall, supply new bearings from a higher-level planner, as below.

## Ways through rooms, crowds and over links

`packages/human_nav` leads figures along the ways of `packages/nav` ([ADR 0082](../../docs/decisions/0082-navigation-and-pathfinding.md#as-built-slice-7)). The scenes are in `src/ways.blood`: `rooms`, `movers`, `player`, `curb`, `rail`, `ledge`, `knock`, `drop`, `door`, `queue`, `kerb`, `stairs`, `corridor`, and `wide`, where three take the rail side by side.

```sh
blood build examples/sandbox_human -o build/sandbox_human
build/sandbox_human --ways door 3 build/door.png       # twelve pictures of the scene with seed 3
build/sandbox_human --ways-measure door 1 6            # one line of JSON for each of the seeds 1 to 6
build/sandbox_human --ways-measure door 3 1 0 tell     # and what each figure thinks, twice in a second
```

## Steps up, down, sideways and back

Steps of up to 15 cm need nothing but a `terrain_mask`: Wobbly places each foot on the real ground ([ADR 0091](../../docs/decisions/0091-steps-of-figures.md)). To look somewhere else than it goes, give `facing`:

```blood
let goal = human.Steering { direction: back, facing: ahead, turn_after: 1.5f32, terrain_mask: 2u32, guard_edges: true }
```

After `turn_after` metres it turns into its way. `probe.footing` says where the feet stand and which step comes next. The courses are in `src/stepping.blood`, written `WAY:RISE:TREAD:COUNT[:PUSH[:TURN_AFTER]]`, where `WAY` is `walk`, `run`, `left`, `right`, `slant`, `askew` or `back`, and 0 steps are a ledge.

```sh
build/sandbox_human --steps walk:0.12:0.30:5 2 380 12 build/stairs.png   # seed 2, twenty pictures from tick 380, 12 ticks apart
build/sandbox_human --steps-measure back:0.001:0.30:1 1 60               # one line of JSON for each of 60 seeds
build/sandbox_human --steps-tell walk:0.12:0.30:5 2 600 10               # what bears it and where its feet go, every 10 ticks from tick 600
```

In a line, `falls` and `stalls` are not all that can go wrong. `slid_s` is how long it slid over steps without a fall, `air_s` the longest time with nothing on the ground, `over_s` how long it took over the first step down, and `arms` how fast its hands move.

## Elbow comparison

Run `blood run examples/sandbox_human -- --elbows` for the original isolated comparison.

The lab writes a PNG to `/tmp/sausage_elbows.png` and prints JSON with bind-pose mesh statistics and skipped draws. The first pair of rows compares a blended surface with two closed shells from the front. The second pair uses an oblique camera and 60° of forearm twist. Each column holds flexion constant. Compare the two constructions within a pair, since the view changes between pairs.

Look for the transition at rest, the inside crease at 45° and 90°, and loss of volume at the outside of the elbow at 120° and 145°. The fixtures use the same pivot, material, upper arm and wrist dimensions. Two explicit joint matrices isolate deformation from animation sampling and physics.

## Automatic traversal

Run `bun examples/sandbox_human/motion.ts traversal` for `build/wobbly-traversal.mp4`. One continuous run request takes Wobbly up a 10 cm curb, over a 34 cm rail and onto a 1.65 m ledge by both hands. The lab releases the grip at eight seconds.

```blood
let probe = actor.steer(f, mut controller, .Run, human.Steering {
    terrain_mask: 2u32, traversal_mask: 4u32, obstacle_mask: 8u32, guard_edges: true
}, dt)?
```

Keep the actor on layer 1. Reserve the traversal layer for fixed or kinematic flat-topped solids with vertical faces. Use a separate layer for ordinary blockers. With traversal disabled (the default), steering retains its existing behavior.

- Inspect `probe.traversal` for the action, lip, approach distance and grip anchors. A vault or reach is a candidate until takeoff. Check `probe.leap.impulse` for launch.
- Wobbly walks up and down treads of up to 15 cm, and at a run takes one of up to 12 cm in its stride. Running straight at a thin obstacle up to 40 cm high can trigger a tucked vault if the landing and overhead space are clear.
- A running approach to a 1.55–1.80 m ledge can trigger a reach. Only a successful two-hand catch enters `Hang`. Reserve two spare physics joints per hanging actor. Keep calling `steer` with the traversal layer enabled to hold on.
- Call `actor.release_ledge()` to drop. Removing support, disabling traversal or calling `actor.knock_down()` also releases the joints.

## Climbing out of a hang

Run `bun examples/sandbox_human/motion.ts mantle` for `build/wobbly-mantle.mp4`. Wobbly catches a 1.68 m ledge, waits for the climb request, pulls up, stands and walks across the top.

Call `actor.mantle()` once on the climb input while hanging. It returns true when the request starts a pull. A blocked request leaves the grip intact. Keep submitting the same terrain, traversal and obstacle masks to `steer` during the climb.

```blood
if climb_pressed && probe.traversal.action == .Hang && probe.traversal.can_mantle {
    let _ = actor.mantle()
}
```

- `can_mantle` reflects the latest clearance check. The landing needs level support out to 88 cm beyond the lip and headroom for standing.
- `Pull` keeps both hands attached. `Transfer` releases them once the hips clear the edge. `Plant` settles the feet and fades lift assistance. Inspect `probe.elapsed` for seconds in the current climb phase.
- Steering resumes with the current pace and direction. Submit `.Idle` to stop on top. Jump requests are ignored during the climb.
- If the landing becomes obstructed during `Pull`, the actor returns to `Hang`. After the grips release, interrupted motion uses the ordinary flight and landing controller. A fresh climb request requires a clear hang.

## Moving platforms and ledges

Run `bun examples/sandbox_human/motion.ts platforms` for `build/wobbly-platforms.mp4`. Wobbly catches a suspended deck, hangs as it turns and rises, climbs onto it and walks forward. Floor stripes stay fixed. The yellow markings follow the deck's simulated pose.

Use a centred box with `motion: .Kinematic`. Put a walkable deck on the terrain layer or a grabbable deck on the traversal layer. Keep the floor beneath it on the terrain layer. Submit the platform target once per fixed step, steer all passengers, step the world once and capture their poses.

```blood
platform.Physics.flush([platform.BodyCmd.move_to(platform.BodyId { raw: deck }, next.pos, next.rot)])
let probe = actor.steer(f, mut controller, pace, goal, dt)?
platform.Physics.step(dt)
actor.capture(f, controller.pose)?
```

- `probe.velocity` is world velocity. `probe.ground.velocity` accounts for translation and rotation at the sampled point. `probe.relative_velocity` reports motion relative to that point.
- Leave direction zero to ride the turn. Give an explicit world direction to steer independently. Jumping retains platform momentum at takeoff.
- The same hang, release and mantle controls apply. Both hand joints follow the moving body. A removed deck releases the actor into ordinary flight.
- Use level decks with smooth translation, lift and yaw. A catch still requires both hands to reach the lip. The controller does not predict the future course of a fast platform.

## Build a game-owned collection

Start with [collection.blood](src/collection.blood). It defines three custom builds, a shirt, a cap, two shoe layers and artwork entirely in the sandbox. Copy the recipes you need into your game. Your own IDs, unlocks, file names and combinations can live beside them. The built-in `human.CLOSET` only lists starter items.

```sh
blood build examples/sandbox_human -o build/sandbox_human
build/sandbox_human --collection
build/sandbox_human --collection path/to/crest.png
```

Each command that runs the lab writes `build/collection.png`. The sheet shows the front, a running pose and the back. Supply a square, non-interlaced 8-bit RGBA PNG with transparent padding. Try 128 or 256 pixels. The atlas reserves the outside pixel for fabric. The example stretches the image into a square, so pad wider designs first.

### Change one thing at a time

1. **Body.** Edit a `human.Spec` or load a `.human.toml` with `human.parse`. Override a preset's dimensions before calling `human.build`. The same landmarks drive clothes, sockets, animation and physics. Check [the supported ranges](../../packages/human/src/presets.blood) before adding a new build.
2. **Replace only what you own.** Pass `human.CustomParts` to reserve the shirt shell or both shoes. Supply their replacements before drawing. The top choice still controls sleeves and the shoe choice still affects socks and trouser hems. Use `covered_hair` for a custom hat and omit built-in hats from `wearables`. For a new accessory skip the built-in list entirely and call `bind_head` on reference-size geometry or `bind_prop` on already sized socket-local geometry. Use one binding call per mesh.
3. **Patterns.** In [patterns.blood](../../packages/human/src/patterns.blood), shirt rows run upward from the hips and shoe rows run forward from the heel. Each row ends with the swatch for the next band. Both builders return skinned geometry in bind space. Stack shoe layers for soles, uppers and trim. A cap starts in the unscaled head_top frame. Edit rise, half-width, reach, curvature, tilt, buckle and swatches on a copy from `CapCut.from_style`. Use `decorated = false` to omit the starter badge.
4. **Print.** Apply `print_uv` once per independent garment before merging. Choose a continuous fabric swatch across the print area. The default atlas places TOP on the left and HAT on the right. For a contrasting trucker front use DETAIL for both the cap projection and the right atlas fabric. Coordinates are metres in the mesh's current frame. The Z threshold separates front and back vertices. Use `plain_uv` once on all remaining palette geometry. Upload `printed_palette` at twice the source width with nearest sampling. It composites one image over two fabrics at load time. Cache it by artwork and colors.
5. **Animate.** The merged body works with the usual rig. If you swap hands or expressions by rebuilding `landmarks.grip_body(false)`, it remembers the reserved parts. Keep your own fitted layers and merge or draw them again. Remap any separately drawn palette parts with `plain_uv` if they share the printed material. Check both sides in motion and inspect the final merged mesh with `human.inspect`.

These are code-first recipes. A game can keep its own catalog next to its character files. Adding a game ID to the built-in TOML wearable list will produce an unknown-item diagnostic.

### Build a face on your own rig

Use [HeadPart](../../packages/human/src/head_parts.blood) for a single skull, ear, hair style, eye, brow, cheek, nose or mouth. The same builders drive the full figure. With no mount, the chin is at the origin and +X is the character’s left. `part.anchor(spec)` gives the scaled pivot in metres. A mount moves that pivot to the given position and applies its rotation and scale there. Disabled parts yield empty meshes.

```blood
let spec = human.Spec { face: human.Face { mood: .Blink } }
let eye = human.HeadPart.Eye(.Left)
let mount = core.Transform.from_pos(core.V3.new(0.104f32, 0.19f32, 0.23f32))
let lid = eye.build(spec, 2u8, .Some(mount))?
let smile = human.FaceStroke { lift: 0.008f32, tilt: 0.004f32 }
let mouth = smile.build(core.Transform.from_pos(core.V3.new(0.0f32, 0.08f32, 0.22f32)), 2u8)?
lid.merge(mouth)
```

Parts keep the human palette UVs. Use `set_color` or `write_color` for vertex paint. Apply the head’s bind transform to the merged mesh before encoding it with the joint count of the target rig. Cache expressions when the character loads. A blink can replace only the eyes and leave the mouth alone.
