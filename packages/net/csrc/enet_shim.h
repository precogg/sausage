#pragma once
#include <stddef.h>
#include <stdint.h>

// The structs match their namesakes in packages/net/src/ffi.blood field for field.

enum { SG_NET_NONE, SG_NET_CONNECTED, SG_NET_DISCONNECTED, SG_NET_PACKET };

typedef struct SgNetPoll {
    uint32_t kind; // SG_NET_*
    uint32_t peer_id;
    uint32_t channel;
    uint32_t length; // of the packet, for sausage_net_take
} SgNetPoll;

typedef struct SgPeerStats {
    uint32_t peer_id;
    uint32_t rtt_ms, rtt_variance_ms;
    float loss; // 0..1, of reliable packets
    uint32_t bytes_in_flight;
} SgPeerStats;

typedef struct SgNetStats {
    uint32_t port;
    uint32_t peers, max_peers;
    uint32_t bytes_sent, bytes_received;
    uint32_t packets_sent, packets_received;
    uint32_t failed_sends;
} SgNetStats;

// Each returns 0 on failure. Port 0 picks a free one; the stats tell which.
uint64_t sausage_net_host(uint16_t port, uint32_t max_peers, uint32_t channels);
uint64_t sausage_net_connect(const uint8_t *addr, size_t addr_len, uint16_t port, uint32_t channels);
void sausage_net_destroy(uint64_t ctx);

// One event, if there is one. A packet is held until the next poll.
void sausage_net_poll(uint64_t ctx, SgNetPoll *out, size_t out_len);
// Copies the held packet. Returns the bytes written.
uint64_t sausage_net_take(uint64_t ctx, uint8_t *out, size_t out_len);

// peer_id 0 sends to everyone.
void sausage_net_send(uint64_t ctx, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t reliable);
void sausage_net_flush(uint64_t ctx);

void sausage_net_stats(uint64_t ctx, SgNetStats *out, size_t out_len);
// Connected peers. Returns how many were written.
uint32_t sausage_net_peers(uint64_t ctx, SgPeerStats *out, size_t out_len);
