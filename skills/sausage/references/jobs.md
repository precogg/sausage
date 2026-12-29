# Work for Many Ticks: jobs

For what takes longer than one tick may: ground that is made up as somebody walks, ways for 200 bodies, the bodies of the next level. You cut it into steps, and say how much of it each tick does, in units that you count yourself, such as rows, nodes or bodies.

Nothing here looks at a clock or starts a thread. So jobs and ways may be in sim/, all of it may be in the state, and a replay, a loaded state and a slower machine come to the same in the same tick. Never let a clock decide how many units a tick gets when the state depends on it; `sausage check` refuses clocks in the rules (`sausage guide project`, at rules).

Each part is in a package of its own, and needs none of the others: `jobs` has the queue, the budget and the turns, `nav` the ways, `scene_physics` the levels. Name those that you use, as in

  Dep { name: "jobs", source: .Path { path: "../.sausage/packages/jobs" } }

## A queue of jobs

A job is a struct of yours with all that it has to remember from one step to the next, and what comes out of it. A step does some of it and says where it is:

  @derive(std.Json, core.HotState)
  pub struct Ground { pub x: i32 = 0i32, pub z: i32 = 0i32, pub rows: Vec<u32> = [] }

  /// One row for each unit, and 4 at most, so that others have their turn.
  priv fn grow(mut g: Ground, mut b: jobs.WorkBudget, info: jobs.StepInfo) -> jobs.StepOut {
      if info.cancelled { return .Cancelled }
      for _ in 0u64..b.take_up_to(std.num.min(4u64, 16u64 - g.rows.len())) { g.rows.push(row_of(g.x, g.z, g.rows.len())) }
      if g.rows.len() == 16u64 { .Done } else { .Working { done: g.rows.len().to_u32(), total: 16u32 } }
  }

In GameState. As the default of a field it wants all three numbers: room for jobs, for scopes, and after how many ticks one that waits rises by one priority:

  pub work: jobs.JobQueue<Ground> = jobs.JobQueue.new_with_root(32u32, 8u32, 60u32)
  pub asked: Vec<jobs.JobId> = []

Ask for one. With the key of a job that is there already it is not taken a second time:

  let spec = jobs.SubmitSpec { scope: s.work.root_scope(), coalesce_key: key, coalesce: .DropDuplicate }
  if s.work.submit(Ground { x, z }, spec) is .Accepted(id) { s.asked.push(id) }

In each tick, 64 rows at most for all of them together:

  s.work.advance_aging()
  let budget = jobs.WorkBudget.new(.AtMost(64u64))
  s.work.pump(mut budget) { mut g, mut b, info => grow(mut g, mut b, info) }
  for id in s.asked.clone() {
      if s.work.take(id) is .Some(g) { s.ground.push(move g); s.asked.retain { x => x != id } }
  }

In on_reload, as a loaded state has no spare memory. It gives back what was wrong when it had to begin with an empty queue:

  if s.work.ensure_room() is .Some(why) { fail why }

- Take what is Done, and ack_failed what is Failed. Until then they keep their places. discard_terminal() drops all of these.
- Jobs of one level, menu or match share a scope: `open_scope()`, its token in the SubmitSpec, and `close_scope(token)` ends all of them. root_scope() is always open.
- A job that has begun and is cancelled, or whose scope closes, has one step more, with info.cancelled. There it gives back what it holds outside of its own data, such as bodies.
- .Working goes on in the same tick, after the others of its priority; .Yielded waits for the next tick. A step that spends nothing has yielded.
- The more urgent goes first: .Background, .Normal, .Interactive, .Critical. Who waits rises, but never to .Critical.
- A step that asks services, or can fail, cannot be the closure of pump. Write its loop: begin_step, end_step with .Failed(code) when it failed, and finish_pump at the end. Its comment has it: `blood show --sig --docs jobs.JobQueue.begin_step`.
- s.work.inspect_text() says what is in it and why it waits, and inspect() the same as JSON.

## Each at its own turn: Cadence

What everybody does, but not in every tick, such as to look around. In GameState, in on_reload, and in tick:

  pub thinking: jobs.Cadence = jobs.Cadence.new()

  s.thinking = jobs.Cadence.every(10u32)?

  for i in 0..s.all.len() { if s.thinking.runs_on(s.tick, i) { think(mut s, i) } }

200 bodies are 20 in each tick. For a list that is gone through in order, slice_for(tick, total) has the part whose turn it is.

## Ways that take many ticks: nav.PathCursor

mesh.find_corridor finds a way in one go. A cursor finds the same one with a few nodes in each tick. Each body has one, and who waits for a way stands in a line:

  @derive(std.Json, core.HotState)
  pub struct Body { pub pos: core.V3 = core.V3 {}, pub path: nav.PathCursor = nav.PathCursor.new(48u32) }

  pub all: Vec<Body> = []
  pub line: Vec<u32> = []

The memory of the search is large, and is not for the state. Keep it in the type that `show` names in sausage.toml, and hand it to the tick. When it is lost, the search is done again up to where it was, and the way comes in the same tick:

  pub pool: nav.ScratchPool = nav.ScratchPool.new(1u32, 0u32)

Ask, such as when a body thinks:

  let from = s.all[i].pos
  s.all[i].path.begin(from, goal, nav.AgentProfile {})
  s.line.push(i.to_u32())

In each tick, 64 nodes at most for all of them together:

  let nodes = jobs.WorkBudget.new(.AtMost(64u64))
  while nodes.has_room() && !s.line.is_empty() {
      let i = s.line[0].to_u64()
      let _ = nodes.take_up_to(s.all[i].path.step(s.mesh, mut pool, nodes.units_left().to_u32()).to_u64())
      if !s.all[i].path.is_searching() { s.line.retain { k => k != i.to_u32() } }
  }

- One search ends before the next begins, so the pool needs one place. With more searches under way than it has places, each step begins again from the start: pool.inspect_text() tells how often that was.
- path.state() is .Ended(.Found), .Ended(.Partial) and so on, with what find_corridor answers. path.way is then a NavCorridor to follow: advance and funnel_corners in each tick.
- Any change of the mesh, such as a door, makes the search begin anew. The third change under it ends it with .Partial, and path.way leads to the nearest place that it had reached. Ask again there.
- In on_reload: path.ensure_room() for each body.
- A node takes about 4 microseconds on a fast desktop. 64 of them are a quarter of a millisecond.

## The next level: scene_physics.SceneSpawnStepper

s.physics.take(..) makes all bodies of a scene in one go. This makes them over many ticks, while the old level is still played. Nobody can touch or find any of them before all are there. In GameState:

  pub next: scene_physics.SceneSpawnStepper = scene_physics.SceneSpawnStepper.new()

When the next level is wanted, with its scene, its own graph after propagate(), and its nodes in s.coming:

  s.next.begin(s.coming.level, s.coming.graph, s.coming.nodes, s.areas, words(), s.physics.colliders())?

In each tick, one model and 64 bodies at most, and in one tick the change from the one level to the other:

  let _ = s.next.step(s.coming.level, 1u32, 64u32)?
  if s.next.is_ready() {
      s.next.commit(mut s.physics, s.coming.level, s.coming.nodes, mut s.areas, words())?
      std.mem.swap(mut s.here, mut s.coming)
  }

- It owns what it has made. When the next level is not wanted any more: s.next.cancel(). In a job, that is what to do when info.cancelled.
- When a step fails, all that it had made is gone again.
- commit takes away what s.physics had. For an edit of the level that is played, use take: it keeps what has not changed.
