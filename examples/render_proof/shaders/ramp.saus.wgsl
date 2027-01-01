// A data effect that reads nothing: how far right and how far down a texel is.
#include "data_fx"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f { return vec4f(data_uv(screen.at.xy), 0.0, 1.0); }
