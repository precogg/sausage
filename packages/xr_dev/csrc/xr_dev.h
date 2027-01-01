/* What a game library calls in the runner for packages/xr. The runner knows it only as a SausageExt. */
#ifndef SAUSAGE_XR_DEV_H
#define SAUSAGE_XR_DEV_H

#include "../../guest/csrc/sausage_api.h"

/* Raise it on any change of SausageXrCalls, or of a struct or a meaning in it. */
#define SAUSAGE_XR_ABI 2u

/* All that crosses is a struct of Blood: platform.Pose and platform.StereoCamera, and State and Panel of src/table.blood. */
typedef struct SausageXrCalls {
    /* As in SausageExt. */
    uint64_t (*view)(uint8_t *out, size_t out_len);
    uint64_t (*problem)(uint8_t *out, size_t out_len);
    void (*run)(uint32_t how);
    uint32_t (*views)(void);
    void (*input)(void *input_frame, size_t count, uint32_t heard);
    size_t (*lines)(void *out, size_t out_len);
    size_t (*panels)(void *out, size_t out_len);
    /* As the functions of their names in packages/xr/src/services.blood. */
    void (*pulse)(uint32_t hand, float strength, float hz, float seconds);
    void (*eyes)(const void *rig, size_t rig_count, void *out, size_t out_count);
    void (*state)(void *out, size_t out_count);
    uint32_t (*set_refresh_rate)(float hz);
    uint32_t (*set_foveation)(uint32_t level);
    void (*set_panels)(const void *panels, size_t panel_count);
} SausageXrCalls;

typedef struct SausageXr {
    SausageExt ext;
    SausageXrCalls calls;
} SausageXr;

#endif
