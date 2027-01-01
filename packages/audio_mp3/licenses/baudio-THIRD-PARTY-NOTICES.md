# Third-party notices

The [MIT license](LICENSE) covers original work in baudio. The following notice covers the upstream algorithms.

## miniaudio

[miniaudio 0.11.26](https://github.com/mackron/miniaudio/tree/877ea4a7c2601c7b0f2a44e83dfac42e6470fea6)
by David Reid is used under the MIT No Attribution option. The float mixing, stereo balance and pan,
and linear ramp calculations in `pkg/baudio` adapt `ma_mix_pcm_frames_f32`, `ma_panner`,
`ma_fader` and `ma_mix_f32_fast` from that revision of `miniaudio.h`.
The models in `pkg/baudio/spatial` adapt the attenuation, speaker vectors, cone gain and
Doppler calculations of `ma_spatializer`. The scaling and truncation rules in
`pkg/baudio/encoding.blood` follow the scalar `ma_pcm_*_to_f32__reference` and
`ma_pcm_f32_to_*__reference` functions with no dither. `pkg/baudio/resampler.blood`
adapts the clock of `ma_linear_resampler` and the Butterworth response of `ma_lpf` and
`ma_lpf2`, using a different numerical filter structure. The layouts and weights in `pkg/baudio/channels.blood` and
`pkg/baudio/spatial/speakers.blood` adapt `ma_channel_converter`, the Microsoft channel
map and `ma_calculate_channel_position_rectangular_weight`. The test programs in
`tools/reference` call the original implementation separately,
including its FLAC decoder. The MP3 decoder and generated tables in `pkg/baudio/mp3`
also adapt the embedded dr_mp3 0.7.4 under the same license. See the
[MP3 source and table notice](docs/mp3-notice.md) for the functions, formulas and reproduction
command. The header is used only for comparison and table generation.

```text
This software is available as a choice of the following licenses. Choose
whichever you prefer.

===============================================================================
ALTERNATIVE 1 - Public Domain (www.unlicense.org)
===============================================================================
This is free and unencumbered software released into the public domain.

Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non-commercial, and by any means.

In jurisdictions that recognize copyright laws, the author or authors of this
software dedicate any and all copyright interest in the software to the public
domain. We make this dedication for the benefit of the public at large and to
the detriment of our heirs and successors. We intend this dedication to be an
overt act of relinquishment in perpetuity of all present and future rights to
this software under copyright law.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

For more information, please refer to <http://unlicense.org/>

===============================================================================
ALTERNATIVE 2 - MIT No Attribution
===============================================================================
Copyright 2026 David Reid

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Format references and external test tools

The native FLAC reader follows [RFC 9639](https://www.rfc-editor.org/rfc/rfc9639.html).
The Ogg Vorbis reader implements the Xiph.Org framing and Vorbis I specifications.
Its [implementation notes](docs/vorbis-notice.md) give the references and numerical conventions.
The optional comparison scripts run an independently installed FFmpeg to encode or decode
synthetic test signals. No FFmpeg, libmp3lame or libvorbis binaries or source are included.
