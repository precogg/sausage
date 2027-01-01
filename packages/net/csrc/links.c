#include "enet_shim.h"

/* More than any game opens on purpose: one that opens a link on every tick is told soon. */
enum { MAX_LINKS = 64 };
static struct { uint32_t id; uint64_t ctx; } g_links[MAX_LINKS];
static uint32_t g_last;

uint32_t sausage_net_link(uint64_t ctx) {
    if (!ctx) return 0;
    for (int i = 0; i < MAX_LINKS; ++i) {
        if (g_links[i].id) continue;
        g_links[i].id = ++g_last;
        g_links[i].ctx = ctx;
        return g_last;
    }
    sausage_net_destroy(ctx);
    return 0;
}

uint64_t sausage_net_of_link(uint32_t link) {
    for (int i = 0; link && i < MAX_LINKS; ++i) if (g_links[i].id == link) return g_links[i].ctx;
    return 0;
}

uint32_t sausage_net_unlink(uint32_t link) {
    for (int i = 0; link && i < MAX_LINKS; ++i) {
        if (g_links[i].id != link) continue;
        sausage_net_destroy(g_links[i].ctx);
        g_links[i].id = 0;
        return 1;
    }
    return 0;
}

uint32_t sausage_net_relink(uint32_t link, uint64_t ctx) {
    for (int i = 0; ctx && link && i < MAX_LINKS; ++i) {
        if (g_links[i].id != link) continue;
        sausage_net_destroy(g_links[i].ctx);
        g_links[i].ctx = ctx;
        return 1;
    }
    sausage_net_destroy(ctx);
    return 0;
}

uint32_t sausage_net_links(uint32_t *out, size_t out_len) {
    uint32_t n = 0;
    for (int i = 0; i < MAX_LINKS; ++i) {
        if (!g_links[i].id) continue;
        if (n < out_len) out[n] = g_links[i].id;
        n += 1;
    }
    return n;
}

void sausage_net_link_info(uint32_t link, SgLinkInfo *out, size_t out_len) {
    if (out_len == 0) return;
    *out = (SgLinkInfo){ 0 };
    uint64_t ctx = sausage_net_of_link(link);
    if (!ctx) return;
    SgNetStats s;
    sausage_net_stats(ctx, &s, 1);
    *out = (SgLinkInfo){ 1, s.port, s.peers, s.max_peers, s.failed_sends };
}

void sausage_net_keep_alive(void) {
    for (int i = 0; i < MAX_LINKS; ++i) if (g_links[i].id) sausage_net_service(g_links[i].ctx);
}
