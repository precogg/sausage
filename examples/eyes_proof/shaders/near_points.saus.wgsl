// Green where what is seen lies next to one of the points, by the way back from the picture to the world; red elsewhere.
#include "post_fx"

struct Params { points: array<vec4f, 8> }
@slot(1) var<uniform> params: Params;

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = world_at(pane_uv(screen.at.xy));
    var near = false;
    for (var i = 0; i < 8; i++) {
        near = near || distance(at, params.points[i].xyz) < 0.06;
    }
    return vec4f(select(1.0, 0.0, near), select(0.0, 1.0, near), 0.0, 1.0);
}
