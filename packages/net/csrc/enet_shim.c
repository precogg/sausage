#include "enet_shim.h"

#if !__has_include(<enet/enet.h>)
#error "native dependencies are not built: run python3 tools/build_deps.py"
#endif
#include <enet/enet.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct SgNet {
    ENetHost *host;
    ENetPacket *held;
    uint32_t next_id; // a peer's id is kept in its `data`; 0 means it never connected
    uint32_t failed_sends;
} SgNet;

static int g_users = 0;

static SgNet *net_of(uint64_t ctx) { return (SgNet *)(uintptr_t)ctx; }
static uint32_t id_of(const ENetPeer *peer) { return (uint32_t)(uintptr_t)peer->data; }

static uint64_t open_net(const ENetAddress *address, uint32_t max_peers, uint32_t channels) {
    if (g_users == 0 && enet_initialize() != 0) return 0;
    g_users += 1;
    SgNet *net = calloc(1, sizeof(SgNet));
    net->host = enet_host_create(address, max_peers, channels, 0, 0);
    net->next_id = 1;
    if (!net->host) {
        sausage_net_destroy((uint64_t)(uintptr_t)net);
        return 0;
    }
    return (uint64_t)(uintptr_t)net;
}

uint64_t sausage_net_host(uint16_t port, uint32_t max_peers, uint32_t channels) {
    ENetAddress address = { .host = ENET_HOST_ANY, .port = port };
    return open_net(&address, max_peers, channels);
}

uint64_t sausage_net_connect(const uint8_t *addr, size_t addr_len, uint16_t port, uint32_t channels) {
    char name[256];
    if (addr_len >= sizeof(name)) return 0;
    memcpy(name, addr, addr_len);
    name[addr_len] = '\0';

    uint64_t ctx = open_net(NULL, 1, channels);
    if (!ctx) return 0;
    ENetAddress address = { .port = port };
    if (enet_address_set_host(&address, name) != 0 || !enet_host_connect(net_of(ctx)->host, &address, channels, 0)) {
        sausage_net_destroy(ctx);
        return 0;
    }
    return ctx;
}

void sausage_net_destroy(uint64_t ctx) {
    SgNet *net = net_of(ctx);
    if (!net) return;
    if (net->held) enet_packet_destroy(net->held);
    if (net->host) {
        for (size_t i = 0; i < net->host->peerCount; ++i) enet_peer_disconnect_now(&net->host->peers[i], 0);
        enet_host_destroy(net->host);
    }
    free(net);
    if (--g_users == 0) enet_deinitialize();
}

void sausage_net_poll(uint64_t ctx, SgNetPoll *out, size_t out_len) {
    if (out_len == 0) return;
    *out = (SgNetPoll){ .kind = SG_NET_NONE };
    SgNet *net = net_of(ctx);
    if (net->held) enet_packet_destroy(net->held);
    net->held = NULL;

    ENetEvent ev;
    if (enet_host_service(net->host, &ev, 0) <= 0) return;
    switch (ev.type) {
        case ENET_EVENT_TYPE_CONNECT:
            ev.peer->data = (void *)(uintptr_t)net->next_id++;
            *out = (SgNetPoll){ .kind = SG_NET_CONNECTED, .peer_id = id_of(ev.peer) };
            break;
        case ENET_EVENT_TYPE_DISCONNECT:
            *out = (SgNetPoll){ .kind = SG_NET_DISCONNECTED, .peer_id = id_of(ev.peer) };
            ev.peer->data = NULL;
            break;
        case ENET_EVENT_TYPE_RECEIVE:
            net->held = ev.packet;
            *out = (SgNetPoll){ SG_NET_PACKET, id_of(ev.peer), ev.channelID, (uint32_t)ev.packet->dataLength };
            break;
        case ENET_EVENT_TYPE_NONE: break;
    }
}

uint64_t sausage_net_take(uint64_t ctx, uint8_t *out, size_t out_len) {
    const ENetPacket *held = net_of(ctx)->held;
    if (!held) return 0;
    size_t n = held->dataLength < out_len ? held->dataLength : out_len;
    if (n) memcpy(out, held->data, n);
    return n;
}

static void send_to(SgNet *net, ENetPeer *peer, uint8_t channel, const uint8_t *data, size_t len, uint32_t flags) {
    ENetPacket *packet = enet_packet_create(data, len, flags);
    if (packet && enet_peer_send(peer, channel, packet) == 0) return;
    net->failed_sends += 1;
    if (packet) enet_packet_destroy(packet); // ENet only owns what it accepted
}

void sausage_net_send(uint64_t ctx, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t reliable) {
    SgNet *net = net_of(ctx);
    uint32_t flags = reliable ? ENET_PACKET_FLAG_RELIABLE : 0;
    bool found = peer_id == 0;
    for (size_t i = 0; i < net->host->peerCount; ++i) {
        ENetPeer *peer = &net->host->peers[i];
        if (peer->state != ENET_PEER_STATE_CONNECTED || (peer_id && id_of(peer) != peer_id)) continue;
        found = true;
        send_to(net, peer, (uint8_t)channel, data, len, flags);
    }
    if (!found) net->failed_sends += 1;
}

void sausage_net_flush(uint64_t ctx) { enet_host_flush(net_of(ctx)->host); }

void sausage_net_stats(uint64_t ctx, SgNetStats *out, size_t out_len) {
    if (out_len == 0) return;
    const SgNet *net = net_of(ctx);
    const ENetHost *h = net->host;
    ENetAddress bound = { 0 };
    enet_socket_get_address(h->socket, &bound);
    *out = (SgNetStats){
        .port = bound.port, .peers = (uint32_t)h->connectedPeers, .max_peers = (uint32_t)h->peerCount,
        .bytes_sent = h->totalSentData, .bytes_received = h->totalReceivedData,
        .packets_sent = h->totalSentPackets, .packets_received = h->totalReceivedPackets,
        .failed_sends = net->failed_sends,
    };
}

uint32_t sausage_net_peers(uint64_t ctx, SgPeerStats *out, size_t out_len) {
    const ENetHost *h = net_of(ctx)->host;
    uint32_t n = 0;
    for (size_t i = 0; i < h->peerCount && n < out_len; ++i) {
        const ENetPeer *p = &h->peers[i];
        if (p->state != ENET_PEER_STATE_CONNECTED) continue;
        out[n++] = (SgPeerStats){
            id_of(p), p->roundTripTime, p->roundTripTimeVariance,
            (float)p->packetLoss / ENET_PEER_PACKET_LOSS_SCALE, p->reliableDataInTransit,
        };
    }
    return n;
}
