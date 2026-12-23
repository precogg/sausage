#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The structs match their namesakes in packages/platform/src/types.blood and packages/jolt/src/ffi.blood
// field for field. packages/jolt/src/world_tests.blood checks the sizes.

typedef struct SgBodyObs {
    uint32_t id;
    float pos_x, pos_y, pos_z;
    float rot_x, rot_y, rot_z, rot_w;
    float vel_x, vel_y, vel_z;
    float spin_x, spin_y, spin_z;
    float inv_mass;
    uint32_t contact_count;
    float peak_impulse;
    uint32_t sleeping;
} SgBodyObs;

typedef struct SgContactObs {
    uint32_t body_a, body_b;
    float px, py, pz;
    float nx, ny, nz;
    float impulse;
} SgContactObs;

typedef struct SgBodyCmd {
    uint32_t id;
    uint32_t flags;
    float ix, iy, iz;
    float tx, ty, tz;
} SgBodyCmd;

typedef struct SgWorldStats {
    uint32_t bodies, active_bodies, max_bodies;
    uint32_t contacts;         // in the last step
    uint32_t dropped_contacts; // in the last step: over the record limit
    uint32_t step_errors;      // EPhysicsUpdateError bits of every step so far
    uint32_t rejected_bodies, rejected_cmds;
    uint32_t last_reject; // SG_REJECT_*
} SgWorldStats;

enum { SG_REJECT_NONE, SG_REJECT_NOT_FINITE, SG_REJECT_SIZE, SG_REJECT_MASS, SG_REJECT_FULL, SG_REJECT_UNKNOWN_BODY };

// Sizes of SgBodyObs, SgContactObs, SgBodyCmd and SgWorldStats.
void sausage_jolt_layout(uint32_t *out, size_t out_count);

uint64_t sausage_jolt_create(void);
void sausage_jolt_destroy(uint64_t world);

// Each returns the new body, or 0 with the reason in the stats.
uint32_t sausage_jolt_add_static_box(
    uint64_t world,
    float px, float py, float pz,
    float hx, float hy, float hz,
    float friction);

uint32_t sausage_jolt_add_dynamic_box(
    uint64_t world,
    float px, float py, float pz,
    float hx, float hy, float hz,
    float mass, float friction, float restitution);

// A dynamic box that never rotates: a character's body.
uint32_t sausage_jolt_add_upright_box(
    uint64_t world,
    float px, float py, float pz,
    float hx, float hy, float hz,
    float mass, float friction);

void sausage_jolt_step(uint64_t world, float dt);

uint32_t sausage_jolt_capture(
    uint64_t world,
    const uint32_t *ids, size_t id_count,
    SgBodyObs *out, size_t out_count);

// The last step's contacts, ordered by body pair. Returns how many were written.
uint32_t sausage_jolt_capture_contacts(uint64_t world, SgContactObs *out, size_t out_count);

void sausage_jolt_flush(uint64_t world, const SgBodyCmd *cmds, size_t cmd_count);

uint32_t sausage_jolt_overlap_sphere(
    uint64_t world,
    float cx, float cy, float cz,
    float radius,
    uint32_t exclude_id,
    uint32_t *out_ids, size_t out_cap);

enum { SG_RESTORE_OK, SG_RESTORE_DAMAGED, SG_RESTORE_VERSION };

// Takes a snapshot of the whole world and returns its size. `read_save` copies the last one out.
uint64_t sausage_jolt_save(uint64_t world);
uint64_t sausage_jolt_read_save(uint64_t world, uint8_t *out, size_t out_len);

// Makes the world what it was when the snapshot was taken, in this world or another. Bodies added since are gone.
// SG_RESTORE_*; anything but OK leaves the world as it was. The refusals counted in the stats are not part of it.
uint32_t sausage_jolt_restore(uint64_t world, const uint8_t *snapshot, size_t size);

void sausage_jolt_stats(uint64_t world, SgWorldStats *out, size_t out_count);

#ifdef __cplusplus
}
#endif
