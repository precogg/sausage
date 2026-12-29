// Where things are in sky_map, for the shader that draws it and those that read it. It is 512x256, with squares that have all
// directions each: first the picture as a mirror shows it and four blurred copies, then the light on a matte surface from
// above the horizon and from below it. Each square has a border of one texel, so that smoothing does not reach its neighbour.
const SKY_MAP_SIZE = vec2f(512.0, 256.0);
const SKY_TILES = array<vec3f, 7>( // x, y and size
    vec3f(0.0, 0.0, 256.0), vec3f(256.0, 0.0, 128.0), vec3f(384.0, 0.0, 128.0), vec3f(256.0, 128.0, 128.0), vec3f(384.0, 128.0, 64.0),
    vec3f(448.0, 128.0, 64.0), vec3f(384.0, 192.0, 64.0),
);
const SKY_BLURS: f32 = 4.0; // the last has roughness 1, and the ones before it are as far apart
const SKY_ABOVE = 5u;
const SKY_BELOW = 6u;

// An octahedron folded open to a square: up is the middle, and all four corners are down.
fn sky_unfolded(dir: vec3f) -> vec2f {
    var p = dir.xz / (abs(dir.x) + abs(dir.y) + abs(dir.z));
    if dir.y < 0.0 {
        p = (1.0 - abs(p.yx)) * select(vec2f(-1.0), vec2f(1.0), p >= vec2f(0.0));
    }
    return p * 0.5 + 0.5;
}

// Also for a place just outside of the square, which goes on at the mirrored place of the same edge.
fn sky_folded(square: vec2f) -> vec3f {
    var at = square;
    if at.x < 0.0 || at.x > 1.0 {
        at = vec2f(select(2.0 - at.x, -at.x, at.x < 0.0), 1.0 - at.y);
    }
    if at.y < 0.0 || at.y > 1.0 {
        at = vec2f(1.0 - at.x, select(2.0 - at.y, -at.y, at.y < 0.0));
    }
    let p = at * 2.0 - 1.0;
    let y = 1.0 - abs(p.x) - abs(p.y);
    let fold = max(-y, 0.0);
    return normalize(vec3f(p.x + select(fold, -fold, p.x >= 0.0), y, p.y + select(fold, -fold, p.y >= 0.0)));
}

// Where in the whole map a direction of a square is, in uv.
fn sky_map_uv(tile: u32, dir: vec3f) -> vec2f {
    var tiles = SKY_TILES;
    let t = tiles[tile];
    return (t.xy + 1.0 + sky_unfolded(dir) * (t.z - 2.0)) / SKY_MAP_SIZE;
}
