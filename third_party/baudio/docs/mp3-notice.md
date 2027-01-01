# MP3 third-party notice

The decoder uses the embedded dr_mp3 0.7.4 in David Reid’s
[miniaudio 0.11.26](https://github.com/mackron/miniaudio/blob/877ea4a7c2601c7b0f2a44e83dfac42e6470fea6/miniaudio.h)
at revision `877ea4a7c2601c7b0f2a44e83dfac42e6470fea6`, under the MIT No Attribution option below.

- `tools/mp3/tables.py` extracts and rearranges the scalefactor band widths, partitions, field
  widths and pre-emphasis coefficients from `ma_dr_mp3_L3_read_side_info` and
  `ma_dr_mp3_L3_decode_scalefactors`, and the prefix lookups, offsets and linbit widths from
  `ma_dr_mp3_L3_huffman`. It expands the paired coefficients of `ma_dr_mp3d_synth` and
  `ma_dr_mp3d_synth_pair` into a 512-entry synthesis window. The result is
  `pkg/baudio/mp3/tables.blood`. Decoding does not require the generator.
- The layer, rate, scale, bit reservoir, alias reduction, mid/side, MPEG-1 intensity stereo
  (including the pan ratios) and delay calculations follow
  the corresponding dr_mp3 routines. The Blood implementation uses bounded slices and direct
  cosine sums for the transforms. See [the decoder guide](mp3.md) for formulas.
- To regenerate, run `python tools/mp3/tables.py path/to/miniaudio.h` at the repository root.
  The script requires the exact header SHA-256 used by `tools/compare.py`.

```text
MIT No Attribution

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
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```
