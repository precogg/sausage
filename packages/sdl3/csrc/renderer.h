#pragma once
// The baseline SDL_GPU renderer: per pane a sun shadow map and an HDR MSAA scene, then tonemap and 2D UI over all of
// them. Owns every GPU object; the window belongs to the caller. Handles are 1-based; 0 is "none" or failure.
#include "sdl3_shim.h"

#if !__has_include(<SDL3/SDL.h>)
#error "native dependencies are not built: run python3 tools/build_deps.py"
#endif
#include <SDL3/SDL.h>

typedef struct SgRenderer SgRenderer;

// window == NULL renders to an offscreen target that can be read back.
SgRenderer *sg_renderer_create(SDL_Window *window, uint32_t width, uint32_t height);
void sg_renderer_destroy(SgRenderer *r);

uint32_t sg_renderer_load_mesh(SgRenderer *r, const uint8_t *data, size_t len);
uint32_t sg_renderer_load_png(SgRenderer *r, const uint8_t *data, size_t len, bool srgb, bool mipmaps);
uint32_t sg_renderer_load_rgba(SgRenderer *r, const uint8_t *rgba, size_t len, uint32_t width);
uint32_t sg_renderer_add_material(SgRenderer *r, const SgMaterialDesc *material);

bool sg_renderer_draw(SgRenderer *r, const SgFrameData *f);

SgGpuStats sg_renderer_stats(const SgRenderer *r);
// The last offscreen frame as tightly packed RGBA8, or NULL.
const uint8_t *sg_renderer_pixels(const SgRenderer *r);
