/* What a game library calls in the runner for packages/net. The runner knows it only as a SausageExt. */
#ifndef SAUSAGE_NET_DEV_H
#define SAUSAGE_NET_DEV_H

#include "../../guest/csrc/sausage_api.h"
#include "../../net/csrc/enet_shim.h"

/* Raise it on any change of SausageNet, or of a struct or a meaning in it. */
#define SAUSAGE_NET_ABI 3u

typedef struct SausageNet {
    SausageExt ext;
    /* As the functions of their names in enet_shim.h, over links. 0 for a link that did not open; `link` is told apart
     * from a socket that did not by `full`. */
    uint32_t (*host)(uint16_t port, uint32_t max_peers, uint32_t channels);
    uint32_t (*connect)(const uint8_t *addr, size_t addr_len, uint16_t port, uint32_t channels);
    uint32_t (*full)(void);
    void (*close)(uint32_t link);
    void (*info)(uint32_t link, SgLinkInfo *out, size_t out_len);
    uint32_t (*links)(uint32_t *out, size_t out_len);
    void (*poll)(uint32_t link, SgNetPoll *out, size_t out_len);
    uint64_t (*take)(uint32_t link, uint8_t *out, size_t out_len);
    void (*send)(uint32_t link, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t how);
    void (*drop)(uint32_t link, uint32_t peer_id);

    /* How the game runs now: a SAUSAGE_RUN_*. */
    uint32_t (*how)(void);
    /* How many links were asked for in this tick before now, and one more from now on. For a tick that runs again. */
    uint32_t (*turn)(void);
    /* Whether `link` had something to say in this tick, true once. */
    uint32_t (*first)(uint32_t link);
    /* The game was told in this tick that `link` is closed. True when that is news. */
    uint32_t (*told_closed)(uint32_t link);
    /* What this tick has to be given when it runs again: SgSeen after SgSeen. Returns how many there are. */
    uint32_t (*seen)(uint32_t *out, size_t out_len);
} SausageNet;

/* One of `seen`, as two words: the link that a call opened, or 0 and whether there was no room; or a link that was closed. */
enum { SG_SEEN_OPENED, SG_SEEN_NO_ROOM, SG_SEEN_CLOSED };
enum { SG_MOST_SEEN = 64 };

#endif
