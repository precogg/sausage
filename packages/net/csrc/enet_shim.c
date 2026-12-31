#include "enet_shim.h"

#if !__has_include(<enet/enet.h>)
#error "native dependencies are not built: run bun tools/build_deps.ts"
#endif
#include <enet/enet.h>
#if ENET_VERSION < ENET_VERSION_CREATE(1, 3, 18)
#error "this ENet is too old to be safe: run bun tools/build_deps.ts"
#endif
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#ifdef __linux__
#include <netinet/in.h>
#include <sys/socket.h>
#endif

/* A peer that keeps acknowledging the wrong things never times out in ENet. One that was dropped gets this long. */
enum { LEAVE_MS = 5000 };
/* The longest datagram that ENet makes: what goes out may have 1400 bytes, and the seal takes 24 of them (ADR 0095). */
enum { MTU = 1376 };
_Static_assert(MTU == SG_NET_UNORDERED_MAX + sizeof(ENetProtocolHeader) + sizeof(ENetProtocolSendFragment), "the longest unordered packet has to fill a datagram");

/* An endpoint that nobody polls for this long takes what comes out of ENet itself, and keeps no more than this of it. */
enum { HOLD_AFTER_MS = 1000, EVENT_COST = 64, MOST_IN_ONE_GO = 16384 };
#define HOLD_PEER_BYTES (16u << 20)
#define HOLD_ALL_BYTES (64u << 20)

/*
 * What anybody on the network can make this end keep, or do. ENet has a limit for the bytes of a packet and of all that a peer
 * has waiting, and none for how many packets that is: an empty one costs it 200 bytes and counts as nothing.
 */
enum {
    MOST_PACKET = 512 << 10, // as Steam's relay
    MOST_WAITING = 4 << 20,  // bytes of a peer, in pieces of packets and in packets that nobody took yet
    MOST_EARLY = 16384,      // packets of a peer that came before one that they have to wait for
    MOST_READY = 65536,      // packets of a peer that nobody took yet
    SMALLEST_COMMAND = 6,    // bytes of the smallest packet on the wire, so a datagram has no more than that many
    LOOK_AFTER_EARLY = 1024, // packets that may have come until they are counted again
    LOOK_AFTER_READY = 16384,
    MOST_STEPS = 8000000,    // of ENet in a second, to find where packets of a peer belong: some 12 ms
    /* ENet gives a place to everybody who knocks, before it knows that he is where he says, and keeps it for half a minute. */
    SPARE_PLACES = 64,
    /* In one go. ENet stops at a datagram that is empty, so whoever sends some would else end every tick with them. */
    MOST_ROUNDS = 1024,
    MOST_DATAGRAMS = 4096,
};

/* An event that waits for the next poll. */
typedef struct SgWaiting {
    struct SgWaiting *next;
    ENetPacket *packet; // or NULL
    SgNetPoll what;
    uint32_t place; // of its peer in host->peers
} SgWaiting;

/* Beside each of ENet's peers: the connection in it that the game dropped, while ENet still finishes it. */
typedef struct SgLeaving {
    uint32_t owed; // the id whose Disconnected the game has not heard yet, or 0
    bool leaving;
    uint32_t connect_id, since;
    uint64_t waiting; // bytes of the peer that is here now, in the queue
    uint64_t unsent;  // bytes for it that ENet still has, with EVENT_COST for each packet: those it has not acknowledged
    uint32_t early, ready; // packets that may have come since they were counted
    uint32_t n_early;      // as counted last
    uint32_t steps_since;
    uint64_t steps;        // of ENet for this peer, since then
    uint32_t knocked; // which knock got this place
} SgLeaving;

typedef struct SgNet {
    ENetHost *host;
    uint32_t max_peers; // 0 for one that called a host, and takes no calls itself
    uint32_t knocks;
    SgLeaving *leaving; // host->peerCount of them
    uint32_t n_owed, n_leaving;
    ENetPacket *held;
    uint32_t next_id; // a peer's id is kept in its `data`; 0 means it never connected
    uint32_t failed_sends;

    SgWaiting *first, *last;
    uint64_t waiting; // bytes in the queue, with EVENT_COST for each event
    uint32_t n_waiting;
    uint32_t polled; // when
    uint32_t hold_after;
    uint32_t leave_ms;
    uint64_t peer_bytes, all_bytes;
    SgNetFull full;
} SgNet;

static int g_users = 0;
/* Whose ENet is at work. `intercept` is not told. */
static _Thread_local SgNet *g_serving;

static SgNet *net_of(uint64_t ctx) { return (SgNet *)(uintptr_t)ctx; }
static uint32_t id_of(const ENetPeer *peer) { return (uint32_t)(uintptr_t)peer->data; }

static int ENET_CALLBACK look_at(ENetHost *host, ENetEvent *event);

/* A packet in pieces is delivered when each piece came, and nobody checks that they fill it. What is between them must not be
 * what this process had there before, as the game may well send the packet on to others. */
static void *ENET_CALLBACK zeroed(size_t size) { return calloc(1, size); }

/* `max_peers` is 0 for an endpoint that calls. */
static uint64_t open_net(const ENetAddress *address, uint32_t max_peers, uint32_t channels) {
    ENetCallbacks memory = { .malloc = zeroed, .free = free };
    if (g_users == 0 && enet_initialize_with_callbacks(ENET_VERSION, &memory) != 0) return 0;
    SgNet *net = calloc(1, sizeof(SgNet));
    if (!net) {
        if (g_users == 0) enet_deinitialize();
        return 0;
    }
    g_users += 1;
    net->max_peers = max_peers;
    uint32_t places = max_peers ? max_peers + SPARE_PLACES : 1;
    if (places > ENET_PROTOCOL_MAXIMUM_PEER_ID) places = ENET_PROTOCOL_MAXIMUM_PEER_ID;
    net->host = enet_host_create(address, places, channels, 0, 0);
    if (net->host) {
        net->host->maximumPacketSize = MOST_PACKET;
        net->host->maximumWaitingData = MOST_WAITING;
        net->host->intercept = look_at;
        net->host->mtu = MTU;
        for (size_t i = 0; i < net->host->peerCount; ++i) net->host->peers[i].mtu = MTU;
    }
    net->next_id = 1;
    net->polled = enet_time_get();
    net->hold_after = HOLD_AFTER_MS;
    net->leave_ms = LEAVE_MS;
    net->peer_bytes = HOLD_PEER_BYTES;
    net->all_bytes = HOLD_ALL_BYTES;
    if (net->host) net->leaving = calloc(net->host->peerCount, sizeof(SgLeaving));
    if (!net->host || !net->leaving) {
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

    uint64_t ctx = open_net(NULL, 0, channels);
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
    while (net->first) {
        SgWaiting *w = net->first;
        net->first = w->next;
        if (w->packet) enet_packet_destroy(w->packet);
        free(w);
    }
    if (net->host) {
        for (size_t i = 0; i < net->host->peerCount; ++i) enet_peer_disconnect_now(&net->host->peers[i], 0);
        enet_host_destroy(net->host);
    }
    free(net->leaving);
    free(net);
    if (--g_users == 0) enet_deinitialize();
}

static SgLeaving *leaving_of(SgNet *net, const ENetPeer *peer) { return &net->leaving[peer - net->host->peers]; }

static void left(SgNet *net, SgLeaving *l) {
    if (l->leaving) net->n_leaving -= 1;
    l->leaving = false;
}

/* Ends those that ENet has not finished in time, so that none keeps its place by what it does or does not answer. */
static void expire(SgNet *net) {
    if (!net->n_leaving) return;
    uint32_t now = enet_time_get();
    for (size_t i = 0; i < net->host->peerCount; ++i) {
        SgLeaving *l = &net->leaving[i];
        ENetPeer *peer = &net->host->peers[i];
        if (!l->leaving || peer->connectID != l->connect_id || now - l->since < net->leave_ms) continue;
        enet_peer_disconnect_now(peer, 0); // no event comes of it
        left(net, l);
    }
}

static bool same_address(const ENetAddress *a, const ENetAddress *b) { return a->host == b->host && a->port == b->port; }

/* Whether there is a place for whoever knocks. When all are taken by knocks that nobody finished, the oldest of these makes room,
 * and then one that the game dropped and ENet has not finished. */
static bool may_knock(SgNet *net) {
    ENetHost *h = net->host;
    ENetPeer *free_one = NULL, *oldest = NULL, *going = NULL;
    uint32_t here = 0;
    for (size_t i = 0; i < h->peerCount; ++i) {
        ENetPeer *p = &h->peers[i];
        SgLeaving *l = &net->leaving[i];
        if (p->state == ENET_PEER_STATE_DISCONNECTED) {
            if (!free_one) free_one = p;
        } else if (p->state == ENET_PEER_STATE_ACKNOWLEDGING_CONNECT) {
            if (!oldest || (int32_t)(l->knocked - leaving_of(net, oldest)->knocked) < 0) oldest = p;
        } else if (l->leaving) {
            if (!going || (int32_t)(l->since - leaving_of(net, going)->since) < 0) going = p;
        } else here += !same_address(&p->address, &h->receivedAddress); // the place of its own it gets, see take_over
    }
    if (here >= net->max_peers) return false;
    if (!free_one && oldest) enet_peer_reset(free_one = oldest);
    if (!free_one && going) {
        enet_peer_disconnect_now(free_one = going, 0);
        left(net, leaving_of(net, going));
    }
    // ENet takes the first that is free.
    if (free_one) leaving_of(net, free_one)->knocked = ++net->knocks;
    return free_one;
}

/* How many there are, but no more than one above `most`. */
static uint32_t count_upto(ENetList *list, uint32_t n, uint32_t most) {
    for (ENetListIterator at = enet_list_begin(list); n <= most && at != enet_list_end(list); at = enet_list_next(at)) n += 1;
    return n;
}

static void cut_off(SgNet *net, uint32_t place, uint32_t why, uint64_t amount, uint64_t most);
static uint32_t word(const uint8_t *at) { return (uint32_t)at[0] << 8 | at[1]; }

/* How many packets of this datagram belong before one that waits already. ENet looks for the place of each from the end of those
 * that wait, one by one, so a peer that sends them backwards could keep it busy with very little. It reads them again itself, and
 * checks them; here it is only about how far to go. */
static uint32_t behind(const ENetHost *host, const ENetPeer *peer) {
    const uint8_t *at = host->receivedData, *end = at + host->receivedDataLength;
    uint32_t n = 0;
    for (at += at[0] & 0x80 ? 4 : 2; end - at >= (ptrdiff_t)sizeof(ENetProtocolCommandHeader);) {
        uint8_t kind = at[0] & ENET_PROTOCOL_COMMAND_MASK;
        size_t size = kind < ENET_PROTOCOL_COMMAND_COUNT ? enet_protocol_command_size(kind) : 0;
        if (!size || (size_t)(end - at) < size) break;
        uint32_t reliable = word(at + 2), unreliable = 0, bytes = 0;
        bool waits = true, in_unreliable = false;
        switch (kind) {
            case ENET_PROTOCOL_COMMAND_SEND_RELIABLE: bytes = word(at + 4); break;
            case ENET_PROTOCOL_COMMAND_SEND_FRAGMENT: reliable = word(at + 4), bytes = word(at + 6); break;
            case ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE:
            case ENET_PROTOCOL_COMMAND_SEND_UNRELIABLE_FRAGMENT: unreliable = word(at + 4), bytes = word(at + 6), in_unreliable = true; break;
            case ENET_PROTOCOL_COMMAND_SEND_UNSEQUENCED: bytes = word(at + 6), waits = false; break;
            default: waits = false;
        }
        if (waits) {
            if (at[1] >= peer->channelCount) break;
            ENetChannel *channel = &peer->channels[at[1]];
            ENetList *list = in_unreliable ? &channel->incomingUnreliableCommands : &channel->incomingReliableCommands;
            if (!enet_list_empty(list)) {
                const ENetIncomingCommand *last = (const ENetIncomingCommand *)enet_list_previous(enet_list_end(list));
                // From where the channel is, as the numbers go round.
                uint16_t mine = (uint16_t)(reliable - channel->incomingReliableSequenceNumber), theirs = (uint16_t)(last->reliableSequenceNumber - channel->incomingReliableSequenceNumber);
                n += mine < theirs || (mine == theirs && unreliable < last->unreliableSequenceNumber);
            }
        }
        if ((size_t)(end - at) < size + bytes) break;
        at += size + bytes;
    }
    return n;
}

/* Every datagram, before ENet reads it: 1 when it is not to. */
static int ENET_CALLBACK look_at(ENetHost *host, ENetEvent *event) {
    (void)event;
    SgNet *net = g_serving;
    if (host->receivedDataLength < 2) return 1;
    uint32_t place = (host->receivedData[0] << 8 | host->receivedData[1]) & ENET_PROTOCOL_MAXIMUM_PEER_ID;
    if (place == ENET_PROTOCOL_MAXIMUM_PEER_ID) return may_knock(net) ? 0 : 1;
    if (place >= host->peerCount) return 1;
    ENetPeer *peer = &host->peers[place];
    // One that names another's place is for ENet to turn away.
    if (!same_address(&peer->address, &host->receivedAddress)) return 0;
    SgLeaving *l = &net->leaving[place];
    uint32_t most = (uint32_t)host->receivedDataLength / SMALLEST_COMMAND;
    l->early += most;
    l->ready += most;
    if (l->early >= LOOK_AFTER_EARLY) {
        l->early = l->n_early = 0;
        for (size_t k = 0; k < peer->channelCount; ++k) {
            l->n_early = count_upto(&peer->channels[k].incomingReliableCommands, l->n_early, MOST_EARLY);
            l->n_early = count_upto(&peer->channels[k].incomingUnreliableCommands, l->n_early, MOST_EARLY);
        }
        if (l->n_early > MOST_EARLY) return cut_off(net, place, SG_NET_FULL_PACKETS, l->n_early, MOST_EARLY), 1;
    }
    if (l->ready >= LOOK_AFTER_READY) {
        l->ready = 0;
        uint32_t n = count_upto(&peer->dispatchedCommands, 0, MOST_READY);
        if (n > MOST_READY) return cut_off(net, place, SG_NET_FULL_PACKETS, n, MOST_READY), 1;
    }
    if (host->serviceTime - l->steps_since >= 1000) {
        l->steps_since = host->serviceTime;
        l->steps = 0;
    }
    l->steps += (uint64_t)behind(host, peer) * (l->n_early + l->early);
    if (l->steps > MOST_STEPS) return cut_off(net, place, SG_NET_FULL_DISORDER, l->steps, MOST_STEPS), 1;
    return 0;
}

static bool readable(const SgNet *net) {
    enet_uint32 what = ENET_SOCKET_WAIT_RECEIVE;
    return enet_socket_wait(net->host->socket, &what, 0) == 0 && (what & ENET_SOCKET_WAIT_RECEIVE);
}

/* ENet's own round ends at an empty datagram, after 256, and at one that could not be sent. None of these says that the others
 * have nothing. Whether there is an event; never when `ev` is NULL. */
static bool serve(SgNet *net, ENetEvent *ev) {
    g_serving = net;
    uint32_t before = net->host->totalReceivedPackets;
    for (int i = 0; i < MOST_ROUNDS && net->host->totalReceivedPackets - before < MOST_DATAGRAMS; ++i) {
        int got = enet_host_service(net->host, ev, 0);
        if (got > 0) return true;
        if (got == 0 && !readable(net)) break;
    }
    return false;
}

static uint32_t peers_of(const SgNet *net) {
    // Not ENet's own count, which has those that were dropped and are not finished.
    uint32_t n = 0;
    for (size_t i = 0; i < net->host->peerCount; ++i) n += net->host->peers[i].state == ENET_PEER_STATE_CONNECTED;
    return n;
}

static void let_go(SgNet *net, uint32_t place);
static bool enqueue(SgNet *net, SgWaiting w);
static bool forget(SgNet *net, uint32_t peer_id);

/* An address and port have one connection, and the newer one is right: a program that starts again can get the port it had. Two
 * players never share one, also behind the same router. The older one gets no goodbye, which would reach the newer. */
static void take_over(SgNet *net, const ENetPeer *newer) {
    for (size_t i = 0; i < net->host->peerCount; ++i) {
        ENetPeer *older = &net->host->peers[i];
        if (older == newer || older->state != ENET_PEER_STATE_CONNECTED || !same_address(&older->address, &newer->address)) continue;
        uint32_t id = id_of(older);
        bool unknown = !id || forget(net, id);
        older->data = NULL;
        net->leaving[i].waiting = 0;
        enet_peer_reset(older);
        if (!unknown) enqueue(net, (SgWaiting){ .what = { .kind = SG_NET_DISCONNECTED, .peer_id = id }, .place = (uint32_t)i });
    }
}

/* The next event of ENet that the game has to hear, and its packet. False when there is none. */
static bool next_event(SgNet *net, SgWaiting *out) {
    ENetEvent ev;
    for (;;) {
        if (!serve(net, &ev) || ev.type == ENET_EVENT_TYPE_NONE) return false;
        if (ev.type == ENET_EVENT_TYPE_CONNECT) take_over(net, ev.peer);
        // The end of one that the game dropped is no news to it, and neither is what it had said before that.
        if (ev.type == ENET_EVENT_TYPE_DISCONNECT && leaving_of(net, ev.peer)->leaving) left(net, leaving_of(net, ev.peer));
        else if (ev.type == ENET_EVENT_TYPE_RECEIVE && !id_of(ev.peer)) enet_packet_destroy(ev.packet);
        else if (ev.type == ENET_EVENT_TYPE_CONNECT && net->max_peers && peers_of(net) > net->max_peers) {
            // Two knocked while there was one place left, and both finished.
            ev.peer->data = NULL;
            let_go(net, (uint32_t)(ev.peer - net->host->peers));
            enet_peer_disconnect(ev.peer, 0);
        } else break;
    }
    *out = (SgWaiting){ .place = (uint32_t)(ev.peer - net->host->peers) };
    switch (ev.type) {
        case ENET_EVENT_TYPE_CONNECT:
            left(net, leaving_of(net, ev.peer));
            leaving_of(net, ev.peer)->waiting = 0;
            ev.peer->data = (void *)(uintptr_t)net->next_id++;
            out->what = (SgNetPoll){ .kind = SG_NET_CONNECTED, .peer_id = id_of(ev.peer) };
            break;
        case ENET_EVENT_TYPE_DISCONNECT:
            out->what = (SgNetPoll){ .kind = SG_NET_DISCONNECTED, .peer_id = id_of(ev.peer) };
            ev.peer->data = NULL;
            break;
        case ENET_EVENT_TYPE_RECEIVE:
            out->packet = ev.packet;
            out->what = (SgNetPoll){ SG_NET_PACKET, id_of(ev.peer), ev.channelID, (uint32_t)ev.packet->dataLength };
            break;
        case ENET_EVENT_TYPE_NONE: break;
    }
    return true;
}

static uint64_t cost_of(const SgWaiting *w) { return EVENT_COST + (w->packet ? w->packet->dataLength : 0); }

/* What an event that leaves the queue had there. Its peer may be gone, and another in its place. */
static void uncount(SgNet *net, const SgWaiting *w) {
    net->waiting -= cost_of(w);
    net->n_waiting -= 1;
    if (id_of(&net->host->peers[w->place]) == w->what.peer_id) net->leaving[w->place].waiting -= cost_of(w);
}

static bool enqueue(SgNet *net, SgWaiting w) {
    SgWaiting *kept = malloc(sizeof *kept);
    if (!kept) return false;
    w.next = NULL;
    *kept = w;
    if (net->last) net->last->next = kept;
    else net->first = kept;
    net->last = kept;
    net->waiting += cost_of(&w);
    net->n_waiting += 1;
    if (id_of(&net->host->peers[w.place]) == w.what.peer_id) net->leaving[w.place].waiting += cost_of(&w);
    return true;
}

/* Takes what a peer said out of the queue. Whether its Connected is still there, so that the game never knew it. */
static bool forget(SgNet *net, uint32_t peer_id) {
    bool unknown = false;
    SgWaiting **at = &net->first;
    net->last = NULL;
    while (*at) {
        SgWaiting *w = *at;
        if (w->what.peer_id != peer_id) {
            net->last = w;
            at = &w->next;
            continue;
        }
        unknown |= w->what.kind == SG_NET_CONNECTED;
        uncount(net, w);
        *at = w->next;
        if (w->packet) enet_packet_destroy(w->packet);
        free(w);
    }
    return unknown;
}

/* Ends the connection that ENet has in this place, whose end is then no news. */
static void let_go(SgNet *net, uint32_t place) {
    ENetPeer *peer = &net->host->peers[place];
    left(net, &net->leaving[place]);
    net->leaving[place].leaving = true;
    net->leaving[place].connect_id = peer->connectID;
    net->leaving[place].since = enet_time_get();
    net->leaving[place].waiting = 0;
    net->n_leaving += 1;
    peer->data = NULL;
}

/* A peer that makes this end keep too much loses its connection. The game hears of that. */
static void cut_off(SgNet *net, uint32_t place, uint32_t why, uint64_t amount, uint64_t most) {
    ENetPeer *peer = &net->host->peers[place];
    uint32_t id = id_of(peer);
    net->full = (SgNetFull){ id, net->full.count + 1, amount, most, why };
    // ENet may not have told of it yet.
    bool unknown = !id || forget(net, id);
    let_go(net, place);
    enet_peer_disconnect(peer, 0);
    if (!unknown) enqueue(net, (SgWaiting){ .what = { .kind = SG_NET_DISCONNECTED, .peer_id = id }, .place = place });
}

/* Ends the peer with the most in the queue, when all together have too much: whoever speaks next may have said next to nothing. False
 * when that is the one in `place`, with what it says now. */
static bool cut_off_largest(SgNet *net, uint32_t place, uint64_t of_peer, uint64_t of_all) {
    uint32_t largest = place;
    uint64_t most = of_peer;
    for (uint32_t i = 0; i < net->host->peerCount; ++i)
        if (i != place && net->leaving[i].waiting > most) most = net->leaving[largest = i].waiting;
    if (largest == place) return false;
    cut_off(net, largest, SG_NET_FULL_QUEUE, of_all, net->all_bytes);
    return true;
}

/* Takes what ENet has into the queue: of packets only the reliable ones, as the others are old by the time anybody asks. */
static void hold(SgNet *net) {
    SgWaiting w;
    for (int i = 0; i < MOST_IN_ONE_GO && next_event(net, &w); ++i) {
        if (w.packet && !(w.packet->flags & ENET_PACKET_FLAG_RELIABLE)) {
            enet_packet_destroy(w.packet);
            continue;
        }
        uint64_t of_peer = net->leaving[w.place].waiting + cost_of(&w), of_all = net->waiting + cost_of(&w);
        // There is never more than one end for each beginning, so an end always has room.
        while (w.what.kind != SG_NET_DISCONNECTED && of_peer <= net->peer_bytes && of_all > net->all_bytes && cut_off_largest(net, w.place, of_peer, of_all))
            of_all = net->waiting + cost_of(&w);
        bool fits = w.what.kind == SG_NET_DISCONNECTED || (of_peer <= net->peer_bytes && of_all <= net->all_bytes);
        if (fits && enqueue(net, w)) continue;
        if (w.packet) enet_packet_destroy(w.packet);
        if (w.what.kind == SG_NET_DISCONNECTED) continue;
        bool new_here = w.what.kind == SG_NET_CONNECTED;
        if (of_peer > net->peer_bytes) cut_off(net, w.place, SG_NET_FULL_QUEUE, of_peer, net->peer_bytes);
        else cut_off(net, w.place, SG_NET_FULL_QUEUE, of_all, net->all_bytes);
        // Nobody knew it, so its end is no news either.
        if (new_here) forget(net, w.what.peer_id);
    }
}

void sausage_net_poll(uint64_t ctx, SgNetPoll *out, size_t out_len) {
    if (out_len == 0) return;
    *out = (SgNetPoll){ .kind = SG_NET_NONE };
    SgNet *net = net_of(ctx);
    if (net->held) enet_packet_destroy(net->held);
    net->held = NULL;
    net->polled = enet_time_get();

    expire(net);
    // Before anything new: the place of one that left may have a new peer already.
    for (size_t i = 0; net->n_owed && i < net->host->peerCount; ++i) {
        if (!net->leaving[i].owed) continue;
        *out = (SgNetPoll){ .kind = SG_NET_DISCONNECTED, .peer_id = net->leaving[i].owed };
        net->leaving[i].owed = 0;
        net->n_owed -= 1;
        return;
    }

    // Then what came while nobody polled.
    if (net->first) {
        SgWaiting *w = net->first;
        net->first = w->next;
        if (!net->first) net->last = NULL;
        uncount(net, w);
        net->held = w->packet;
        *out = w->what;
        free(w);
        return;
    }
    SgWaiting now;
    if (!next_event(net, &now)) return;
    net->held = now.packet;
    *out = now.what;
}

uint64_t sausage_net_take(uint64_t ctx, uint8_t *out, size_t out_len) {
    const ENetPacket *held = net_of(ctx)->held;
    if (!held) return 0;
    size_t n = held->dataLength < out_len ? held->dataLength : out_len;
    if (n) memcpy(out, held->data, n);
    return n;
}

static void ENET_CALLBACK done(ENetPacket *packet) { ((SgLeaving *)packet->userData)->unsent -= EVENT_COST + packet->dataLength; }

static void send_to(SgNet *net, ENetPeer *peer, uint8_t channel, const uint8_t *data, size_t len, uint32_t flags) {
    ENetPacket *packet = enet_packet_create(data, len, flags);
    if (!packet || enet_peer_send(peer, channel, packet) != 0) {
        net->failed_sends += 1;
        if (packet) enet_packet_destroy(packet); // ENet only owns what it accepted
        return;
    }
    SgLeaving *l = leaving_of(net, peer);
    packet->userData = l;
    packet->freeCallback = done;
    l->unsent += EVENT_COST + len;
    // One that acknowledges little by little never times out, and all that is said to it reliably would stay here.
    if (l->unsent > net->peer_bytes) cut_off(net, (uint32_t)(peer - net->host->peers), SG_NET_FULL_UNSENT, l->unsent, net->peer_bytes);
}

/* More than this ENet would send reliably, in pieces. A peer can ask for smaller datagrams when it connects. */
static size_t unordered_max(const ENetPeer *peer) {
    size_t fits = peer->mtu - sizeof(ENetProtocolHeader) - sizeof(ENetProtocolSendFragment);
    return fits < SG_NET_UNORDERED_MAX ? fits : SG_NET_UNORDERED_MAX;
}

void sausage_net_send(uint64_t ctx, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t how) {
    SgNet *net = net_of(ctx);
    uint32_t flags = how == SG_NET_RELIABLE ? ENET_PACKET_FLAG_RELIABLE : how == SG_NET_UNORDERED ? ENET_PACKET_FLAG_UNSEQUENCED : 0;
    bool found = peer_id == 0;
    for (size_t i = 0; i < net->host->peerCount; ++i) {
        ENetPeer *peer = &net->host->peers[i];
        if (peer->state != ENET_PEER_STATE_CONNECTED || (peer_id && id_of(peer) != peer_id)) continue;
        found = true;
        if (how == SG_NET_UNORDERED && len > unordered_max(peer)) {
            net->failed_sends += 1;
            continue;
        }
        send_to(net, peer, (uint8_t)channel, data, len, flags);
    }
    if (!found) net->failed_sends += 1;
}

void sausage_net_drop(uint64_t ctx, uint32_t peer_id) {
    SgNet *net = net_of(ctx);
    for (size_t i = 0; peer_id && i < net->host->peerCount; ++i) {
        ENetPeer *peer = &net->host->peers[i];
        if (peer->state != ENET_PEER_STATE_CONNECTED || id_of(peer) != peer_id) continue;
        // Its place can only have a peer that the game knows once an earlier one's Disconnected was handed out.
        forget(net, peer_id);
        let_go(net, (uint32_t)i);
        net->leaving[i].owed = peer_id;
        net->n_owed += 1;
        enet_peer_disconnect_later(peer, 0);
        enet_host_flush(net->host);
        return;
    }
}

void sausage_net_flush(uint64_t ctx) { enet_host_flush(net_of(ctx)->host); }

void sausage_net_service(uint64_t ctx) {
    SgNet *net = net_of(ctx);
    expire(net);
    if (enet_time_get() - net->polled >= net->hold_after) hold(net);
    // Without a place for an event, ENet leaves each where the next poll finds it.
    else serve(net, NULL);
}

void sausage_net_hear_closed_ports(uint64_t ctx) {
#ifdef __linux__
    int on = 1;
    setsockopt(net_of(ctx)->host->socket, IPPROTO_IP, IP_RECVERR, &on, sizeof on);
#else
    (void)ctx;
#endif
}

void sausage_net_hold_limits(uint64_t ctx, uint32_t after_ms, uint64_t peer_bytes, uint64_t all_bytes) {
    SgNet *net = net_of(ctx);
    net->hold_after = after_ms;
    net->peer_bytes = peer_bytes;
    net->all_bytes = all_bytes;
}

void sausage_net_leave_limit(uint64_t ctx, uint32_t leave_ms) {
    net_of(ctx)->leave_ms = leave_ms;
}

SgNetFull sausage_net_take_full(uint64_t ctx) {
    SgNetFull full = net_of(ctx)->full;
    net_of(ctx)->full = (SgNetFull){ 0 };
    return full;
}

void sausage_net_waiting(uint64_t ctx, uint64_t *out, size_t out_len) {
    if (out_len < 2) return;
    out[0] = net_of(ctx)->n_waiting;
    out[1] = net_of(ctx)->waiting;
}

static void count_list(ENetList *list, uint64_t *out) {
    for (ENetListIterator at = enet_list_begin(list); at != enet_list_end(list); at = enet_list_next(at)) {
        const ENetIncomingCommand *c = (const ENetIncomingCommand *)at;
        out[0] += 1;
        out[1] += c->packet ? c->packet->dataLength : 0;
    }
}

void sausage_net_held(uint64_t ctx, uint64_t *out, size_t out_len) {
    if (out_len < 2) return;
    out[0] = out[1] = 0;
    ENetHost *h = net_of(ctx)->host;
    for (size_t i = 0; i < h->peerCount; ++i) {
        ENetPeer *p = &h->peers[i];
        count_list(&p->dispatchedCommands, out);
        for (size_t k = 0; k < p->channelCount; ++k) {
            count_list(&p->channels[k].incomingReliableCommands, out);
            count_list(&p->channels[k].incomingUnreliableCommands, out);
        }
    }
}

void sausage_net_stats(uint64_t ctx, SgNetStats *out, size_t out_len) {
    if (out_len == 0) return;
    const SgNet *net = net_of(ctx);
    const ENetHost *h = net->host;
    ENetAddress bound = { 0 };
    enet_socket_get_address(h->socket, &bound);
    *out = (SgNetStats){
        .port = bound.port, .peers = peers_of(net), .max_peers = net->max_peers ? net->max_peers : 1,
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
