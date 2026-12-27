/* The game library's side: its own copy of the table's address, and one call through it per function. */
#include "net_dev.h"

static const SausageNet *g;

uint32_t sausage_net_dev_abi(void) { return SAUSAGE_NET_ABI; }

/* 0 when there is no table, or it is not the one this library was compiled for. */
uint32_t sausage_net_dev_bind(uint64_t table) {
    const SausageNet *t = (const SausageNet *)(uintptr_t)table;
    if (!t || t->ext.size != sizeof *t || t->ext.abi != SAUSAGE_NET_ABI) return 0;
    g = t;
    return 1;
}

uint32_t sausage_net_dev_host(uint16_t port, uint32_t max_peers, uint32_t channels) { return g->host(port, max_peers, channels); }
uint32_t sausage_net_dev_connect(const uint8_t *addr, size_t len, uint16_t port, uint32_t channels) { return g->connect(addr, len, port, channels); }
uint32_t sausage_net_dev_full(void) { return g->full(); }
void sausage_net_dev_close(uint32_t link) { g->close(link); }
void sausage_net_dev_info(uint32_t link, SgLinkInfo *out, size_t out_len) { g->info(link, out, out_len); }
uint32_t sausage_net_dev_links(uint32_t *out, size_t out_len) { return g->links(out, out_len); }
void sausage_net_dev_poll(uint32_t link, SgNetPoll *out, size_t out_len) { g->poll(link, out, out_len); }
uint64_t sausage_net_dev_take(uint32_t link, uint8_t *out, size_t out_len) { return g->take(link, out, out_len); }
void sausage_net_dev_send(uint32_t link, uint32_t peer_id, uint32_t channel, const uint8_t *data, size_t len, uint32_t how) { g->send(link, peer_id, channel, data, len, how); }
void sausage_net_dev_drop(uint32_t link, uint32_t peer_id) { g->drop(link, peer_id); }
uint32_t sausage_net_dev_how(void) { return g->how(); }
uint32_t sausage_net_dev_turn(void) { return g->turn(); }
uint32_t sausage_net_dev_first(uint32_t link) { return g->first(link); }
uint32_t sausage_net_dev_told_closed(uint32_t link) { return g->told_closed(link); }
uint32_t sausage_net_dev_seen(uint32_t *out, size_t out_len) { return g->seen(out, out_len); }
