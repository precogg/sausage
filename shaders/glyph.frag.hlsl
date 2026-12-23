// The built-in text.
#include "text_fx.hlsli"

float4 main(TextGlyph g) : SV_Target0 {
    return plain(g);
}
