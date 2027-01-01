/* The runner's side: the table around the functions of src/serve.blood, and the word of SAUSAGE_XR. */
#include "xr_dev.h"
#include <stdlib.h>
#include <string.h>

static void frame_(void) {}
static SausageXr g_table = { .ext = { .size = sizeof(SausageXr), .abi = SAUSAGE_XR_ABI, .frame = frame_ } };

/* `calls` are the addresses, in the order of SausageXrCalls. 0 when one is missing. */
uint64_t sausage_xr_dev_serve(const uint64_t *calls, size_t count) {
    _Static_assert(sizeof g_table.calls == 13 * sizeof(uint64_t), "an address for each");
    if (count != 13) return 0;
    for (size_t i = 0; i < count; ++i) if (!calls[i]) return 0;
    memcpy(&g_table.calls, calls, sizeof g_table.calls);
    g_table.ext.view = g_table.calls.view;
    g_table.ext.problem = g_table.calls.problem;
    g_table.ext.run = g_table.calls.run;
    g_table.ext.views = g_table.calls.views;
    g_table.ext.input = g_table.calls.input;
    g_table.ext.lines = g_table.calls.lines;
    g_table.ext.panels = g_table.calls.panels;
    return (uint64_t)(uintptr_t)&g_table;
}

/* Copies what fits. The whole length, 0 for a variable that is not set. */
size_t sausage_xr_dev_word(uint8_t *out, size_t out_len) {
    const char *word = getenv("SAUSAGE_XR");
    if (!word) return 0;
    size_t n = strlen(word);
    memcpy(out, word, n < out_len ? n : out_len);
    return n;
}

/* The box of the simulator that the functions of serve.blood are about. There is one for a program. */
static uint64_t g_box;
uint64_t sausage_xr_dev_box(void) { return g_box; }
void sausage_xr_dev_set_box(uint64_t box) { g_box = box; }
