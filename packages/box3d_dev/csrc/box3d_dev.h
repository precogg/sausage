/* What a game library calls in the runner for packages/box3d_api. The runner knows it only as a SausageExt. */
#ifndef SAUSAGE_BOX3D_DEV_H
#define SAUSAGE_BOX3D_DEV_H

#include "../../guest/csrc/sausage_api.h"

/* Raise it on any change of SausageBox3d, or of a struct or a meaning in it. */
#define SAUSAGE_BOX3D_ABI 1u

typedef struct SausageBox3d {
    SausageExt ext;
    /* The operations of box3d_api.Direct come here (ADR 0114, slice 4). */
} SausageBox3d;

#endif
