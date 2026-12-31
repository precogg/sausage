/* What a game library calls in the runner for packages/box3d_api. The runner knows it only as a SausageExt. */
#ifndef SAUSAGE_BOX3D_DEV_H
#define SAUSAGE_BOX3D_DEV_H

#include "../../guest/csrc/sausage_api.h"

/* Raise it on any change of SausageBox3d, or of a struct, a meaning or the JSON of `ask` in it. */
#define SAUSAGE_BOX3D_ABI 2u

/* The structs of raw.blood. */
typedef struct SgV3 { float x, y, z; } SgV3;
typedef struct SgBox3dPose { SgV3 pos; float rot[4]; SgV3 velocity; } SgBox3dPose;
typedef struct SgBox3dHit { uint64_t a, b; SgV3 pos, normal; float speed; uint32_t pad; } SgBox3dHit;
typedef struct SgBox3dPlane { uint64_t shape; SgV3 normal, point; float offset; uint32_t pad; } SgBox3dPlane;
typedef struct SgBox3dMover { uint64_t mask; SgV3 pos, lower, upper; float radius; } SgBox3dMover;
typedef struct SgBox3dWind { SgV3 velocity; float drag, lift; } SgBox3dWind;
typedef struct SgBox3dWater { SgV3 pos, normal, velocity; float density, linear_drag, angular_drag; } SgBox3dWater;
typedef struct SgBox3dView { uint64_t steps; int32_t bodies, awake, shapes, joints, contacts; uint32_t pad; } SgBox3dView;

/* Those that return a status give 1, or 0 for a refusal, whose core.Diagnostic `answer` has as JSON. */
typedef struct SausageBox3dCalls {
    /* A box3d_dev.Ask as JSON: what is rare or has an enum with data in it. What it returned is in `answer`. */
    uint32_t (*ask)(uint64_t world, const uint8_t *json, size_t len);
    uint32_t (*pose)(uint64_t world, uint64_t body, SgBox3dPose *out);
    uint32_t (*impulse)(uint64_t world, uint64_t body, const SgV3 *impulse);
    /* How many there are, however few fit. */
    uint64_t (*hits)(uint64_t world, SgBox3dHit *out, size_t out_len);
    uint32_t (*cast_mover)(uint64_t world, const SgBox3dMover *mover, const SgV3 *delta, float *fraction, size_t one);
    /* As `hits`. SG_BOX3D_REFUSED is a refusal. */
    uint64_t (*mover_planes)(uint64_t world, const SgBox3dMover *mover, SgBox3dPlane *out, size_t out_len);
    uint32_t (*wind)(uint64_t world, uint64_t shape, const SgBox3dWind *wind, uint32_t wake);
    uint32_t (*buoyancy)(uint64_t world, uint64_t shape, const SgBox3dWater *water, uint32_t wake);
    uint32_t (*step)(uint64_t world, float dt, int32_t sub_steps);
    void (*inspect)(uint64_t world, SgBox3dView *out);
    /* For SausageExt: the same two-step reads. */
    uint64_t (*view)(uint64_t world, uint8_t *out, size_t out_len);
    uint64_t (*problem)(uint64_t world, uint8_t *out, size_t out_len);
} SausageBox3dCalls;
#define SG_BOX3D_REFUSED UINT64_MAX

typedef struct SausageBox3d {
    SausageExt ext;
    /* The one world of the runner, 0 while there is none. */
    uint64_t world;
    SausageBox3dCalls calls;
    /* What the last `ask` or refusal left, whole or not at all. The whole length; it is forgotten once copied. */
    uint64_t (*answer)(uint8_t *out, size_t out_len);
} SausageBox3d;

#endif
