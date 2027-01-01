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
    float impulse;    // N s along the normal in the last step
    float fx, fy, fz; // N s of friction on body_b
} SgContactObs;

typedef struct SgBodyCmd {
    uint32_t id;
    uint32_t flags;
    float ix, iy, iz;
    float tx, ty, tz, tw;
} SgBodyCmd;

typedef struct SgV3 { float x, y, z; } SgV3;
typedef struct SgQuat { float x, y, z, w; } SgQuat;

enum { SG_SHAPE_BOX, SG_SHAPE_SPHERE, SG_SHAPE_CAPSULE, SG_SHAPE_POINT, SG_SHAPE_HULL, SG_SHAPE_MESH, SG_SHAPE_HEIGHTFIELD };
enum { SG_MOTION_DYNAMIC, SG_MOTION_FIXED, SG_MOTION_UPRIGHT, SG_MOTION_KINEMATIC };
enum { SG_JOINT_FIXED, SG_JOINT_HINGE, SG_JOINT_SWING_TWIST, SG_JOINT_SIX_DOF };
enum { SG_MOTOR_OFF, SG_MOTOR_VELOCITY, SG_MOTOR_POSITION, SG_MOTOR_BOTH };

typedef struct SgShape {
    uint32_t kind; // SG_SHAPE_*
    SgV3 size;     // box: half extents; sphere: radius; capsule: radius and half the length of its straight part, along Y
    SgV3 pos;      // in the body
    SgQuat rot;
    uint32_t collider; // for a hull, mesh or heightfield, which has its size from there; 0 for the others
} SgShape;

typedef struct SgBodyDesc {
    uint32_t motion; // SG_MOTION_*
    SgShape shape;
    uint32_t first_part, part_count; // with a count, these parts are the shape and `shape` is not read
    SgV3 pos;
    SgQuat rot;
    float mass, friction, restitution, linear_damping, angular_damping, gravity;
    uint32_t layer, mask, group;
    uint32_t is_sensor; // touches nothing, never sleeps, and reports what overlaps it
    uint32_t swept; // continuous collision, while it is dynamic
} SgBodyDesc;

enum {
    SG_CHANGE_POSE = 1, SG_CHANGE_MASS = 2, SG_CHANGE_SURFACE = 4, SG_CHANGE_DAMPING = 8, SG_CHANGE_GRAVITY = 16,
    SG_CHANGE_LAYERS = 32, SG_CHANGE_GROUP = 64, SG_CHANGE_MOTION = 128, SG_CHANGE_ALL = 255
};

typedef struct SgBodyChange {
    uint32_t id, flags; // SG_CHANGE_*: which of these are meant
    SgV3 pos;
    SgQuat rot;
    float mass, friction, restitution, linear_damping, angular_damping, gravity;
    uint32_t layer, mask, group;
    uint32_t motion; // SG_MOTION_*, but never to or from SG_MOTION_FIXED
} SgBodyChange;

typedef struct SgPairRule { uint32_t a, b, collide; } SgPairRule;

typedef struct SgJointDesc {
    uint32_t kind; // SG_JOINT_*
    uint32_t a, b; // 0: the world
    uint32_t collide; // whether the two bodies still touch each other
    SgV3 pos_a; SgQuat rot_a; // the joint's frame in each body
    SgV3 pos_b; SgQuat rot_b;
    SgV3 angle_min, angle_max; // radians: twist about x, swing about y and z
    SgV3 move_min, move_max;   // metres, SG_JOINT_SIX_DOF only
} SgJointDesc;

typedef struct SgJointDrive {
    uint32_t id, motor; // SG_MOTOR_*
    uint32_t body_space; // `rot` is b's rotation as seen from a, and `spin` is in b's axes, rather than the joint's
    SgQuat rot;
    SgV3 spin, pos, vel;
    float frequency, damping, max_torque, max_force, friction;
} SgJointDrive;

typedef struct SgJointObs {
    uint32_t id, a, b, kind;
    SgQuat rot; // b's frame in a's
    float gap;  // metres the two anchors are apart, beyond what the joint allows
    float over; // radians past the limits
    float motor_impulse; // N m s in the last step
    SgV3 at_a, at_b;     // the anchors in the world
    SgQuat frame;        // a's frame in the world
    SgV3 angle_min, angle_max;
} SgJointObs;

typedef struct SgMassObs {
    uint32_t id;
    float inv_mass;
    SgV3 center; // of mass, in the world
    float inv_xx, inv_yy, inv_zz, inv_xy, inv_xz, inv_yz; // inverse inertia about it, in world axes
} SgMassObs;

typedef struct SgShapeObs {
    uint32_t body, kind, motion, sleeping;
    SgV3 size, pos; // half the bounds for one that has a collider
    SgQuat rot;
    uint32_t collider;
} SgShapeObs;

typedef struct SgColliderObs {
    uint32_t id, kind;
    uint32_t uses;    // shapes of bodies that are made of it
    uint32_t removed; // it goes when the last of these does
    uint32_t points, triangles, bytes;
    SgV3 min, max;
} SgColliderObs;

typedef struct SgCast {
    uint32_t kind; // SG_SHAPE_*; a point makes it a ray
    SgV3 size;
    SgQuat rot;
    SgV3 from, to;
    uint32_t mask; // layers that can be hit
    uint32_t ignore_body, ignore_group;
} SgCast;

typedef struct SgCastHit {
    uint32_t body;  // 0: nothing was hit
    float fraction; // of the way from `from` to `to`
    SgV3 point, normal; // on the body that was hit, pointing out of it
} SgCastHit;

typedef struct SgOverlapPair { uint32_t sensor, other; } SgOverlapPair;

typedef struct SgWorldStats {
    uint32_t bodies, active_bodies, max_bodies; // sensors are always active, fixed ones too
    uint32_t contacts;         // in the last step
    uint32_t dropped_contacts; // in the last step: over the record limit
    uint32_t step_errors;      // EPhysicsUpdateError bits of every step so far
    uint32_t rejected_bodies, rejected_cmds;
    uint32_t last_reject; // SG_REJECT_*
    uint32_t last_reject_at; // its place in the batch it came in
    uint32_t joints, max_joints, rejected_joints;
    uint32_t overlaps, dropped_overlaps; // in the last step, as with contacts
    uint32_t colliders, max_colliders, rejected_colliders;
} SgWorldStats;

enum {
    SG_REJECT_NONE, SG_REJECT_NOT_FINITE, SG_REJECT_SIZE, SG_REJECT_MASS, SG_REJECT_FULL, SG_REJECT_UNKNOWN_BODY,
    SG_REJECT_UNKNOWN_JOINT, SG_REJECT_JOINTS_FULL, SG_REJECT_ROTATION, SG_REJECT_LIMITS, SG_REJECT_PARTS,
    SG_REJECT_KIND, SG_REJECT_PAIR, SG_REJECT_MOTOR, SG_REJECT_HULL, SG_REJECT_MESH, SG_REJECT_HEIGHTFIELD,
    SG_REJECT_COLLIDER, SG_REJECT_COLLIDERS_FULL, SG_REJECT_SURFACE, SG_REJECT_MOTION, SG_REJECT_CAST
};

// Sizes of the structs above, in this order: BodyObs, ContactObs, BodyCmd, WorldStats, Shape, BodyDesc, BodyChange,
// PairRule, JointDesc, JointDrive, JointObs, MassObs, ShapeObs, Cast, CastHit, OverlapPair, ColliderObs.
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

// Shapes made from points, for any number of bodies. Each returns the collider, or 0 with the reason in the stats. The same
// numbers give the same id for as long as it lives. A mesh's front is where its corners go round counterclockwise.
uint32_t sausage_jolt_add_convex_hull(uint64_t world, const SgV3 *points, size_t point_count, float convex_radius);
uint32_t sausage_jolt_add_triangle_mesh(uint64_t world, const SgV3 *vertices, size_t vertex_count, const uint32_t *indices, size_t index_count);
// Sample x of row z stands at offset + scale * (x, sample, z).
uint32_t sausage_jolt_add_heightfield(
    uint64_t world, const float *samples, size_t count, uint32_t sample_count,
    float ox, float oy, float oz, float sx, float sy, float sz);
// No new body can have them. One that bodies still have stays until the last of these is gone. Returns how many there were.
uint32_t sausage_jolt_remove_colliders(uint64_t world, const uint32_t *ids, size_t count);
// A collider as lines, two points each, in its own space. Returns how many points there are, which may be more than fit.
uint32_t sausage_jolt_capture_collider(uint64_t world, uint32_t id, SgV3 *out, size_t out_count);
// All colliders. Returns how many there are, which may be more than fit.
uint32_t sausage_jolt_view_colliders(uint64_t world, SgColliderObs *out, size_t out_count);

// Writes one id for each description, 0 for a refused one, and returns how many were made. `parts` may be shared.
uint32_t sausage_jolt_add_bodies(
    uint64_t world,
    const SgBodyDesc *descs, size_t desc_count,
    const SgShape *parts, size_t part_count,
    uint32_t *out_ids, size_t out_count);

// Also removes their joints and pair rules, and wakes what they touched. Returns how many there were.
uint32_t sausage_jolt_remove_bodies(uint64_t world, const uint32_t *ids, size_t count);
// All bodies and joints, and their numbers start over. Colliders stay.
void sausage_jolt_clear(uint64_t world);

void sausage_jolt_change_bodies(uint64_t world, const SgBodyChange *changes, size_t count);
void sausage_jolt_set_pairs(uint64_t world, const SgPairRule *rules, size_t count);

uint32_t sausage_jolt_add_joints(uint64_t world, const SgJointDesc *descs, size_t count, uint32_t *out_ids, size_t out_count);
uint32_t sausage_jolt_remove_joints(uint64_t world, const uint32_t *ids, size_t count);
void sausage_jolt_drive_joints(uint64_t world, const SgJointDrive *drives, size_t count);

// Without ids, all joints. Returns how many were written; the id of an unknown joint comes back as 0.
uint32_t sausage_jolt_capture_joints(uint64_t world, const uint32_t *ids, size_t id_count, SgJointObs *out, size_t out_count);
uint32_t sausage_jolt_capture_mass(uint64_t world, const uint32_t *ids, size_t id_count, SgMassObs *out, size_t out_count);
// Every shape of every body. Returns how many there are, which may be more than fit.
uint32_t sausage_jolt_capture_shapes(uint64_t world, SgShapeObs *out, size_t out_count);

// The first hit of each ray or moving shape. Returns how many hit something.
uint32_t sausage_jolt_cast(uint64_t world, const SgCast *casts, size_t count, SgCastHit *out, size_t out_count);

void sausage_jolt_step(uint64_t world, float dt);

uint32_t sausage_jolt_capture(
    uint64_t world,
    const uint32_t *ids, size_t id_count,
    SgBodyObs *out, size_t out_count);

// The last step's contacts, ordered by body pair and then by their numbers, whatever the threads did. Body `a` has the lower
// id, and the normal points from it to `b`. A body that was moved, removed or given another motion since is in none, and the
// same goes for overlaps and for what `capture` counts. Returns how many were written.
uint32_t sausage_jolt_capture_contacts(uint64_t world, SgContactObs *out, size_t out_count);

// What was inside each sensor in the last step, asleep or not: each pair once, ordered by sensor and then by the other.
// Two sensors in each other make two pairs. Returns how many were written; the stats have how many there are.
uint32_t sausage_jolt_capture_overlaps(uint64_t world, SgOverlapPair *out, size_t out_count);

void sausage_jolt_flush(uint64_t world, const SgBodyCmd *cmds, size_t cmd_count);

uint32_t sausage_jolt_overlap_sphere(
    uint64_t world,
    float cx, float cy, float cz,
    float radius,
    uint32_t exclude_id,
    uint32_t *out_ids, size_t out_cap);

enum { SG_RESTORE_OK, SG_RESTORE_DAMAGED, SG_RESTORE_VERSION, SG_RESTORE_LACKS };

// Takes a snapshot of the whole world and returns its size. `read_save` copies the last one out. A light one names its
// colliders without holding them: only this world can restore it, and it keeps the last 256 MiB of those that are gone.
uint64_t sausage_jolt_save(uint64_t world, uint32_t light);
// Makes a light snapshot whole, for `read_save` to copy out. SG_RESTORE_*.
uint32_t sausage_jolt_make_whole(uint64_t world, const uint8_t *snapshot, size_t size, uint64_t *out_size, size_t out_count);
uint64_t sausage_jolt_read_save(uint64_t world, uint8_t *out, size_t out_len);

// Makes the world what it was when the snapshot was taken, in this world or another. Bodies added since are gone.
// SG_RESTORE_*; anything but OK leaves the world as it was. The refusals counted in the stats are not part of it.
uint32_t sausage_jolt_restore(uint64_t world, const uint8_t *snapshot, size_t size);

void sausage_jolt_stats(uint64_t world, SgWorldStats *out, size_t out_count);

#ifdef __cplusplus
}
#endif
