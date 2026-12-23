/* The game library's own copy of the table's address, and one call through it per function. */
#include "sausage_api.h"

static const SausageApi *g;

/* 0 when the runner's table is not the one this library was compiled for. */
uint32_t sausage_guest_bind(uint64_t api) {
    const SausageApi *a = (const SausageApi *)(uintptr_t)api;
    if (!a || a->size != sizeof *a || a->version != SAUSAGE_API_VERSION) return 0;
    g = a;
    return 1;
}

uint32_t sausage_guest_load_mesh(const uint8_t *cooked, size_t len) { return g->load_mesh(g->ctx, cooked, len); }
uint32_t sausage_guest_load_png(const uint8_t *png, size_t len, uint32_t srgb, uint32_t mipmaps) { return g->load_png(g->ctx, png, len, srgb, mipmaps); }
uint32_t sausage_guest_load_rgba(const uint8_t *rgba, size_t len, uint32_t width) { return g->load_rgba(g->ctx, rgba, len, width); }
uint32_t sausage_guest_add_target(uint32_t width, uint32_t height) { return g->add_target(g->ctx, width, height); }
uint32_t sausage_guest_add_surface(const uint8_t *cooked, size_t len) { return g->add_surface(g->ctx, cooked, len); }
uint32_t sausage_guest_reload_surface(uint32_t surface, const uint8_t *cooked, size_t len) { return g->reload_surface(g->ctx, surface, cooked, len); }
uint32_t sausage_guest_add_material(const void *desc, size_t count) { return g->add_material(g->ctx, desc, count); }
uint32_t sausage_guest_render_frame(SAUSAGE_FRAME_PARAMS) { return g->render_frame(g->ctx, SAUSAGE_FRAME_ARGS); }
uint32_t sausage_guest_render_to(uint32_t target, SAUSAGE_FRAME_PARAMS) { return g->render_to(g->ctx, target, SAUSAGE_FRAME_ARGS); }

void sausage_guest_poll(void *input_frame, size_t count) { g->poll(g->ctx, input_frame, count); }

uint32_t sausage_guest_add_static_box(float px, float py, float pz, float hx, float hy, float hz, float friction) {
    return g->add_static_box(g->ctx, px, py, pz, hx, hy, hz, friction);
}
uint32_t sausage_guest_add_dynamic_box(float px, float py, float pz, float hx, float hy, float hz, float mass, float friction, float restitution) {
    return g->add_dynamic_box(g->ctx, px, py, pz, hx, hy, hz, mass, friction, restitution);
}
uint32_t sausage_guest_add_upright_box(float px, float py, float pz, float hx, float hy, float hz, float mass, float friction) {
    return g->add_upright_box(g->ctx, px, py, pz, hx, hy, hz, mass, friction);
}
void sausage_guest_step(float dt) { g->step(g->ctx, dt); }
uint32_t sausage_guest_capture(const uint32_t *ids, size_t id_count, void *out, size_t out_count) { return g->capture(g->ctx, ids, id_count, out, out_count); }
uint32_t sausage_guest_capture_contacts(void *out, size_t out_count) { return g->capture_contacts(g->ctx, out, out_count); }
void sausage_guest_flush(const void *cmds, size_t count) { g->flush(g->ctx, cmds, count); }
uint32_t sausage_guest_overlap_sphere(float cx, float cy, float cz, float radius, uint32_t exclude_id, uint32_t *out_ids, size_t out_count) {
    return g->overlap_sphere(g->ctx, cx, cy, cz, radius, exclude_id, out_ids, out_count);
}

uint64_t sausage_guest_asset(const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len) { return g->asset(g->ctx, name, name_len, out, out_len); }
