// Baku Psychoscript. Game coordinates in metres. The field is in front (+Z).
await ba.session.reset({ width: 1200, height: 900, fps: 24 })
const { sin, cos, PI } = Math
const ink = 0x100c24,
  navy = 0x201a42,
  slate = 0x3e3569,
  zinc = 0x7169a1
const blue = 0x24366b,
  glass = 0x25517c,
  grape = 0x4a235d,
  mauve = 0x853f86
const cyan = 0x57ffff,
  pink = 0xff3c97,
  gold = 0xffbc46,
  ice = 0xdfffff,
  iris = 0x9470ff
const pos = [],
  color = [],
  faces = [],
  counts = []
let turn = 0
function vertex([x, y, z], paint) {
  pos.push(x * cos(turn) + z * sin(turn), x * sin(turn) - z * cos(turn), y)
  for (const bit of [16, 8, 0]) color.push((((paint >> bit) & 255) / 255) ** 2.2)
  color.push(1)
  return pos.length / 3 - 1
}
function face(v) {
  faces.push(...v)
  counts.push(v.length)
}
function loft(c, rings) {
  let a
  for (const ring of rings) {
    const b = ring.map((v) => vertex(v, c))
    if (!a) face(b.slice().reverse())
    else
      for (let i = 0; i < b.length; i++) {
        const j = (i + 1) % b.length
        face([a[i], a[j], b[j], b[i]])
      }
    a = b
  }
  face(a)
}
function plaque(c, x, y, z, w, h, d, cut = 0) {
  const a = w / 2,
    b = h / 2,
    k = cut
  const outline = k
    ? [
        [-a + k, -b],
        [a - k, -b],
        [a, -b + k],
        [a, b - k],
        [a - k, b],
        [-a + k, b],
        [-a, b - k],
        [-a, -b + k],
      ]
    : [
        [-a, -b],
        [a, -b],
        [a, b],
        [-a, b],
      ]
  loft(
    c,
    [-1, 1].map((t) => outline.map(([u, v]) => [x + u, y + v, z + (t * d) / 2])),
  )
}
function mass(c, x, y, z, w, h, d, k) {
  const a = w / 2,
    b = d / 2
  const plan = [
    [-a + k, -b],
    [a - k, -b],
    [a, -b + k],
    [a, b - k],
    [a - k, b],
    [-a + k, b],
    [-a, b - k],
    [-a, -b + k],
  ]
  loft(
    c,
    [-1, 1].map((t) => plan.map(([u, v]) => [x + u, y + (t * h) / 2, z - v])),
  )
}
function disc(c, x, y, z, r, h, end = r, n = 32) {
  loft(
    c,
    [
      [y - h / 2, r],
      [y + h / 2, end],
    ].map(([v, s]) =>
      Array.from({ length: n }, (_, i) => [x + cos((2 * PI * i) / n) * s, v, z - sin((2 * PI * i) / n) * s]),
    ),
  )
}
function line(c, z, x, y, X, Y, w, d = w) {
  const k = w / Math.hypot(X - x, Y - y) / 2,
    a = (Y - y) * k,
    b = (x - X) * k
  loft(
    c,
    [-1, 1].map((t) =>
      [
        [x + a, y + b],
        [X + a, Y + b],
        [X - a, Y - b],
        [x - a, y - b],
      ].map(([u, v]) => [u, v, z + (t * d) / 2]),
    ),
  )
}
function path(c, z, points, w) {
  for (let i = 1; i < points.length; i++) {
    const [x, y] = points[i - 1],
      [u, v] = points[i]
    const end = (0.22 * w) / Math.hypot(u - x, v - y)
    const dx = (u - x) * end,
      dy = (v - y) * end
    line(c, z + (i % 2) * 0.003, x - dx, y - dy, u + dx, v + dy, w)
  }
}
function star(x, y, z, s, c) {
  plaque(c, x, y, z, s, 0.085, 0.06)
  plaque(c, x, y, z + 0.01, 0.085, s * 1.35, 0.08)
}
let seed = 113
const dice = () => (seed = (Math.imul(1664525, seed) + 1013904223) >>> 0) / 4294967296
function windows(x, y, z, cols, rows, spacing, pitch) {
  for (let row = 0; row < rows; row++) {
    const mood = dice()
    const lamp = mood < 0.25 ? gold : mood < 0.5 ? iris : cyan
    const h = y + pitch * row
    plaque(ink, x, h, z, cols * spacing + 0.14, pitch * 0.76, 0.085)
    for (let col = 0; col < cols; col++) {
      const tint = dice() < 0.34 ? lamp : dice() < 0.4 ? glass : blue
      plaque(
        tint,
        x + (col - (cols - 1) / 2) * spacing,
        h,
        z + 0.05,
        spacing * 0.77,
        pitch * (row % 3 ? 0.49 : 0.33),
        0.05,
      )
    }
  }
}
function mast(x, y, z, height) {
  disc(slate, x, y + 0.27, z, 0.32, 0.54, 0.16, 10)
  disc(zinc, x, y + height * 0.49, z, 0.11, height * 0.98, 0.049, 10)
  for (const t of [0.38, 0.47, 0.57]) disc(mauve, x, y + t * height, z, 0.169, 0.076, 0.169, 10)
  disc(pink, x, y + height, z, 0.083, 0.22, 0.083, 10)
}
function vent(x, y, z) {
  mass(slate, x, y + 0.42, z, 1.45, 0.84, 1.32, 0.14)
  disc(ink, x, y + 0.865, z, 0.52, 0.08, 0.52, 16)
  for (let k = -2; k <= 2; k++) plaque(zinc, x + k * 0.17, y + 0.93, z, 0.075, 0.07, 0.97 - 0.061 * k * k)
  for (let k = -1; k <= 1; k++) plaque(ink, x, y + 0.4 + 0.17 * k, z + 0.665, 1, 0.092, 0.04)
}

function tower() {
  // A four-sided exchange building with a revolving observation deck.
  mass(navy, 0, 2.32, 0, 9.4, 4.64, 9.4, 0.97)
  mass(slate, 0, 4.47, 0, 9.86, 0.41, 9.86, 1.2)
  mass(pink, 0, 4.51, 0, 9.9, 0.118, 9.9, 1.22)
  mass(blue, 0, 9.26, 0, 7.5, 9.26, 7.5, 0.79)
  mass(ink, 0, 13.86, 0, 7.92, 0.51, 7.92, 0.98)
  mass(iris, 0, 13.99, 0, 7.98, 0.094, 7.98, 0.98)
  mass(grape, 0, 15.05, 0, 5.62, 2.01, 5.62, 0.75)
  for (let i = 0; i < 4; i++) {
    turn = (i * PI) / 2
    windows(0, 0.62, 4.72, 10, 4, 0.61, 0.91)
    windows(0, 5.34, 3.78, 8, 9, 0.64, 0.94)
    windows(0, 14.59, 2.84, 6, 2, 0.58, 0.87)
    for (const sign of [-1, 1]) {
      const x = 2.96 * sign
      plaque(slate, x, 9.47, 3.78, 0.4, 9.54, 0.54, 0.14)
      plaque(cyan, x, 10.17, 4.06, 0.097, 7.71, 0.061)
      for (let j = 0; j < 4; j++) plaque(zinc, x, 5.23 + j * 0.25, 4.075, 0.48, 0.091, 0.096)
      plaque(grape, 3.48 * sign, 2, 4.73, 0.36, 4, 0.42)
      plaque(mauve, 3.48 * sign, 2, 4.951, 0.09, 3.79, 0.04)
    }
  }
  turn = 0
  // A backlit pixel hare bounds across the striped setting sun.
  plaque(grape, -0.33, 9.05, 4.03, 5.11, 6.93, 0.51, 0.44)
  plaque(pink, -0.33, 9.05, 4.31, 4.94, 6.72, 0.099, 0.39)
  plaque(ink, -0.33, 9.05, 4.38, 4.72, 6.49, 0.072, 0.32)
  for (let i = -7; i <= 7; i++) {
    const width = 3.85 * Math.sqrt(1 - (i / 7.55) ** 2)
    plaque(i > 3 ? gold : i > 0 ? 0xff7240 : pink, -0.33, 9 + i * 0.247, 4.433, width, 0.205, 0.05)
  }
  const pixels = [
    '    XX     XX    ',
    '     XX   XX     ',
    '      XX XXX     ',
    '      XXXXXXX    ',
    '      XXX XXX    ',
    '     XXXXXXXXX   ',
    '   XXXXXXXXXX    ',
    '  XXXXXXXXX      ',
    'X XXXXXXXXXXXX   ',
    ' XXXXXXXXX  XXX  ',
    '  XXXXX          ',
    '   XXX           ',
    '  XXX            ',
    ' XXX             ',
  ]
  for (const [r, row] of pixels.entries()) {
    for (const m of row.matchAll(/X+/g)) {
      const x = -0.33 + (m.index + m[0].length / 2 - 8.5) * 0.255
      plaque(ice, x, 10.89 - r * 0.255, 4.526, 0.255 * m[0].length, 0.26, 0.075)
    }
  }
  for (const [x, y] of [
    [-1.91, 11.37],
    [1.43, 11.13],
    [0.82, 6.63],
    [-0.1, 6.25],
  ])
    star(x, y, 4.51, 0.42, cyan)
  for (const sign of [-1, 1])
    for (let i = 0; i < 3; i++) {
      const x = sign * (3.89 + 0.26 * i)
      plaque(grape, x, 9 - i * 0.44, 0.1, 0.298, 11.9 - i * 0.88, 1.33, 0.09)
      plaque(i === 0 ? pink : mauve, x, 9 - i * 0.44, 0.798, 0.12, 11.48 - i * 0.88, 0.076)
    }
  for (const side of [-1, 1]) {
    turn = (side * PI) / 2
    plaque(ink, 0, 8.932, 4.588, 1.075, 9.93, 0.115, 0.19)
    plaque(iris, 0, 9.31, 4.669, 0.105, 8.54, 0.086)
    for (let i = 0; i < 6; i++) plaque(i < 2 ? gold : cyan, 0, 5.37 + i * 0.423, 4.733, 0.68, 0.168, 0.064)
  }
  turn = 0
  disc(slate, 0, 16.22, 0, 2.5, 0.61, 3.73)
  disc(iris, 0, 16.58, 0, 3.79, 0.134)
  disc(ink, 0, 17.08, 0, 3.44, 0.9)
  for (let i = 0; i < 32; i++) {
    turn = ((i + 0.5) * PI) / 16
    plaque(i % 4 === 0 ? gold : glass, 0, 17.08, 3.46, 0.53, 0.6, 0.09)
  }
  turn = 0
  disc(cyan, 0, 17.59, 0, 3.73, 0.135)
  disc(slate, 0, 17.83, 0, 3.71, 0.34, 2.11)
  disc(grape, 0, 18.45, 0, 1.14, 0.93, 0.7)
  mast(0, 18.83, 0, 3.38)
  mast(-1.46, 17.92, 0.18, 1.88)
  mast(1.55, 17.92, -0.1, 2.58)
  vent(-0.94, 18, -1.08)
  vent(0.67, 18, -1.31)
}

function arcade() {
  // Elevated station concourse, ticket bays, cantilevered track.
  mass(navy, 0, 2.16, -0.86, 15.6, 4.32, 5.02, 0.5)
  mass(grape, 0, 6.54, -1.79, 14.77, 4.51, 3.13, 0.56)
  for (const x of [-5.61, -1.91, 1.91, 5.61]) {
    plaque(ink, x, 2.15, 1.681, 3.51, 3.86, 0.18, 0.24)
    for (let i = -2; i <= 2; i++) plaque(i % 2 ? glass : blue, x + i * 0.627, 2.13, 1.797, 0.559, 3.19, 0.109)
    plaque(iris, x, 3.58, 1.898, 3.1, 0.077, 0.13)
    windows(x * 0.91, 5.73, -0.193, 5, 4, 0.61, 0.77)
    for (let j = 0; j < 3; j++) plaque(j === 0 ? gold : mauve, x + (j - 1) * 0.43, 3.87, 1.826, 0.28, 0.13, 0.11)
  }
  for (const x of [-7.46, -3.74, 0, 3.74, 7.46]) {
    mass(slate, x, 2.31, 2.11, 0.62, 4.62, 1.14, 0.12)
    line(zinc, 2.32, x, 2.72, x - Math.sign(x || 1) * 1.5, 4.36, 0.321, 0.47)
    plaque(pink, x, 2.01, 2.696, 0.125, 3.66, 0.091)
  }
  for (const [y, h, z, d, c] of [
    [4.58, 0.46, 1.48, 4.59, slate],
    [4.73, 0.083, 3.81, 0.08, cyan],
    [4.94, 0.28, 2.12, 2.39, ink],
    [5.13, 0.12, 2.12, 1.96, iris],
    [8.91, 0.34, -0.35, 6.44, slate],
    [8.98, 0.125, 2.9, 0.073, pink],
  ]) {
    plaque(c, 0, y, z, 16, h, d)
  }
  for (let i = -7; i <= 7; i++) plaque(i % 3 === 0 ? gold : blue, i, 4.49, 3.796, 0.73, 0.116, 0.086)
  // Wayfinding repeats on the station ends.
  for (const s of [-1, 1]) {
    turn = (s * PI) / 2
    windows(0.84 * s, 0.73, 7.819, 5, 4, 0.69, 0.91)
    turn = 0
  }
  // Swept noses, pilot lights, belt stripes, pantographs.
  for (const sign of [-1, 1]) {
    const x = sign * 3.61
    const outline = [
      [-3.47, 5.21],
      [2.88, 5.21],
      [3.67, 5.54],
      [3.72, 5.86],
      [2.52, 7.12],
      [-3.25, 7.12],
      [-3.47, 6.93],
    ]
    if (sign < 0) outline.reverse()
    loft(
      zinc,
      [1.03, 3.12].map((z) => outline.map(([u, y]) => [x + sign * u, y, z])),
    )
    line(blue, 2.08, x + sign * 3.694, 5.939, x + sign * 2.68, 6.996, 0.107, 1.99)
    line(cyan, 2.08, x + sign * 3.536, 6.187, x + sign * 3.494, 6.231, 0.103, 1.81)
    for (const u of [-2.42, 2.42]) plaque(navy, x + u, 5.188, 2.09, 0.94, 0.169, 1.58)
    plaque(grape, x - sign * 0.19, 6.27, 3.159, 6.24, 1.14, 0.099, 0.219)
    for (let i = -3; i <= 3; i++) {
      const u = x + sign * (i * 0.839 - 0.19)
      plaque(i === 3 ? cyan : i % 3 === 1 ? gold : glass, u, 6.31, 3.24, 0.713, 0.73, 0.09, 0.113)
      plaque(ice, u, 6.6, 3.292, 0.51, 0.049, 0.036)
    }
    plaque(pink, x - sign * 0.053, 5.536, 3.144, 6.62, 0.163, 0.082)
    plaque(ice, x + sign * 3.36, 5.752, 3.164, 0.42, 0.134, 0.09)
    plaque(blue, x, 7.202, 2.1, 2.83, 0.18, 1.43)
    path(
      zinc,
      2.1,
      [
        [x - 0.63, 7.24],
        [x + 0.46, 7.81],
        [x - 0.56, 8.45],
      ],
      0.12,
    )
    plaque(mauve, x - 0.56, 8.46, 2.1, 0.69, 0.101, 0.64)
    for (let i = 0; i < 2; i++) vent(sign * (4.56 + i * 1.77), 9.07, -1.41)
  }
  plaque(ink, 0, 6.04, 2.04, 0.48, 1.47, 1.55)
  for (const x of [-7.77, -7.31, 7.31, 7.77]) plaque(gold, x, 4.922, 3.302, 0.17, 0.213, 0.061)
  plaque(ink, 0, 8.54, 2.1, 15.84, 0.085, 0.11)
  // Orbital logo and forward-raked channel lettering.
  plaque(ink, 0.32, 9.88, 1.19, 12.21, 2.67, 0.43, 0.38)
  plaque(mauve, 0.32, 9.88, 1.434, 11.86, 2.47, 0.081, 0.24)
  plaque(navy, 0.32, 9.88, 1.492, 11.68, 2.32, 0.068, 0.21)
  const alphabet = [
    [
      [
        [0.21, 0],
        [0, 0.21],
        [0, 0.79],
        [0.21, 1],
        [0.65, 1],
        [0.86, 0.79],
        [0.86, 0.21],
        [0.65, 0],
        [0.21, 0],
      ],
    ],
    [
      [
        [0, 0],
        [0, 1],
        [0.64, 1],
        [0.82, 0.82],
        [0.82, 0.64],
        [0.61, 0.48],
        [0, 0.48],
      ],
      [
        [0.36, 0.48],
        [0.84, 0],
      ],
    ],
    [
      [
        [0, 0],
        [0, 1],
        [0.62, 1],
        [0.81, 0.84],
        [0.81, 0.66],
        [0.62, 0.5],
        [0, 0.5],
      ],
      [
        [0.62, 0.5],
        [0.81, 0.34],
        [0.81, 0.16],
        [0.62, 0],
        [0, 0],
      ],
    ],
    [
      [
        [0.22, 0],
        [0.22, 1],
      ],
    ],
    [
      [
        [0, 1],
        [0.96, 1],
      ],
      [
        [0.48, 1],
        [0.48, 0],
      ],
    ],
  ]
  for (const [i, glyph] of alphabet.entries()) {
    const left = [-1.97, -0.27, 1.44, 3.06, 3.99][i]
    for (const p of glyph)
      path(
        cyan,
        1.63,
        p.map(([u, v]) => [left + u * 1.411 + v * 0.282, 9.21 + 1.392 * v]),
        0.183,
      )
  }
  const circle = (r, h, s) =>
    Array.from({ length: 25 }, (_, i) => {
      const t = (PI * i) / 12
      return [-3.89 + r * cos(t), 9.91 + h * sin(t) + s * cos(t)]
    })
  path(pink, 1.61, circle(0.74, 0.74, 0), 0.166)
  path(gold, 1.78, circle(1.31, 0.24, 0.49), 0.114)
  for (const x of [-7.15, 7.15]) mast(x, 9.07, 1.11, x > 0 ? 2.16 : 1.57)
  // The corner stations face away from the field. Behind the tracks
  // a ticket hall opens onto the street under a lit departures board.
  turn = PI
  for (const x of [-5.12, 0, 5.12]) {
    windows(x, 5.08, 3.395, 7, 4, 0.596, 0.926)
    plaque(ink, x, 1.93, 3.4, 4.56, 3.86, 0.14, 0.18)
    for (let panel = -2; panel <= 2; panel++) {
      const u = x + 0.855 * panel
      plaque(panel === 0 ? grape : glass, u, 1.79, 3.5, 0.78, 3.32, 0.09)
      plaque(panel === 0 ? pink : mauve, u, 1.53, 3.56, 0.76, 0.094, 0.051)
    }
    plaque(x === 0 ? cyan : iris, x, 3.58, 3.58, 4.24, 0.105, 0.12)
  }
  plaque(slate, 0, 4.18, 3.54, 15.42, 0.48, 0.56)
  plaque(pink, 0, 4.29, 3.855, 15.11, 0.094, 0.078)
  plaque(iris, 0, 8.96, 3.62, 15.66, 0.086, 0.12)
  for (const x of [-2.54, 2.54]) {
    plaque(ink, x, 6.44, 3.59, 0.64, 4.23, 0.25, 0.13)
    for (let i = 0; i < 7; i++) {
      plaque(i < 3 ? pink : gold, x, 5.04 + 0.48*i, 3.74, 0.32, 0.14, 0.08)
    }
  }
  turn = 0
}

const report = []
for (const [name, build] of [
  ['tower', tower],
  ['arcade', arcade],
]) {
  build()
  const mesh = D.meshes.new(name),
    obj = D.objects.new(name, mesh)
  C.scene.collection.objects.link(obj)
  await bulk.mesh_upload({
    object: name,
    positions: new Float32Array(pos),
    face_vertices: new Int32Array(faces),
    face_sizes: new Int32Array(counts),
    colors: new Float32Array(color),
    color_domain: 'POINT',
  })
  const stats = await ba.export.glb({ path: params.assets + '/' + name + '.glb', objects: [name] })
  if (stats.degenerate_tris || stats.non_manifold_edges) throw new Error(name + ' contains damaged geometry')
  report.push(stats)
  C.scene.render.engine = 'BLENDER_WORKBENCH'
  C.scene.display.shading.color_type = 'VERTEX'
  C.scene.display.shading.show_specular_highlight = false
  C.scene.view_settings.view_transform = 'Standard'
  await ba.session.save({ path: params.out + '/' + name + '.blend' })
  if (params.review) {
    const high = name === 'tower'
    const target = [0, 0, high ? 11 : 5.7]
    const positions = high
      ? [
          [12, -36, 13],
          [0, -38, 11],
          [30, -18, 27],
          [0, -17, 9],
        ]
      : [
          [9, -26, 9],
          [0, -26, 7],
          [20, -17, 19],
          [-1, -19, 9],
        ]
    const views = positions.map((location, i) => ({
      location,
      target: i === 3 ? [0, -2, 9] : target,
      lens: i === 3 ? 57 : 48,
    }))
    await ba.render.contact_sheet({
      views,
      preset: 'scene',
      path: params.out + '/' + name + '.png',
      tile_width: 540,
      tile_height: 540,
    })
  }
  D.objects.remove(obj, { do_unlink: true })
  pos.length = color.length = faces.length = counts.length = 0
}
return report
