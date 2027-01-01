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

// Each returns 0 on failure. Port 0 picks a free one; the stats tell which. A packet has at most 512 KiB, either way: a longer
// one is a failed send. An address and port have one connection with a host: a newer one takes the place of the older, which the
// next polls report as disconnected.
uint64_t sausage_net_host(uint16_t port, uint32_t max_peers, uint32_t channels);
uint64_t sausage_net_connect(const uint8_t *addr, size_t addr_len, uint16_t port, uint32_t channels);
void sausage_net_destroy(uint64_t ctx);

// One event, if there is one. A packet is held until the next poll.
void sausage_net_poll(uint64_t ctx, SgNetPoll *out, size_t out_len);
// Copies the held packet. Returns the bytes written.
uint64_t sausage_net_take(uint64_t ctx, uint8_t *out, size_t out_len);

// Unordered: neither sequenced nor held back, and at most SG_NET_UNORDERED_MAX bytes.
enum { SG_NET_UNRELIABLE, SG_NET_RELIABLE, SG_NET_UNORDERED };
enum { SG_NET_UNORDERED_MAX = 1348 }; // platform.MAX_UNORDERED

// `how` is SG_NET_UNRELIABLE and so on. peer_id 0 sends to everyone.
void sausage_net_send(uint64_t ctx, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t how);
// Ends one connection. The next poll hands out its SG_NET_DISCONNECTED; what it was sent reliably still goes out, for a while.
void sausage_net_drop(uint64_t ctx, uint32_t peer_id);
void sausage_net_flush(uint64_t ctx);
// Sends, receives and answers without handing out an event. When nobody polled for a second, it takes what ENet has into a
// queue of its own, which the next polls hand out in order: what connected and disconnected, and the reliable packets. The
// others are dropped. The queue has 16 MiB for each peer and 64 MiB in all, with 64 bytes for each event. A peer that goes
// beyond is disconnected, and what it said is forgotten; when all together do, it is the one that said the most.
void sausage_net_service(uint64_t ctx);

// Why a peer was cut off: what is said above; packets that ENet kept of it, either as one before them was missing or as nobody
// took them; bytes that it was sent reliably and did not acknowledge, 16 MiB of them; or the work to put in order what it sent
// backwards.
enum { SG_NET_FULL_QUEUE, SG_NET_FULL_PACKETS, SG_NET_FULL_UNSENT, SG_NET_FULL_DISORDER };
// The last peer that went beyond, how many did, what it came to (bytes, packets or steps), and why. All 0 when none did since the last
// call.
typedef struct SgNetFull { uint32_t peer_id, count; uint64_t amount, most; uint32_t why; } SgNetFull;
SgNetFull sausage_net_take_full(uint64_t ctx);
// Events and bytes in the queue.
void sausage_net_waiting(uint64_t ctx, uint64_t *out, size_t out_len);
// Commands and bytes that ENet itself keeps of its peers: what waits for one that is missing before it, pieces of packets, and
// what no poll took yet.
void sausage_net_held(uint64_t ctx, uint64_t *out, size_t out_len);
// For tests, on Linux: the socket fails once for each answer that a port is closed (ECONNREFUSED), as one on Windows always does.
void sausage_net_hear_closed_ports(uint64_t ctx);
// Other limits, for tests.
void sausage_net_hold_limits(uint64_t ctx, uint32_t after_ms, uint64_t peer_bytes, uint64_t all_bytes);
void sausage_net_leave_limit(uint64_t ctx, uint32_t leave_ms);

// Links: endpoints by a number that is never used twice, so one that is gone is told from every other. For the numbers that
// a game keeps in its state (platform.Sockets). Whatever is asked of a number that is not open does nothing and gives 0.
typedef struct SgLinkInfo {
    uint32_t open, port, peers, max_peers, failed_sends;
} SgLinkInfo; // platform.LinkInfo

// Takes an endpoint over. 0 when there is no more room, and the endpoint is closed then.
uint32_t sausage_net_link(uint64_t ctx);
// The endpoint, or 0.
uint64_t sausage_net_of_link(uint32_t link);
uint32_t sausage_net_unlink(uint32_t link);
// Puts another endpoint in the place of the link's, which is closed. When the link is not open, the endpoint is closed. Whether it is there now.
uint32_t sausage_net_relink(uint32_t link, uint64_t ctx);
// Those that are open. Returns how many there are.
uint32_t sausage_net_links(uint32_t *out, size_t out_len);
void sausage_net_link_info(uint32_t link, SgLinkInfo *out, size_t out_len);
// Answers and resends for every link without handing out an event, while nobody polls. What arrives waits.
void sausage_net_keep_alive(void);

void sausage_net_stats(uint64_t ctx, SgNetStats *out, size_t out_len);
// Connected peers. Returns how many were written.
uint32_t sausage_net_peers(uint64_t ctx, SgPeerStats *out, size_t out_len);
