/* Shared by the rack compiler and the mix callback in mixer.c. */
#define DELAY_FRAMES (2 * SA_RATE + 1)
#define PRE_FRAMES (SA_RATE / 4 + 1)
#define TAIL_FLOOR 1e-7f

typedef struct Storage {
    struct Storage *next; // game thread only
    atomic_uint users;   // one for each queued plan or running effect
} Storage;

typedef struct DelayLine {
    Storage owner;
    float data[DELAY_FRAMES][2], damp[2];
    uint32_t at, valid, remaining;
} DelayLine;

typedef struct Room {
    Storage owner;
    float pre[PRE_FRAMES][2], low[2];
    float comb[2][8][1800], damp[2][8], pass[2][4][640];
    uint32_t pre_at, comb_at[2][8], pass_at[2][4], remaining;
} Room;

typedef struct Band {
    float b0, b1, b2, a1, a2;
} Band;

typedef struct Parameters {
    float alpha[3], cosine[3]; // of each EQ band; its gain moves (Band in BusState)
    uint32_t taps[2], feedback, predelay;
    float tap_level[2][2], feedback_gain, damping, hipass;
    float pre, post, threshold, exponent, attack, release, makeup, ceiling;
} Parameters;

typedef struct Plan {
    struct Plan *next; // game thread only
    atomic_bool retired;
    uint32_t serial;
    bool restore;
    SaRack rack;
    SaMix mix;
    SaAudition controls[SA_BUSES];
    Parameters params[SA_BUSES];
    DelayLine *delay[SA_BUSES];
    Room *room[SA_BUSES];
    uint32_t order[SA_BUSES], count;
    uint32_t inherit[SA_BUSES][2]; // player controls bypassed by a send
    uint32_t inputs, dry, sends[2]; // edges for this solo selection
} Plan;

typedef struct BusState {
    Ramp input, dry, level, player, sends[2];
    Ramp stages[8], delay_dry, tap_level[2][2], room_dry, room_wet, room_size, eq_db[3];
    Band bands[3];
    Lowpass highpass;
    float eq[3][2][2], hf[2];
    double compressor;
    float limiter;
    Parameters params;
    SaEffects effects;
    DelayLine *delay;
    Room *room;
    bool tail;
} BusState;

typedef struct Rack {
    // Game thread. Plans are immutable after publication.
    Plan *latest, *old;
    SaMix target;
    Storage *storage;
    uint32_t retiring[SA_BUSES];

    // Three slots: the game writes back, the callback reads front. Exchange
    // either for the middle slot, whose bit 2 indicates a newer target.
    SaMix updates[3];
    uint32_t version[3], back, front;
    atomic_uint middle;
    atomic_uint applied, worst_us, clips[SA_BUSES], tail[SA_BUSES];
    _Atomic float compressor[SA_BUSES], limiter[SA_BUSES];

    // Audio thread.
    Plan *active;
    SaMix mix;
    BusState state[SA_BUSES];
    Ramp transition;
    float last[2], before[2];
    float player[SA_BUSES][BLOCK];
} Rack;
