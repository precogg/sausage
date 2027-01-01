/* Android throws away what a program writes to stdout and stderr. Here both end in its log, a line each. */
#include "android_host.h"
#include <stdio.h>
#include <string.h>

void sausage_android_lines_end(SausageAndroidLines *l) {
    if (!l->used) return;
    l->text[l->used] = 0;
    l->used = 0;
    l->lines++;
    l->tell(l->text);
}

/* Where to cut a full line, so that no character of UTF-8 is torn. */
static size_t whole(const char *text, size_t n) {
    size_t at = n;
    while (at > 0 && n - at < 4 && ((unsigned char)text[at - 1] & 0xC0) == 0x80) at--;
    if (!at || n - at >= 4) return n;
    unsigned char first = (unsigned char)text[at - 1];
    size_t need = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 1;
    return n - at + 1 < need ? at - 1 : n;
}

void sausage_android_lines_add(SausageAndroidLines *l, const char *text, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') { sausage_android_lines_end(l); continue; }
        if (!text[i]) continue;
        l->text[l->used++] = text[i];
        if (l->used < SAUSAGE_ANDROID_LINE) continue;
        size_t cut = whole(l->text, l->used), left = l->used - cut;
        char rest[4];
        memcpy(rest, l->text + cut, left);
        l->used = cut;
        sausage_android_lines_end(l);
        memcpy(l->text, rest, left);
        l->used = left;
    }
}

/* What the host itself has to say. */
void sausage_android_say(const char *text, size_t len) { fprintf(stderr, "%.*s\n", (int)(len < 1u << 20 ? len : 1u << 20), text); }

/* For tests: the lines that `text` gives, each with a `|` after it. Returns their length. */
static char *told;
static size_t told_room, told_used;
static void tell_test(const char *line) {
    size_t n = strlen(line);
    if (told_used + n + 1 > told_room) return;
    memcpy(told + told_used, line, n);
    told[told_used + n] = '|';
    told_used += n + 1;
}
uint64_t sausage_android_lines_test(const char *text, size_t len, size_t piece, char *out, size_t room) {
    static SausageAndroidLines l;
    memset(&l, 0, sizeof l);
    l.tell = tell_test, told = out, told_room = room, told_used = 0;
    for (size_t at = 0; at < len; at += piece) sausage_android_lines_add(&l, text + at, len - at < piece ? len - at : piece);
    sausage_android_lines_end(&l);
    return told_used;
}
