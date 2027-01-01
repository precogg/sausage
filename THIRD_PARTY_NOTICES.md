# Third-Party Notices

Sausage itself is dual-licensed under the MIT License (`LICENSE-MIT`) and the Apache License, Version 2.0 (`LICENSE-APACHE`).

This file lists third-party software, shaders, and fonts linked into, adapted by, or bundled with Sausage. `sausage build` collects applicable license texts into `licenses/` beside the game binary. Distribute that directory with the game and its asset packs. See `sausage guide licenses` for details.

---

## Shipped / Linked Runtime Components

### SDL3
- **Source:** https://github.com/libsdl-org/SDL (pinned in `tools/lib/sources.ts`)
- **Used by:** `packages/sdl3`, `packages/audio`
- **License:** zlib License

```text
Copyright (C) 1997-2026 Sam Lantinga <slouken@libsdl.org>

This software is provided 'as-is', without any express or implied
warranty.  In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.
2. Altered source versions must be plainly marked as such, and must not
   be misrepresented as being the original software.
3. This notice may not be removed or altered from any source distribution.
```

---

### JoltPhysics
- **Source:** https://github.com/jrouwe/JoltPhysics (pinned in `tools/lib/sources.ts`)
- **Used by:** `packages/jolt`
- **License:** MIT License

```text
Copyright 2021 Jorrit Rouwe

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

---

### ENet
- **Source:** https://github.com/lsalzman/enet (pinned in `tools/lib/sources.ts`)
- **Used by:** `packages/net`
- **License:** MIT License

```text
Copyright (c) 2002-2013 Lee Salzman

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

---

### libsodium
- **Source:** https://github.com/jedisct1/libsodium (pinned in `tools/lib/sources.ts`)
- **Used by:** `packages/net`
- **License:** ISC, with additional notices for bundled code. `bun tools/build_deps.ts` assembles the full text from the pinned source into `packages/net/vendor/licenses/sodium.txt`.

### libopus
- **Source:** https://gitlab.xiph.org/xiph/opus (pinned in `tools/lib/sources.ts`)
- **Used by:** `packages/voice_native` (optional)
- **License:** BSD-3-Clause. `bun tools/build_deps.ts --with voice` copies the pinned upstream `COPYING` file, including its patent license references, into `packages/voice_native/vendor/licenses/opus.txt`.

### OpenXR Loader
- **Source:** https://github.com/KhronosGroup/OpenXR-SDK (pinned in `tools/lib/sources.ts`)
- **Used by:** `packages/openxr` (optional)
- **License:** Apache-2.0. It contains JsonCpp, which is in the public domain or under the MIT License. `bun tools/build_deps.ts --with xr` writes the texts of both into `packages/openxr/vendor/licenses/openxr_loader.txt`.

### Blood Standard Library and Packages
- **Source:** https://github.com/anomalyco/blood (version in `workspace.blood`, packages pinned in `package.lock`)
- **Used by:** the engine and its tools. `packages/assets` uses Blood's `lz4` and `semver` packages. `packages/cook` uses `semver` and other Blood packages, including `color`, `image`, `svg`, `toml`, and `xml`.
- **License:** MIT. See [packages/core/licenses/blood.txt](packages/core/licenses/blood.txt) for Blood's license and its own third-party notices.

### stb_vorbis
- **Source:** https://github.com/nothings/stb (pinned in `tools/lib/sources.ts`)
- **Used by:** `packages/audio`
- **License:** MIT License or Public Domain (Unlicense)

```text
ALTERNATIVE A - MIT License
Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

---

### AMD FidelityFX Super Resolution 1.0 (FSR 1.0)
- **Source:** Derived from `ffx_fsr1.h` (AMD FidelityFX Super Resolution 1.0)
- **Used by:** `shaders/upscale.frag.saus.wgsl`, `shaders/sharpen.frag.saus.wgsl` (compiled into `packages/render`)
- **License:** MIT License

```text
Copyright (c) 2021 Advanced Micro Devices, Inc. All rights reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```

---

### NVIDIA FXAA 3.11
- **Source:** https://github.com/NVIDIAGameWorks/GraphicsSamples
- **Used by:** `shaders/fxaa.frag.saus.wgsl` (compiled into `packages/render`)
- **License:** BSD-3-Clause. See [packages/render/licenses/fxaa.txt](packages/render/licenses/fxaa.txt).

### PCG32
- **Source:** https://www.pcg-random.org
- **Used by:** `core.Rng` in `packages/core`
- **License:** MIT. See [packages/core/licenses/pcg.txt](packages/core/licenses/pcg.txt).

### Tone Mapping Curves
- **Source:** Godot Engine for the filmic and AgX curves, and Stephen Hill's ACES fit from Baking Lab.
- **Used by:** `shaders/curve.part.saus.wgsl` (compiled into `packages/render`)
- **License:** MIT. See [packages/render/licenses/tonemap.txt](packages/render/licenses/tonemap.txt).

### GCC Runtime Libraries (`libstdc++`, `libgcc_eh`) — Linux builds
- **Used by:** `packages/jolt` and `packages/openxr` (statically linked on Linux by `tools/build_deps.ts`)
- **License:** GPL-3.0-or-later WITH GCC-exception-3.1

When built with GCC on Linux, `libstdc++.a` and `libgcc_eh.a` are covered by the [GCC Runtime Library Exception 3.1](https://www.gnu.org/licenses/gcc-exception-3.1.en.html), which permits static linking into software under any license (including permissive and proprietary licenses) without imposing copyleft obligations on the combined binary.

---

### Steamworks Flat C ABI Reference (`packages/steam`)
- **Used by:** `packages/steam/csrc/steam_flat.h`
- **Notes:** No Steamworks SDK files are included or redistributed in this repository; `libsteam_api` is loaded dynamically at runtime when present. Struct layouts, callback IDs, and flat accessor declarations in `packages/steam/csrc/steam_flat.h` were written from public Steamworks documentation and cross-checked against:
  - `ValveSoftware/GameNetworkingSockets` (BSD-3-Clause)
  - `Noxime/steamworks-rs` (MIT OR Apache-2.0)

---

## Build, Cooking & Development-Only Components

These components are used during asset cooking or `sausage dev` and are not linked into shipped game binaries.

### bnaga
- **Source:** https://github.com/Joseluk/bgpu (`pkg/bnaga`, pinned in `package.lock`)
- **Used by:** `packages/cook`, and so the `sausage` command of a release
- **License:** MIT License. It is a port of naga and has work of others in it, whose notices follow its own.

```text
MIT License

Copyright (c) 2026 José García

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

From bnaga's own `THIRD-PARTY-NOTICES.md`, at the commit in `package.lock`:

#### naga

bnaga is a port of [naga](https://github.com/gfx-rs/wgpu/tree/trunk/naga), and its tests are adapted from
naga's. It is available under the MIT License or the Apache License 2.0. bnaga uses it under the
MIT License:

```text
MIT License

Copyright (c) 2026 The gfx-rs developers

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

#### pp-rs

`pkg/bnaga/glsl_in/pp_*.blood`, the preprocessor and lexer for GLSL, are ported from
[pp-rs](https://github.com/Kangz/glslpp-rs) 0.2.1:

```text
BSD 3-Clause License

Copyright (c) 2020, Corentin Wallez
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

#### Unicode Character Database

The tables in `pkg/bnaga/wgsl/xid.blood` and `pkg/bnaga/glsl_in/pp_xid.blood` are generated with the
[unicode-ident](https://github.com/dtolnay/unicode-ident) and
[unicode-xid](https://github.com/unicode-rs/unicode-xid) crates from Unicode data files:

```text
UNICODE LICENSE V3

COPYRIGHT AND PERMISSION NOTICE

Copyright © 1991-2023 Unicode, Inc.

NOTICE TO USER: Carefully read the following legal agreement. BY
DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.

Permission is hereby granted, free of charge, to any person obtaining a
copy of data files and any associated documentation (the "Data Files") or
software and any associated documentation (the "Software") to deal in the
Data Files or Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, and/or sell
copies of the Data Files or Software, and to permit persons to whom the
Data Files or Software are furnished to do so, provided that either (a)
this copyright and permission notice appear with all copies of the Data
Files or Software, or (b) this copyright and permission notice appear in
associated Documentation.

THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
THIRD PARTY RIGHTS.

IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
FILES OR SOFTWARE.

Except as contained in this notice, the name of a copyright holder shall
not be used in advertising or otherwise to promote the sale, use or other
dealings in these Data Files or Software without prior written
authorization of the copyright holder.
```

---

### DirectX Shader Compiler (DXC) — Optional
- **Source:** https://github.com/microsoft/DirectXShaderCompiler (fetched on demand by `tools/get_dxc.ts` for DXIL cooking only)
- **License:** University of Illinois / NCSA Open Source License & Apache-2.0 WITH LLVM-exception
- **Notes:** Only `dxc` and `libdxcompiler` are invoked at cook time; DXC is never linked into or shipped with games.

---

### OpenMono Font (Dev Overlay and Deck)
- **Source:** https://github.com/anomalyco/openmono (built into `packages/runner/font/overlay.font` by `tools/make_dev_font.ts`)
- **Used by:** `packages/runner` and `packages/deck` (`sausage dev` only; not shipped in production games)
- **License:** SIL Open Font License 1.1 — full copyright and license text in `packages/runner/font/OFL.txt`.

---

### Barlow Semi Condensed Font (Dev Overlay and Deck)
- **Source:** https://github.com/jpt/barlow (weights 500, 600 and 700, built into `packages/runner/font/label.font`, `strong.font` and `bold.font` by `tools/make_dev_font.ts`)
- **Used by:** `packages/runner` and `packages/deck` (`sausage dev` only; not shipped in production games)
- **License:** SIL Open Font License 1.1 — full copyright and license text in `packages/runner/font/OFL-Barlow.txt`.

---

## Example / Showcase Game Assets

### Lato Font
- **Source:** http://www.latofonts.com (Copyright (c) 2010-2011, Łukasz Dziedzic)
- **Used by:** `games/ragball`
- **License:** SIL Open Font License 1.1 — full license text in `games/ragball/licenses/Lato-OFL.txt`.
