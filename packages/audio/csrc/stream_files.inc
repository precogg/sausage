/* A portable take begins with the ordinary compact save. In order of first
 * occurrence, append one SOG1 tag, byte count and immutable file for each
 * distinct source. Only source keys live in frequent rewind snapshots. */
#define OGG_TAG 0x31474f53u

static size_t read_saved(Saved *s, const uint8_t *bytes, size_t len) {
    size_t header = saved_size(0);
    if (len < header) return 0;
    memcpy(s, bytes, header);
    if (s->magic != SAVED_MAGIC || s->ear_count > SA_LISTENERS || s->voice_count > SA_VOICES) return 0;
    size_t size = saved_size(s->voice_count);
    if (size > len) return 0;
    memcpy(s->voices, bytes + header, size - header);
    return size;
}

static bool first_source(const Saved *s, int i) {
    uint64_t key = s->streams[i].source;
    if (!key) return false;
    for (int j = 0; j < i; ++j) if (s->streams[j].source == key) return false;
    return true;
}

// With no mixer, verify a portable save before re-exporting it verbatim.
// Imported versions remain unpinned until all files, decoders and the rack
// have passed validation. On rollback the usual sweep releases them.
static bool import_sources(Mixer *m, const Saved *s, const uint8_t *bytes, size_t len) {
    if (!len) return true;
    if (m) sweep_streams(m);
    size_t remaining = SOURCE_BUDGET;
    for (int i = 0; i < SA_STREAMS; ++i) {
        if (!first_source(s, i)) continue;
        uint32_t header[2];
        if (len < sizeof header) return false;
        memcpy(header, bytes, sizeof header);
        bytes += sizeof header;
        len -= sizeof header;
        if (header[0] != OGG_TAG || !header[1] || header[1] > len || header[1] > remaining) return false;
        if (m) {
            Source *p = keep_source(m, bytes, header[1], 0);
            if (!p || p->key != s->streams[i].source) return false;
        } else if (sa_source_key(bytes, header[1]) != s->streams[i].source) return false;
        remaining -= header[1];
        len -= header[1];
        bytes += header[1];
    }
    return !len;
}

static uint64_t write_whole(Mixer *m, const uint8_t *bytes, size_t len, uint8_t *out, size_t capacity) {
    Saved saved;
    size_t n = read_saved(&saved, bytes, len);
    if (!n) return 0;
    if (n < len) {
        if (!import_sources(NULL, &saved, bytes + n, len - n)) return 0;
        if (out) {
            if (capacity < len) return 0;
            memmove(out, bytes, len);
        }
        return len;
    }
    Source *files[SA_STREAMS];
    int count = 0;
    for (int i = 0; i < SA_STREAMS; ++i) {
        if (!first_source(&saved, i)) continue;
        Source *p = m->streams.sources;
        while (p && p->key != saved.streams[i].source) p = p->next;
        if (!p) return 0;
        files[count++] = p;
        n += 2 * sizeof(uint32_t) + p->size;
    }
    if (!out) return n;
    if (capacity < n) return 0;
    memcpy(out, bytes, len);
    out += len;
    for (int i = 0; i < count; ++i) {
        Source *p = files[i];
        uint32_t header[] = { OGG_TAG, (uint32_t)p->size };
        memcpy(out, header, sizeof header);
        memcpy(out + sizeof header, p->bytes, p->size);
        out += sizeof header + p->size;
    }
    return n;
}

uint64_t sausage_audio_whole_size(uint64_t h, const uint8_t *bytes, size_t len) {
    return write_whole(mixer_of(h), bytes, len, NULL, 0);
}

uint64_t sausage_audio_whole(uint64_t h, const uint8_t *bytes, size_t len, uint8_t *out, size_t capacity) {
    return out ? write_whole(mixer_of(h), bytes, len, out, capacity) : 0;
}

uint32_t sausage_audio_source_keys(const uint8_t *bytes, size_t len, uint64_t *out, size_t count) {
    Saved saved;
    size_t raw = read_saved(&saved, bytes, len);
    if (!raw || raw != len) return 0; // standalone takes own their sources
    uint32_t n = 0;
    for (int i = 0; i < SA_STREAMS && n < count; ++i)
        if (first_source(&saved, i)) out[n++] = saved.streams[i].source;
    return n;
}

void sausage_audio_retain_sources(uint64_t h, const uint64_t *keys, size_t count) {
    Mixer *m = mixer_of(h);
    for (Source *p = m->streams.sources; p; p = p->next) {
        p->saved = false;
        for (size_t i = 0; i < count; ++i) if (keys[i] == p->key) {
            p->saved = true;
            break;
        }
    }
    sweep_streams(m);
}
