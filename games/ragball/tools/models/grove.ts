// Baku Psychoscript. From games/ragball pass --root "$PWD" and absolute
// params.out (scratch) and params.assets (assets/models). Distances in metres.
await ba.session.reset({ width: 960, height: 960, fps: 24 })

const { sin, cos, PI, sqrt } = Math
const turn = 2 * PI
const up = [0, 0, 1]
const add = (a, b) => a.map((v, i) => v + b[i])
const scale = (a, s) => a.map((v) => v * s)
const move = (p, d, s) => add(p, scale(d, s))
const mix = (a, b, t) => move(a, add(b, scale(a, -1)), t)
const cross = ([x, y, z], [a, b, c]) => [y * c - z * b, z * a - x * c, x * b - y * a]
const unit = (a) => scale(a, 1 / Math.hypot(...a))
const radial = (a) => [cos(a), sin(a), 0]
const clamp = (t) => Math.max(0, Math.min(1, t))
const paint = (rgb) => [16, 8, 0].map((bit) => (((rgb >> bit) & 255) / 255) ** 2.2)

// The heavy, spreading elm fans out beneath a split leader. The ash keeps a
// line of sight between limbs. Its younger growth follows the sea breeze.
// Each bough starts at a trunk ring and ends in a fork at (x,y,z), span.
const species = [
  {
    name: 'elm',
    seed: 6813,
    leaves: [0x154645, 0x307553, 0x6fad42, 0xc5d95e],
    stem: [
      [0, 0, 0, 0.56],
      [0.05, 0.03, 0.42, 0.4],
      [0.03, 0.1, 1.19, 0.33],
      [-0.18, 0.07, 2.1, 0.32],
      [-0.12, 0.03, 2.79, 0.27],
      [0.22, 0.05, 3.56, 0.24],
      [0.38, 0.23, 4.52, 0.17],
      [0.23, 0.24, 5.51, 0.11],
      [-0.24, 0.28, 6.37, 0.073],
    ],
    boughs: [
      [3, -2.98, -0.45, 4.42, 1.05],
      [4, 1.45, -2.3, 4.15, 0.86],
      [4, -0.86, 2.48, 4.85, 1.13],
      [5, 2.83, 1.1, 4.98, 1.1],
      [5, -1.55, -1.95, 5.64, 1.11],
      [6, 1.97, -0.65, 6.21, 1.06],
      [6, -1.8, 1.23, 6.59, 1.12],
      [7, 0.71, 1.26, 7.27, 0.92],
      [8, -0.55, -0.59, 7.63, 0.96],
    ],
  },
  {
    name: 'ash',
    seed: 5417,
    leaves: [0x17494b, 0x24745d, 0x50a966, 0xa7d960],
    stem: [
      [0, 0, 0, 0.45],
      [-0.05, 0.02, 0.41, 0.34],
      [-0.17, -0.08, 1.2, 0.28],
      [-0.12, -0.05, 1.86, 0.251],
      [0.15, 0, 2.86, 0.21],
      [0.12, 0.09, 3.78, 0.17],
      [0.32, 0.19, 4.42, 0.14],
      [0.62, 0.11, 5.33, 0.115],
      [0.79, 0.22, 6.53, 0.094],
    ],
    boughs: [
      [3, 2.43, -0.96, 3.63, 0.79],
      [4, -1.96, -0.64, 4.39, 0.87],
      [4, 0.9, 2.4, 4.9, 0.99],
      [5, 0.84, -1.89, 5.55, 0.92],
      [6, -1.49, 1.21, 6.14, 0.97],
      [7, 2.61, 0.16, 6.57, 0.91],
      [7, -0.39, -0.68, 7.15, 0.88],
      [8, 1.12, 0.44, 7.98, 0.89],
    ],
  },
]

async function tree({ name, seed, leaves, stem, boughs }) {
  const elm = name === 'elm'
  const rand = () => (seed = (Math.imul(1664525, seed) + 1013904223) >>> 0) / 4294967296
  const vary = (spread) => (rand() * 2 - 1) * spread
  const bark = (elm ? [0x382d39, 0x885239, 0xba7951] : [0x44373e, 0x907157, 0xc9a47b]).map(paint)
  const green = leaves.map(paint)
  const xyz = [],
    rgba = [],
    corners = [],
    counts = []
  function point(p, c) {
    xyz.push(...p)
    rgba.push(...c, 1)
    return xyz.length / 3 - 1
  }
  function face(...indices) {
    corners.push(...indices)
    counts.push(indices.length)
  }
  function stitch(a, b) {
    for (let i = 0; i < a.length; i++) {
      const j = (i + 1) % a.length
      face(a[i], a[j], b[j], b[i])
    }
  }

  // Keep the bark stripes on the same side through each elbow.
  function limb(path, sides) {
    const centers = path.map((p) => p.slice(0, 3))
    let axis = [1, 0, 0],
      last
    const grooves = Array.from({ length: sides }, () => vary(0.35))
    for (let i = 0; i < path.length; i++) {
      const p = centers[i]
      const along = unit(add(centers[i + 1] ?? p, scale(centers[i - 1] ?? p, -1)))
      const side = unit(cross(along, axis))
      axis = cross(side, along)
      const ring = []
      for (let j = 0; j < sides; j++) {
        const a = (j * turn) / sides + 0.12 * i
        const dir = move(scale(axis, cos(a)), side, sin(a))
        let v = move(p, dir, path[i][3] * (1 + grooves[j] * 0.21 + vary(0.034)))
        v[2] = Math.max(0, v[2])
        let color = mix(bark[0], bark[1], clamp(0.78 + grooves[j] + dir[2] * 0.35))
        if (grooves[j] > 0.13) color = mix(color, bark[2], 0.37)
        ring.push(point(v, scale(color, 0.41 + 0.59 * clamp(v[2] / 1.15))))
      }
      if (last) stitch(last, ring)
      else face(...ring.slice().reverse())
      last = ring
    }
    face(...last)
  }
  // Relief strips follow the actual bark rings, with short, irregular scars
  // on the windward face. Their buried back edges keep them on the trunk.
  const ringSize = 13
  limb(stem, ringSize)
  function barkAt(i, j) {
    const k = (i * ringSize + (j % ringSize)) * 3
    return xyz.slice(k, k + 3)
  }
  for (let j = 0; j < ringSize; j++) {
    for (let i = 0; i < 4; i++) {
      if ((j + i * 2) % 3 === 0) continue
      const edge = (h, t) =>
        mix(mix(barkAt(i, j), barkAt(i + 1, j), h), mix(barkAt(i, j + 1), barkAt(i + 1, j + 1), h), t)
      const mid = 0.27 + 0.19 * sin(j * 6.9 + i)
      const h = 0.24 + 0.21 * cos(j * 3.4 + i)
      const length = 0.43 + 0.15 * sin(j * 2.1 + 2 * i)
      const normal = unit(add(edge(0.5, 0.5), scale(mix(stem[i].slice(0, 3), stem[i + 1].slice(0, 3), 0.5), -1)))
      const color = (j + i) % 4 === 0 ? bark[2] : mix(bark[0], bark[1], 0.28)
      const a = point(move(edge(h, mid), normal, -0.012), bark[1])
      const b = point(move(edge(h + length, mid + 0.2), normal, -0.008), bark[1])
      const c = point(move(edge(h + length * 0.48, mid + 0.02), normal, 0.018), color)
      const d = point(move(edge(h + length * 0.42, mid + 0.34), normal, 0.023), color)
      const e = point(move(edge(h + length * 0.64, mid + 0.13), normal, -0.045), bark[0])
      face(a, d, c)
      face(c, d, b)
      face(a, c, e)
      face(c, b, e)
      face(b, d, e)
      face(d, a, e)
    }
  }

  for (let i = 0; i < 8; i++) {
    const angle = (i * turn) / 8 + vary(0.19),
      reach = 0.97 + vary(0.33)
    const root = (r, a, h, w) => [...move(scale(radial(a), r * reach), up, h), w]
    limb(
      [
        root(0.14, angle, 0.53, 0.18),
        root(0.4, angle, 0.18, 0.19),
        root(0.73, angle + 0.14, 0.071, 0.1),
        root(1, angle + vary(0.34), 0.018, 0.026),
      ],
      6,
    )
  }

  function leafColor(t) {
    t = clamp(t) * 2.999
    const i = Math.floor(t)
    return mix(green[i], green[i + 1], t - i)
  }
  // Creased, solid leaf accents at the broken edge of each mass.
  function blade(p, dir, width, length, color) {
    const side = unit(cross(dir, up))
    const fold = cross(side, dir)
    const a = point(p, scale(color, 0.57))
    const b = point(move(p, dir, length), color)
    const mid = move(p, dir, 0.52 * length)
    const ring = [
      point(move(mid, side, width), scale(color, 0.75)),
      point(move(mid, fold, width * 0.43), color),
      point(move(mid, side, -width), scale(color, 0.89)),
      point(move(mid, fold, -width * 0.34), scale(color, 0.54)),
    ]
    for (let i = 0; i < 4; i++) {
      const j = (i + 1) % 4
      face(a, ring[i], ring[j])
      face(b, ring[j], ring[i])
    }
  }
  function tuft(center, radius, angle, tone) {
    const x = radial(angle),
      y = radial(angle + PI / 2)
    const height = radius * (elm ? 0.71 : 0.91)
    const skew = (elm ? 0.23 : 0.4) + vary(0.15)
    const pos = (a, r, h) =>
      move(move(move(center, x, radius * (r * cos(a) + skew * h)), y, 0.82 * radius * r * sin(a)), up, height * h)
    const shade = (a, h) => tone + h * 0.32 + cos(3 * a) * 0.046 + sin(a + angle) * 0.06
    const bottom = point(pos(0, 0, -0.9), leafColor(tone - 0.37))
    const top = point(pos(0, 0, 1), leafColor(tone + 0.38))
    const layers = []
    let last
    const n = 7
    for (const [z, r, offset] of [
      [-0.47, 0.84, 0],
      [0.09, 1, 0.24],
      [0.61, 0.72, 0.46],
    ]) {
      const ring = []
      for (let i = 0; i < n; i++) {
        const a = (turn * i) / n + offset + vary(0.08),
          h = z + vary(0.17)
        ring.push(point(pos(a, r * (1 + vary(0.18)), h), leafColor(shade(a, h) + vary(0.09))))
      }
      layers.push(ring)
      if (last) stitch(last, ring)
      for (let i = 0; i < n; i++) {
        const j = (i + 1) % n
        if (!last) face(bottom, ring[j], ring[i])
        if (z > 0.5) face(top, ring[i], ring[j])
      }
      last = ring
    }
    for (let i = 0; i < 3; i++) {
      const a = (turn * i) / 3 + vary(0.6),
        h = 0.25 + vary(0.64)
      const layer = h < -0.15 ? 0 : h < 0.36 ? 1 : 2
      const j = (Math.round(((a - 0.23 * layer) * n) / turn) + n) % n
      const k = layers[layer][j] * 3
      const p = mix(center, xyz.slice(k, k + 3), 0.84)
      for (const s of [-1, 1]) {
        const dir = unit(move(radial(angle + a + s * 0.58), up, h + 0.15 + vary(0.34)))
        blade(
          p,
          dir,
          radius * (elm ? 0.17 : 0.12),
          radius * (0.52 + vary(0.14)),
          leafColor(shade(a, h) + 0.21 + vary(0.14)),
        )
      }
    }
  }
  for (const [k, x, y, z, span] of boughs) {
    const origin = stem[k].slice(0, 3),
      tip = [x, y, z]
    const a = Math.atan2(y, x)
    const elbow = move(mix(origin, tip, 0.48), radial(a + PI / 2), vary(0.53))
    elbow[2] -= elm ? 0.36 : 0.2
    const fork = move(mix(elbow, tip, 0.64), radial(a), 0.16)
    const w = Math.min(0.17, stem[k][3] * 0.67)
    limb(
      [
        [...origin, w],
        [...elbow, w * 0.77],
        [...fork, 0.069],
        [...tip, 0.04],
      ],
      8,
    )
    for (const s of [-1, 0, 1]) {
      const b = a + s * 1.46 + vary(0.28)
      const pivot = s === -1 ? elbow : fork
      const end = s ? move(move(tip, radial(b), span * (1 + vary(0.2))), up, vary(0.56)) : tip
      const twig = move(mix(pivot, end, 0.52), up, -0.21)
      if (s)
        limb(
          [
            [...pivot, 0.064],
            [...twig, 0.047],
            [...end, 0.023],
          ],
          5,
        )
      const size = span * (s ? 0.86 : 1.1) * (elm ? 1.15 : 1.04)
      const tone = 0.44 + (end[2] - 4) * 0.065 + vary(0.08)
      tuft(end, size, b, tone)
      for (const d of [-1, 0, 1]) {
        const t = b + d * 1.73
        const offset = move(move(end, radial(t), size * 0.77), up, size * (d ? vary(0.43) : 0.35))
        tuft(offset, size * (0.61 + vary(0.13)), t, tone + (offset[2] - end[2]) * 0.24 + vary(0.07))
      }
    }
  }
  // Short, late-growing shoots on the elbow of each lower limb.
  for (const [k, x, y, , span] of boughs.slice(0, 6)) {
    const p = stem[k].slice(0, 3)
    const a = Math.atan2(y, x) + 0.57
    const q = move(move(p, radial(a), 1.33 * span), up, 0.88)
    const e = move(mix(p, q, 0.66), up, -0.32)
    limb(
      [
        [...p, 0.093],
        [...e, 0.062],
        [...q, 0.025],
      ],
      6,
    )
    tuft(q, 0.58 * span, a, 0.32)
    tuft(move(move(q, radial(a - 0.89), 0.45), up, 0.3), 0.49 * span, a - 0.89, 0.46)
  }

  // Ferns growing into the root hollows.
  for (let i = 0; i < 18; i++) {
    const angle = (i * turn) / 18 + vary(0.09)
    const p = scale(radial(angle), 0.71 + vary(0.23))
    for (let j = -2; j <= 2; j++) {
      const d = unit(move(radial(angle + j * 0.69), up, 1 + vary(0.53)))
      blade(p, d, 0.065 + vary(0.024), 0.36 + vary(0.17), leafColor(0.39 + vary(0.19)))
    }
  }

  // Primroses tuck into gaps between fronds.
  for (const angle of [0.42, 2.5, 4.6]) {
    for (let i = 0; i < 3; i++) {
      const p = scale(radial(angle + 0.19 * i), 0.8 + vary(0.1))
      const tip = move(move(p, up, 0.25 + vary(0.085)), radial(angle), 0.11)
      const stalk = add(tip, scale(p, -1))
      blade(p, unit(stalk), 0.019, Math.hypot(...stalk), green[1])
      for (let j = 0; j < 5; j++) {
        blade(tip, unit(move(radial((j * turn) / 5), up, 0.37 + vary(0.14))), 0.044, 0.098, paint(0xffeb90))
      }
    }
  }
  const mesh = D.meshes.new(name)
  const obj = D.objects.new(name, mesh)
  C.scene.collection.objects.link(obj)
  await bulk.mesh_upload({
    object: name,
    positions: new Float32Array(xyz),
    face_vertices: new Int32Array(corners),
    face_sizes: new Int32Array(counts),
    colors: new Float32Array(rgba),
    color_domain: 'POINT',
  })
  mesh.polygons.foreach_set('use_smooth', new Uint8Array(counts.length).fill(1))
  const material = D.materials.new(name + ' pigment')
  material.use_nodes = true
  const graph = material.node_tree
  const tint = graph.nodes.new('ShaderNodeVertexColor')
  tint.layer_name = mesh.color_attributes[0].name
  tint.location = [-480, 260]
  graph.links.new(tint.outputs[0], graph.nodes.get('Principled BSDF').inputs[0])
  mesh.materials.append(material)
  return await ba.export.glb({ path: params.assets + '/' + name + '.glb', objects: [name] })
}
const models = []
for (const form of species) models.push(await tree(form))
// Place the editable copies side by side only after exporting local coordinates.
D.objects.get('elm').location = [-5, 0, 0]
D.objects.get('ash').location = [5, 0, 0]
C.scene.render.engine = 'BLENDER_WORKBENCH'
C.scene.display.shading.show_specular_highlight = false
C.scene.display.shading.color_type = 'VERTEX'
C.scene.view_settings.view_transform = 'Standard'
await ba.session.save({ path: params.out + '/grove.blend' })
if (params.review) await ba.render.contact_sheet({path:params.out+"/pair.png",preset:"scene",tile_width:720,tile_height:420,
    views:[[0,-26,6],[2,-22,14],[-8,-10,3],[8,-9,7]].map((location,i)=>({location,target:[i<2?0:i===2?-5:5,0,4],lens:38}))})
return models
