/* The runner's side: the world, which outlives every build of the game. Who has the world gives the functions that reach it. */
#include "box3d_dev.h"
#include <stdlib.h>
#include <string.h>

static uint8_t *g_answer;
static size_t g_answer_len, g_answer_room;

static void frame_(void) {}
static uint64_t view_(uint8_t *out, size_t out_len);
static uint64_t problem_(uint8_t *out, size_t out_len);
static uint64_t answer_(uint8_t *out, size_t out_len) {
    size_t n = g_answer_len;
    if (n && out_len >= n) {
        memcpy(out, g_answer, n);
        g_answer_len = 0;
    }
    return n;
}

/* `run` is NULL: all that the game changes here goes back with the runner's checkpoints, so a tick that runs again changes it again. */
static SausageBox3d g_table = {
    .ext = {.size = sizeof(SausageBox3d), .abi = SAUSAGE_BOX3D_ABI, .frame = frame_, .view = view_, .problem = problem_},
    .answer = answer_,
};

static uint64_t view_(uint8_t *out, size_t out_len) { return g_table.world ? g_table.calls.view(g_table.world, out, out_len) : 0; }
static uint64_t problem_(uint8_t *out, size_t out_len) { return g_table.world ? g_table.calls.problem(g_table.world, out, out_len) : 0; }

uint64_t sausage_box3d_dev_table(void) { return (uint64_t)(uintptr_t)&g_table; }

/* The table is of `world` from now on. 0, and all stays as it was, when a function is missing. */
uint64_t sausage_box3d_dev_serve(uint64_t world, const SausageBox3dCalls *calls) {
    _Static_assert(sizeof *calls == 12 * sizeof(uint64_t), "box3d_dev.Calls has an address for each");
    uint64_t at[12];
    memcpy(at, calls, sizeof at);
    for (size_t i = 0; i < 12; ++i) if (!at[i]) return 0;
    if (!world) return 0;
    g_table.calls = *calls;
    g_table.world = world;
    g_answer_len = 0;
    return sausage_box3d_dev_table();
}

/* `world` is about to close. A game that still calls is told that there is none. */
void sausage_box3d_dev_leave(uint64_t world) {
    if (g_table.world != world) return;
    g_table.world = 0;
    free(g_answer);
    g_answer = NULL;
    g_answer_len = g_answer_room = 0;
}

/* What `answer` gives next. */
void sausage_box3d_dev_keep(const uint8_t *data, size_t len) {
    g_answer_len = 0;
    if (len > g_answer_room) {
        uint8_t *more = realloc(g_answer, len);
        if (!more) return;
        g_answer = more;
        g_answer_room = len;
    }
    if (len) memcpy(g_answer, data, len);
    g_answer_len = len;
}

/* The sizes of the structs, for the tests of this package. */
void sausage_box3d_dev_layout(uint32_t *out, size_t out_len) {
    const uint32_t sizes[] = {sizeof(SgBox3dPose), sizeof(SgBox3dHit), sizeof(SgBox3dPlane), sizeof(SgBox3dMover), sizeof(SgBox3dWind), sizeof(SgBox3dWater), sizeof(SgBox3dView), sizeof(SausageBox3dCalls)};
    for (size_t i = 0; i < out_len && i < sizeof sizes / sizeof *sizes; ++i) out[i] = sizes[i];
}

/* The table as a runner of another version would give it. */
uint64_t sausage_box3d_dev_test_table(uint32_t abi, uint32_t more) {
    static SausageBox3d other;
    other = g_table;
    other.ext.abi = abi;
    other.ext.size += more;
    return (uint64_t)(uintptr_t)&other;
}

/* What the runner does with the table. */
uint64_t sausage_box3d_dev_test_view(uint8_t *out, size_t out_len) { return g_table.ext.view(out, out_len); }
uint64_t sausage_box3d_dev_test_problem(uint8_t *out, size_t out_len) { return g_table.ext.problem(out, out_len); }
