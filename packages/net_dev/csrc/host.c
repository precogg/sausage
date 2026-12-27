/* The runner's side: the links, which outlive every build of the game. */
#include "net_dev.h"
#include <stdio.h>
#include <string.h>

static uint32_t g_full;    /* whether the last link that did not open had no room */
static uint32_t g_unknown; /* a link that is not open, which the game used */
static const char *g_did;

/*
 * Only a live tick touches the network. One that runs again finds everything as the tape has it, and opens and closes nothing.
 * In the first tick of a build on trial links do open, as it could not go on without them; but it takes and sends nothing,
 * and what it closes stays open until it took over.
 *
 * It may close a link and open its port again, as an `on_reload` with a fixed port does. The port is the old build's until the
 * new one took over: until then its link stands on another port, and says the one it will have.
 */
static uint32_t g_how = SAUSAGE_RUN_LIVE;
enum { MOST = 64 };
typedef struct Set { uint32_t n, id[MOST]; } Set;
static Set g_opened;  /* by the build on trial */
static Set g_closing; /* the same */
static struct { uint32_t n; struct { uint32_t link, max_peers, channels; uint16_t port; } at[MOST]; } g_moving; /* the same: links that wait for their port */
static Set g_spoke;   /* in this tick */
static uint32_t g_turn, g_n_seen, g_seen[2 * SG_MOST_SEEN];

static uint32_t in(const Set *s, uint32_t id) {
    for (uint32_t i = 0; i < s->n; ++i) if (s->id[i] == id) return 1;
    return 0;
}
/* Whether it was not there. A set that is full takes no more, which are all links there can be. */
static uint32_t add(Set *s, uint32_t id) {
    if (in(s, id)) return 0;
    if (s->n < MOST) s->id[s->n++] = id;
    return 1;
}
static void close_all(Set *s) {
    for (uint32_t i = 0; i < s->n; ++i) sausage_net_unlink(s->id[i]);
    s->n = 0;
}

/* The port of a link that waits for it, or 0. */
static uint16_t port_to_come(uint32_t link) {
    for (uint32_t i = 0; i < g_moving.n; ++i) if (g_moving.at[i].link == link) return g_moving.at[i].port;
    return 0;
}
/* Whoever took a port in this moment has it: the link is closed then, and the game is told so at its next poll. */
static void move_all(void) {
    for (uint32_t i = 0; i < g_moving.n; ++i) {
        uint32_t link = g_moving.at[i].link;
        if (!sausage_net_of_link(link)) continue;
        if (!sausage_net_relink(link, sausage_net_host(g_moving.at[i].port, g_moving.at[i].max_peers, g_moving.at[i].channels))) sausage_net_unlink(link);
    }
    g_moving.n = 0;
}

static void run_(uint32_t how) {
    if (how == SAUSAGE_RUN_UNDONE) {
        close_all(&g_opened);
        g_closing.n = g_moving.n = 0;
        how = SAUSAGE_RUN_LIVE;
    } else if (how != SAUSAGE_RUN_TAKEOVER) {
        close_all(&g_closing);
        move_all();
        g_opened.n = 0;
    }
    g_how = how;
    g_spoke.n = g_turn = g_n_seen = 0;
}

static void see(uint32_t link, uint32_t what) {
    if (g_n_seen == SG_MOST_SEEN) return;
    g_seen[2 * g_n_seen] = link;
    g_seen[2 * g_n_seen + 1] = what;
    g_n_seen += 1;
}
static uint32_t how_(void) { return g_how; }
static uint32_t turn_(void) { return g_turn++; }
static uint32_t first_(uint32_t link) { return add(&g_spoke, link); }
static uint32_t told_closed_(uint32_t link) {
    for (uint32_t i = 0; i < g_n_seen; ++i) if (g_seen[2 * i] == link && g_seen[2 * i + 1] == SG_SEEN_CLOSED) return 0;
    see(link, SG_SEEN_CLOSED);
    return 1;
}
static uint32_t seen_(uint32_t *out, size_t out_len) {
    size_t n = 2 * g_n_seen < out_len ? 2 * g_n_seen : out_len;
    if (n) memcpy(out, g_seen, n * sizeof *out);
    return g_n_seen;
}

static uint32_t keep(uint64_t ctx) {
    uint32_t link = sausage_net_link(ctx);
    g_full = ctx && !link;
    see(link, g_full ? SG_SEEN_NO_ROOM : SG_SEEN_OPENED);
    if (link && g_how == SAUSAGE_RUN_TAKEOVER) add(&g_opened, link);
    return link;
}

/* Whether the build on trial has closed the link that has this port, and opened none on it since. */
static uint32_t gives_up(uint16_t port) {
    uint32_t found = 0;
    for (uint32_t i = 0; i < g_moving.n; ++i) if (g_moving.at[i].port == port && !in(&g_closing, g_moving.at[i].link)) return 0;
    for (uint32_t i = 0; port && i < g_closing.n; ++i) {
        SgLinkInfo s;
        sausage_net_link_info(g_closing.id[i], &s, 1);
        if (s.open && s.port == port) found = 1;
    }
    return found;
}

static uint32_t host_(uint16_t port, uint32_t max_peers, uint32_t channels) {
    if (g_how == SAUSAGE_RUN_KEPT) return 0;
    uint64_t ctx = sausage_net_host(port, max_peers, channels);
    if (ctx || g_moving.n == MOST || !gives_up(port)) return keep(ctx);
    uint32_t link = keep(sausage_net_host(0, max_peers, channels));
    if (link) {
        g_moving.at[g_moving.n].link = link;
        g_moving.at[g_moving.n].max_peers = max_peers;
        g_moving.at[g_moving.n].channels = channels;
        g_moving.at[g_moving.n++].port = port;
    }
    return link;
}
static uint32_t connect_(const uint8_t *addr, size_t len, uint16_t port, uint32_t channels) {
    return g_how == SAUSAGE_RUN_KEPT ? 0 : keep(sausage_net_connect(addr, len, port, channels));
}
static uint32_t full_(void) { return g_full; }
static void close_(uint32_t link) {
    if (g_how == SAUSAGE_RUN_LIVE) sausage_net_unlink(link);
    else if (g_how == SAUSAGE_RUN_TAKEOVER && sausage_net_of_link(link)) add(&g_closing, link);
}

/* What a build on trial has closed is closed for it. */
static void info_(uint32_t link, SgLinkInfo *out, size_t out_len) {
    if (!out_len) return;
    *out = (SgLinkInfo){ 0 };
    if (in(&g_closing, link)) return;
    sausage_net_link_info(link, out, out_len);
    if (port_to_come(link)) out->port = port_to_come(link);
}
static uint32_t links_(uint32_t *out, size_t out_len) {
    uint32_t all[MOST], n = 0, there = sausage_net_links(all, MOST);
    for (uint32_t i = 0; i < there; ++i) {
        if (in(&g_closing, all[i])) continue;
        if (n < out_len) out[n] = all[i];
        n += 1;
    }
    return n;
}

static uint64_t open_(uint32_t link, const char *did) {
    uint64_t ctx = in(&g_closing, link) ? 0 : sausage_net_of_link(link);
    /* 0 is a game that has none, which it may well poll. */
    if (!ctx && link && !g_unknown) { g_unknown = link; g_did = did; }
    return ctx;
}

static void poll_(uint32_t link, SgNetPoll *out, size_t out_len) {
    if (out_len) *out = (SgNetPoll){ .kind = SG_NET_NONE };
    if (g_how == SAUSAGE_RUN_KEPT) return;
    uint64_t ctx = open_(link, "polled");
    if (ctx && g_how == SAUSAGE_RUN_LIVE) sausage_net_poll(ctx, out, out_len);
}

static uint64_t take_(uint32_t link, uint8_t *out, size_t out_len) {
    uint64_t ctx = sausage_net_of_link(link);
    return ctx ? sausage_net_take(ctx, out, out_len) : 0;
}

static void send_(uint32_t link, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t how) {
    if (g_how == SAUSAGE_RUN_KEPT) return;
    uint64_t ctx = open_(link, "sent on");
    if (!ctx || g_how != SAUSAGE_RUN_LIVE) return;
    sausage_net_send(ctx, peer_id, channel, data, len, how);
    sausage_net_flush(ctx);
}

static void drop_(uint32_t link, uint32_t peer_id) {
    if (g_how == SAUSAGE_RUN_KEPT) return;
    uint64_t ctx = open_(link, "dropped a peer of");
    if (ctx && g_how == SAUSAGE_RUN_LIVE) sausage_net_drop(ctx, peer_id);
}

/* Copies what fits. The whole length. */
static uint64_t give(const char *text, uint8_t *out, size_t out_len) {
    size_t n = strlen(text);
    if (out_len) memcpy(out, text, n < out_len ? n : out_len);
    return n;
}

static uint64_t view_(uint8_t *out, size_t out_len) {
    static char text[24576];
    uint32_t ids[64];
    uint32_t n = sausage_net_links(ids, 64);
    size_t at = (size_t)snprintf(text, sizeof text, "{\"links\":[");
    for (uint32_t i = 0; i < n; ++i) {
        SgLinkInfo s;
        SgNetStats t;
        sausage_net_link_info(ids[i], &s, 1);
        sausage_net_stats(sausage_net_of_link(ids[i]), &t, 1);
        uint64_t waiting[2];
        sausage_net_waiting(sausage_net_of_link(ids[i]), waiting, 2);
        at += (size_t)snprintf(text + at, sizeof text - at,
            "%s{\"link\":%u,\"port\":%u,\"peers\":%u,\"max_peers\":%u,\"packets_sent\":%u,\"packets_received\":%u,\"bytes_sent\":%u,\"bytes_received\":%u,\"failed_sends\":%u,\"waiting\":%llu,\"waiting_bytes\":%llu}",
            i ? "," : "", ids[i], s.port, s.peers, s.max_peers, t.packets_sent, t.packets_received, t.bytes_sent, t.bytes_received, s.failed_sends,
            (unsigned long long)waiting[0], (unsigned long long)waiting[1]);
    }
    snprintf(text + at, sizeof text - at, "]}");
    return give(text, out, out_len);
}

/* The peers that a link lost, as they made it keep too much. */
static uint64_t lost(uint8_t *out, size_t out_len) {
    static char text[1024];
    static SgNetFull full;
    static uint32_t link;
    uint32_t ids[MOST], n = full.count ? 0 : sausage_net_links(ids, MOST);
    for (uint32_t i = 0; i < n && !full.count; ++i) full = sausage_net_take_full(sausage_net_of_link(link = ids[i]));
    if (!full.count) return 0;
    static const struct { const char *message, *what, *mean, *fix; } why[] = {
        [SG_NET_FULL_QUEUE] = { "nobody polled link %u, and %u of its peers said more than is kept meanwhile, so they were disconnected",
            "bytes of reliable packets, with 64 for each", "to poll in every tick, also in menus and pauses", "let the game go on sooner, or let peers say less while it stands still" },
        [SG_NET_FULL_PACKETS] = { "link %u had more packets of a peer than it keeps, as one before them never came or nobody took them, so %u of its peers were disconnected",
            "packets", "to poll in every tick, also in menus and pauses", "nothing, when the peer is no build of this game; else let it send fewer and larger packets" },
        [SG_NET_FULL_UNSENT] = { "link %u was given more for a peer than that peer takes, so %u of its peers were disconnected",
            "bytes that were not acknowledged, with 64 for each packet", "`send_unreliable` for what is old soon", "say less at once, or a part when the last one was answered" },
        [SG_NET_FULL_DISORDER] = { "link %u got too many packets of a peer behind later ones, so %u of its peers were disconnected",
            "steps in a second to put them in order", "a peer that is no build of this game", "nothing, when it is none; else let it send fewer and larger packets" },
    };
    char message[320];
    snprintf(message, sizeof message, why[full.why].message, link, full.count);
    snprintf(text, sizeof text,
        "{\"code\":\"net.queue_full\",\"severity\":\"warning\",\"path\":\"links.%u\",\"field\":\"peer %u\",\"message\":\"%s\","
        "\"expected\":\"at most %llu %s\",\"actual\":\"%llu, the last of them of peer %u\",\"did_you_mean\":\"%s\",\"fix\":\"%s\"}",
        link, full.peer_id, message, (unsigned long long)full.most, why[full.why].what, (unsigned long long)full.amount, full.peer_id, why[full.why].mean, why[full.why].fix);
    if (out_len) full.count = 0;
    return give(text, out, out_len);
}

static uint64_t problem_(uint8_t *out, size_t out_len) {
    static char text[640];
    if (!g_unknown) return lost(out, out_len);
    snprintf(text, sizeof text,
        "{\"code\":\"net.unknown_link\",\"severity\":\"warning\",\"field\":\"link\",\"message\":\"the game %s link %u, which is not open\","
        "\"expected\":\"a link of platform.Sockets.links()\",\"actual\":\"%u\","
        "\"fix\":\"going back in time does not open a link again: where platform.Sockets.info(link).open is 0, host or connect anew\"}",
        g_did, g_unknown, g_unknown);
    if (out_len) g_unknown = 0;
    return give(text, out, out_len);
}

static const SausageNet g_net = {
    .ext = { sizeof(SausageNet), SAUSAGE_NET_ABI, sausage_net_keep_alive, view_, problem_, run_ },
    .host = host_, .connect = connect_, .full = full_, .close = close_, .info = info_,
    .links = links_, .poll = poll_, .take = take_, .send = send_, .drop = drop_,
    .how = how_, .turn = turn_, .first = first_, .told_closed = told_closed_, .seen = seen_,
};

uint64_t sausage_net_dev_table(void) { return (uint64_t)(uintptr_t)&g_net; }

/* What the runner does with the table, and other limits, for the tests of this package. */
void sausage_net_dev_test_run(uint32_t how) { g_net.ext.run(how); }
void sausage_net_dev_test_frame(void) { g_net.ext.frame(); }
uint64_t sausage_net_dev_test_problem(uint8_t *out, size_t out_len) { return g_net.ext.problem(out, out_len); }
void sausage_net_dev_test_limits(uint32_t link, uint32_t after_ms, uint64_t peer_bytes, uint64_t all_bytes) {
    sausage_net_hold_limits(sausage_net_of_link(link), after_ms, peer_bytes, all_bytes);
}
