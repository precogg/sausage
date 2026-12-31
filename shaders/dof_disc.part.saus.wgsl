// A disc of rings with 8, 16, 24 and more taps, so that every tap stands for the same area.
#include "lens"

const TURN: f32 = 6.2831853;

// The gap between rings stays at two texels up to a radius of 12.
fn rings_for(radius: f32) -> i32 { return clamp(i32(ceil(radius * 0.5)), 1, 6); }

fn taps_of(rings: i32) -> f32 { return f32(1 + 4 * rings * (rings + 1)); }
