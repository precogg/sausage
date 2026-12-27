// It takes all of a Surface though it reads none: Direct3D 12 links it to the vertex shader by register (ADR 0069).
#include "mesh_io"
#include "fight"

@fragment fn main(s: Surface, @builtin(position) at: vec4f) -> @location(0) vec4f { return fight_at(at); }
