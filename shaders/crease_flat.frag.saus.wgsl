// Ink on edges and folds when the scene has one sample per pixel and no depth attachment.
#include "crease"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    return crease_at(screen).color;
}
