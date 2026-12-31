# Figures: Ragdolls From Text

assets/hero.rig.toml, in metres, kilograms and degrees. The figure faces +z, so its left is +x:

  [parts.pelvis]
  box = [0.30, 0.20, 0.20]     # width, height, depth; or sphere = 0.1, or capsule = { radius = 0.05, length = 0.4 }
  at = [0, 0.98, 0]
  [parts.left_thigh]
  mirror = true                # makes right_thigh too
  capsule = { radius = 0.075, length = 0.5 }
  at = [0.095, 0.7, 0]
  parent = "pelvis"
  joint = [0.095, 0.9, 0]      # where it hangs
  bend = [-86, 30]             # and twist, side: one number is both ways. Only bend: a hinge. None: fixed
  hold = -7                    # where its muscle keeps it
  strength = 700               # N m

sim and game need { name: "rig" } among the deps in their package.blood. In the state: doll: rig.Doll = rig.Doll {}, plan: rig.Blueprint = rig.Blueprint {}. In on_reload, which needs { platform.Assets, platform.Physics }:

  let plan = rig.load(platform.Assets.read("hero.rig.toml").view_of()) ?? rig.stand_in()
  if s.doll.bodies.is_empty() { s.doll = plan.stand(rig.Place {}) } else if plan != s.plan { s.doll.refit(s.plan, plan) }
  s.plan = plan

In tick, before step: s.doll.drive(s.plan, 1.0f32). 1 is full strength and 0 is limp. s.doll.drive_to(s.plan, 1.0f32, pose) takes the joints' angles for this tick, as for a run. To follow a clip of packages/anim, make rig.PoseMap.build(plan, skeleton, [("chest", "Spine2")]) once and call s.doll.drive_pose(s.plan, map, pose, 1.0f32, effort); effort is a rig.EffortMask, for weaker or stronger parts. Step twice with 1/120 s so that it stands on its feet.

- bend above 0 tips what points up forward, and what points down back: a knee is [0, 137].
- A saved edit changes the figure where it stands. A mistake names the part and the key.
- Parts without a joint between them that overlap push each other away: apart = [["chest", "left_thigh"]] at the top of the file.
- packages/human is a whole person that walks, runs, jumps, climbs and gets up: actor.steer(figure, mut motion, .Walk, human.Steering { direction, terrain_mask, guard_edges: true }, dt)?. Steps of up to 0.15 m are walked as they come. With facing: v it looks along v and steps sideways or back, and turns into its way after turn_after metres. See examples/sandbox_human/README.md.
- All keys, and a whole person: docs/decisions/0024-figures-as-text-files.md and examples/sandbox_ragdoll/figure.rig.toml in the engine.
- A figure or body that is thrown hard at a mesh or heightfield can pass through it. rig.Place { swept: 1u32 } and platform.BodyDesc { swept: 1u32 } prevent that, at some cost.
