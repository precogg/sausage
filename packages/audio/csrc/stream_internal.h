/* Private to mixer.c. Stream state publishes a slot to the callback and
 * acknowledges retirement. The game and decoder worker synchronize only
 * with each other on replacement. Neither ever locks the callback for a
 * refill, push, gain change, open or close. */
typedef struct Source {
    struct Source *next;
    uint64_t key;
    size_t size;
    unsigned users;
    bool saved;
    bool whole; // its pages were looked at
    uint8_t bytes[];
} Source;

typedef struct Stream {
    atomic_uint state;
    uint32_t id, channels, rate;
    SaStreamDesc desc;
    SaStreamPlayback play;
    Source *source;
    SaDecoder *decoder;
    uint64_t decoder_bytes;
    bool closing;
    uint64_t deadline;
    uint32_t fade;
    float target_gain;

    atomic_uint head, tail, underruns;
    atomic_ullong consumed;
    atomic_bool eof, broken;
    float data[SA_STREAM_CAPACITY][2];

    // Consumer only.
    uint64_t step, start_at, stop_at;
    uint32_t phase, stop_fade;
    float previous[2], last[2];
    Ramp gain, signal;
    uint32_t wait_until;
    bool pending, scheduled, started, stopping, starved;
} Stream;

typedef struct Streams {
    Stream slots[SA_STREAMS];
    uint32_t last_id;
    Source *sources;
    uint64_t bytes;
    SDL_Mutex *guard;
    SDL_Thread *worker;
    atomic_bool quit;
    // A rewind may immediately reuse all eight rings.
    float tails[SA_STREAMS][2 * CUT];
    uint32_t tail_at[SA_STREAMS], tail_bus[SA_STREAMS];
} Streams;

typedef struct SavedStream {
    uint32_t id, channels, rate;
    SaStreamDesc desc;
    SaStreamPlayback play;
    uint64_t source, consumed, stop_after;
    uint32_t phase, fade, pending_start;
    float previous[2];
    Ramp gain;
} SavedStream;

typedef struct Reopen {
    Source *source;
    SaDecoder *decoder;
} Reopen;
