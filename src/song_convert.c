/*
 * Custom songs: a music file of the player's becomes a song folder the game plays
 * (docs/research/custom-songs.md, "custom songs").
 *
 * A disc song is music/<id>/{tune.mpf, main.mus, loading0.mus, overlay0.mus}: an EA PathFinder
 * map (v4, little-endian), the song cut into segments, each its own EA SCHl stream (EA-XA ADPCM,
 * split channels, 2408-sample blocks), and two banks of short clips (loading screens, fight
 * start). A custom song is built on the plainest disc song, minitrack2 (read from the player's
 * own dump at start-up; no game data is in this source): its map is kept node for node and only
 * its sample table (each segment's place in main.mus and length) is rewritten; its 48-segment
 * full play (intro, body, outro, ending) is filled with the player's song cut into 48 pieces in
 * order, so the song plays through once in the menus and its body loops in fights; the template's
 * other segments get pieces too. The clip banks are the template's own for now.
 */
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "song_convert.h"

#if !defined(_WIN32)
#include <pthread.h>
#include <strings.h>
#define _stricmp strcasecmp
#endif

#ifdef __SWITCH__
#include <switch.h>
#else
#include <time.h>
#endif

/* ---- lightweight multi-core parallel helper ------------------------------------------------- */

typedef void (*SongWorkFn)(void *ctx, int worker_id, int nworkers);

typedef struct {
    SongWorkFn fn;
    void *ctx;
    int worker_id;
    int nworkers;
    int *gate;
} SongWorkerArg;

#if defined(__SWITCH__)
static void song_worker_trampoline(void *p)
{
    SongWorkerArg *a = (SongWorkerArg *)p;
    while (__atomic_load_n(a->gate, __ATOMIC_ACQUIRE) == 0)
        svcSleepThread(10000);
    a->fn(a->ctx, a->worker_id, __atomic_load_n(&a->nworkers, __ATOMIC_RELAXED));
}

static int song_worker_count(void)
{
    u64 mask = 0;
    if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)))
        return 1;
    int n = 0;
    for (int c = 0; c < 4; c++)
        if (mask & (1ULL << c)) n++;
    return n > 0 ? n : 1;
}

static void song_parallel_run(int max_workers, SongWorkFn fn, void *ctx)
{
    if (max_workers <= 1) { fn(ctx, 0, 1); return; }
    u64 mask = 0;
    if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0))) {
        fn(ctx, 0, 1);
        return;
    }
    int cur = (int)svcGetCurrentProcessorNumber();
    int cores[3];
    int nspawn = 0;
    int want = max_workers - 1;
    if (want > 3) want = 3;
    for (int c = 0; c < 4 && nspawn < want; c++) {
        if (c == cur) continue;
        if (mask & (1ULL << c)) cores[nspawn++] = c;
    }
    if (nspawn == 0) { fn(ctx, 0, 1); return; }
    Thread th[3];
    SongWorkerArg args[3];
    int gate = 0;
    int started = 0;
    for (int i = 0; i < nspawn; i++) {
        args[started].fn = fn;
        args[started].ctx = ctx;
        args[started].worker_id = started + 1;
        args[started].nworkers = 1;
        args[started].gate = &gate;
        if (R_SUCCEEDED(threadCreate(&th[started], song_worker_trampoline, &args[started], NULL, 0x20000, 0x2C, cores[i]))) {
            if (R_SUCCEEDED(threadStart(&th[started])))
                started++;
            else
                threadClose(&th[started]);
        }
    }
    int total_workers = started + 1;
    for (int i = 0; i < started; i++)
        __atomic_store_n(&args[i].nworkers, total_workers, __ATOMIC_RELAXED);
    __atomic_store_n(&gate, 1, __ATOMIC_RELEASE);
    fn(ctx, 0, total_workers);
    for (int i = 0; i < started; i++) {
        threadWaitForExit(&th[i]);
        threadClose(&th[i]);
    }
}
#elif !defined(_WIN32)
static void *song_worker_trampoline(void *p)
{
    SongWorkerArg *a = (SongWorkerArg *)p;
    while (__atomic_load_n(a->gate, __ATOMIC_ACQUIRE) == 0)
        sched_yield();
    a->fn(a->ctx, a->worker_id, __atomic_load_n(&a->nworkers, __ATOMIC_RELAXED));
    return NULL;
}

static int song_worker_count(void) { return 4; }

static void song_parallel_run(int max_workers, SongWorkFn fn, void *ctx)
{
    if (max_workers <= 1) { fn(ctx, 0, 1); return; }
    int want = max_workers - 1;
    if (want > 3) want = 3;
    pthread_t th[3];
    SongWorkerArg args[3];
    int gate = 0;
    int started = 0;
    for (int i = 0; i < want; i++) {
        args[started].fn = fn;
        args[started].ctx = ctx;
        args[started].worker_id = started + 1;
        args[started].nworkers = 1;
        args[started].gate = &gate;
        if (pthread_create(&th[started], NULL, song_worker_trampoline, &args[started]) == 0)
            started++;
    }
    int total_workers = started + 1;
    for (int i = 0; i < started; i++)
        __atomic_store_n(&args[i].nworkers, total_workers, __ATOMIC_RELAXED);
    __atomic_store_n(&gate, 1, __ATOMIC_RELEASE);
    fn(ctx, 0, total_workers);
    for (int i = 0; i < started; i++)
        pthread_join(th[i], NULL);
}
#else
static int song_worker_count(void) { return 1; }
static void song_parallel_run(int max_workers, SongWorkFn fn, void *ctx)
{
    (void)max_workers;
    fn(ctx, 0, 1);
}
#endif

static uint64_t song_now_ns(void)
{
#ifdef __SWITCH__
    return armTicksToNs(armGetSystemTick());
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#endif
}

typedef struct {
    double read_ms;
    double decode_ms;
    double resample_ms;
    unsigned src_rate;
    unsigned src_ch;
    size_t in_bytes;
    size_t out_frames;
} SongDecodeProf;

typedef struct {
    double filter_ms;
    double eaxa_ms;
    double silence_ms;
    double pieces_txt_ms;
    uint32_t lanes;
    uint32_t pieces;
} SongPiecesProf;

#include "../thirdparty/audio-decoders/dr_mp3.h"
#include "../thirdparty/audio-decoders/dr_flac.h"
#include "../thirdparty/audio-decoders/dr_wav.h"
/* stb_vorbis has no header: the declarations used here. */
typedef struct stb_vorbis stb_vorbis;
typedef struct { char *vendor; int comment_list_length; char **comment_list; } stb_vorbis_comment;
extern int stb_vorbis_decode_memory(const unsigned char *mem, int len, int *channels, int *sample_rate, short **output);
extern stb_vorbis *stb_vorbis_open_memory(const unsigned char *data, int len, int *error, const void *alloc);
extern stb_vorbis_comment stb_vorbis_get_comment(stb_vorbis *f);
extern void stb_vorbis_close(stb_vorbis *f);

#define RATE          44100u
#define BLOCK         2408u           /* samples per SCDl block, as the game's own streams */
#define MAX_FILE      (512u << 20)
#define MAX_SECONDS   (20u * 60u)
#define MIN_SECONDS   5u
/* Streams start on 0x80 (the sample table counts in 0x80s). */
#define STREAM_ALIGN  0x80u

static int fail(char *err, size_t errn, const char *msg)
{
    if (err && errn) snprintf(err, errn, "%s", msg);
    return 0;
}

/* ---- files, with UTF-8 paths ---------------------------------------------------------------- */

static FILE *open_utf8(const char *path, const char *mode)
{
#if defined(_WIN32)
    WCHAR wpath[1024], wmode[8];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 1024)) return NULL;
    if (!MultiByteToWideChar(CP_UTF8, 0, mode, -1, wmode, 8)) return NULL;
    return _wfopen(wpath, wmode);
#else
    return fopen(path, mode);
#endif
}

static int read_all(const char *path, uint8_t **data, size_t *n, size_t max)
{
    FILE *f = open_utf8(path, "rb");
    *data = NULL;
    *n = 0;
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return 0; }
    long len = ftell(f);
    if (len <= 0 || (size_t)len > max || fseek(f, 0, SEEK_SET)) { fclose(f); return 0; }
    *data = (uint8_t *)malloc((size_t)len);
    if (*data && fread(*data, 1, (size_t)len, f) == (size_t)len) *n = (size_t)len;
    fclose(f);
    if (!*n) { free(*data); *data = NULL; return 0; }
    return 1;
}

static int write_all(const char *path, const void *data, size_t n)
{
    char part[1100];
    snprintf(part, sizeof part, "%s.part", path);
    FILE *f = open_utf8(part, "wb");
#ifdef __SWITCH__
    if (f) setvbuf(f, NULL, _IONBF, 0);
#endif
    int ok = f && fwrite(data, 1, n, f) == n;
    if (f && fclose(f)) ok = 0;
    if (!ok) { remove(part); return 0; }
#if defined(_WIN32)
    WCHAR wfrom[1100], wto[1100];
    MultiByteToWideChar(CP_UTF8, 0, part, -1, wfrom, 1100);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, wto, 1100);
    if (!MoveFileExW(wfrom, wto, MOVEFILE_REPLACE_EXISTING)) { DeleteFileW(wfrom); return 0; }
#else
    if (rename(part, path)) { remove(part); return 0; }
#endif
    return 1;
}

static uint32_t rd16le(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t rd32le(const uint8_t *p) { return rd16le(p) | rd16le(p + 2) << 16; }
static uint32_t rd32be(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static void wr32le(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* ---- text the game can draw ------------------------------------------------------------------- */

/* One code point -> ASCII: accented Latin letters lose the accent, typographic punctuation becomes
 * its plain form, anything else '?'. */
static char ascii_of(uint32_t c)
{
    static const char *const latin1 =
        "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPsaaaaaaaceeeeiiiidnooooo/ouuuuypy";   /* U+00C0 .. U+00FF */
    if (c >= 0x20 && c < 0x7F) return (char)c;
    if (c >= 0xC0 && c <= 0xFF) return latin1[c - 0xC0];
    if (c == 0x2018 || c == 0x2019 || c == 0x00B4 || c == 0x2032) return '\'';
    if (c == 0x201C || c == 0x201D) return '"';
    if (c == 0x2013 || c == 0x2014) return '-';
    if (c == 0x2026) return '.';
    if (c == 0xA0 || c == 0x09) return ' ';
    return '?';
}

static void put_cp(char *out, size_t size, size_t *n, uint32_t c)
{
    if (c < 0x20 && c != 0x09) return;
    if (*n + 1 < size) out[(*n)++] = ascii_of(c);
}

static void finish(char *out, size_t n)
{
    out[n] = 0;
    while (n && out[n - 1] == ' ') out[--n] = 0;
    size_t s = 0;
    while (out[s] == ' ') s++;
    if (s) memmove(out, out + s, strlen(out + s) + 1);
}

static void text_utf8(const uint8_t *p, size_t len, char *out, size_t size)
{
    size_t n = 0;
    for (size_t i = 0; i < len && p[i];) {
        uint32_t c = p[i];
        int extra = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (extra) {
            c &= 0x3F >> extra;
            for (int k = 1; k <= extra && i + k < len; k++) c = c << 6 | (p[i + k] & 0x3F);
        }
        i += (size_t)extra + 1;
        put_cp(out, size, &n, c);
    }
    finish(out, n);
}

static void text_latin1(const uint8_t *p, size_t len, char *out, size_t size)
{
    size_t n = 0;
    for (size_t i = 0; i < len && p[i]; i++) put_cp(out, size, &n, p[i]);
    finish(out, n);
}

static void text_utf16(const uint8_t *p, size_t len, int big, char *out, size_t size)
{
    size_t n = 0, i = 0;
    if (len >= 2 && ((p[0] == 0xFF && p[1] == 0xFE) || (p[0] == 0xFE && p[1] == 0xFF))) { big = p[0] == 0xFE; i = 2; }
    for (; i + 1 < len; i += 2) {
        uint32_t c = big ? (uint32_t)p[i] << 8 | p[i + 1] : (uint32_t)p[i + 1] << 8 | p[i];
        if (!c) break;
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < len) { i += 2; c = '?'; }
        put_cp(out, size, &n, c);
    }
    finish(out, n);
}

/* ---- tags ------------------------------------------------------------------------------------- */

static void id3_text(const uint8_t *p, size_t len, char *out, size_t size)
{
    if (!len) return;
    switch (p[0]) {
    case 0: text_latin1(p + 1, len - 1, out, size); break;
    case 1: text_utf16(p + 1, len - 1, 0, out, size); break;
    case 2: text_utf16(p + 1, len - 1, 1, out, size); break;
    default: text_utf8(p + 1, len - 1, out, size); break;
    }
}

static void read_id3(const uint8_t *d, size_t n, SongTags *t)
{
    if (n >= 10 && !memcmp(d, "ID3", 3) && d[3] >= 2 && d[3] <= 4) {
        int v = d[3];
        size_t size = ((size_t)(d[6] & 0x7F) << 21) | ((size_t)(d[7] & 0x7F) << 14) | ((size_t)(d[8] & 0x7F) << 7) | (d[9] & 0x7F);
        size_t p = 10, end = 10 + size < n ? 10 + size : n;
        if (v >= 3 && (d[5] & 0x40) && p + 4 <= end)                  /* extended header */
            p += v == 4 ? (((size_t)(d[p] & 0x7F) << 21) | ((size_t)(d[p + 1] & 0x7F) << 14) | ((size_t)(d[p + 2] & 0x7F) << 7) | (d[p + 3] & 0x7F))
                        : 4 + rd32be(d + p);
        while (p + (v == 2 ? 6 : 10) <= end) {
            char id[5] = {0};
            size_t fs, hdr = v == 2 ? 6 : 10;
            if (v == 2) { memcpy(id, d + p, 3); fs = (size_t)d[p + 3] << 16 | (size_t)d[p + 4] << 8 | d[p + 5]; }
            else {
                memcpy(id, d + p, 4);
                fs = v == 4 ? (((size_t)(d[p + 4] & 0x7F) << 21) | ((size_t)(d[p + 5] & 0x7F) << 14) | ((size_t)(d[p + 6] & 0x7F) << 7) | (d[p + 7] & 0x7F))
                            : rd32be(d + p + 4);
            }
            if (!id[0] || fs == 0 || p + hdr + fs > end) break;
            const uint8_t *body = d + p + hdr;
            if ((!strcmp(id, "TIT2") || !strcmp(id, "TT2")) && !t->title[0]) id3_text(body, fs, t->title, sizeof t->title);
            if ((!strcmp(id, "TPE1") || !strcmp(id, "TP1")) && !t->artist[0]) id3_text(body, fs, t->artist, sizeof t->artist);
            if ((!strcmp(id, "TALB") || !strcmp(id, "TAL")) && !t->album[0]) id3_text(body, fs, t->album, sizeof t->album);
            p += hdr + fs;
        }
    }
    if (n >= 128 && !memcmp(d + n - 128, "TAG", 3)) {
        const uint8_t *v1 = d + n - 128;
        if (!t->title[0]) text_latin1(v1 + 3, 30, t->title, sizeof t->title);
        if (!t->artist[0]) text_latin1(v1 + 33, 30, t->artist, sizeof t->artist);
        if (!t->album[0]) text_latin1(v1 + 63, 30, t->album, sizeof t->album);
    }
}

static void vorbis_comment(const char *c, size_t len, SongTags *t)
{
    struct { const char *key; char *out; } k[] = { { "TITLE=", t->title }, { "ARTIST=", t->artist }, { "ALBUM=", t->album } };
    for (int i = 0; i < 3; i++) {
        size_t kl = strlen(k[i].key);
        if (len > kl && !k[i].out[0]) {
            int match = 1;
            for (size_t j = 0; j < kl; j++) if (toupper((unsigned char)c[j]) != k[i].key[j]) match = 0;
            if (match) text_utf8((const uint8_t *)c + kl, len - kl, k[i].out, 48);
        }
    }
}

static void flac_meta(void *user, drflac_metadata *m)
{
    if (m->type != DRFLAC_METADATA_BLOCK_TYPE_VORBIS_COMMENT) return;
    drflac_vorbis_comment_iterator it;
    drflac_uint32 len;
    const char *c;
    drflac_init_vorbis_comment_iterator(&it, m->data.vorbis_comment.commentCount, m->data.vorbis_comment.pComments);
    while ((c = drflac_next_vorbis_comment(&it, &len)) != NULL) vorbis_comment(c, len, (SongTags *)user);
}

static void read_wav_info(const uint8_t *d, size_t n, SongTags *t)
{
    if (n < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) return;
    for (size_t p = 12; p + 8 <= n;) {
        uint32_t sz = rd32le(d + p + 4);
        if (!memcmp(d + p, "LIST", 4) && p + 12 <= n && !memcmp(d + p + 8, "INFO", 4)) {
            size_t end = p + 8 + sz < n ? p + 8 + sz : n;
            for (size_t q = p + 12; q + 8 <= end;) {
                uint32_t s2 = rd32le(d + q + 4);
                if (q + 8 + s2 > end) break;
                if (!memcmp(d + q, "INAM", 4) && !t->title[0]) text_utf8(d + q + 8, s2, t->title, sizeof t->title);
                if (!memcmp(d + q, "IART", 4) && !t->artist[0]) text_utf8(d + q + 8, s2, t->artist, sizeof t->artist);
                if (!memcmp(d + q, "IPRD", 4) && !t->album[0]) text_utf8(d + q + 8, s2, t->album, sizeof t->album);
                q += 8 + s2 + (s2 & 1);
            }
        }
        p += 8 + (size_t)sz + (sz & 1);
    }
}

static const char *extension(const char *path)
{
    const char *dot = strrchr(path, '.'), *sep1 = strrchr(path, '/'), *sep2 = strrchr(path, '\\');
    const char *sep = sep1 > sep2 ? sep1 : sep2;
    return dot && (!sep || dot > sep) ? dot + 1 : "";
}

static int ext_is(const char *path, const char *ext)
{
    const char *e = extension(path);
    for (; *e && *ext; e++, ext++) if (tolower((unsigned char)*e) != *ext) return 0;
    return !*e && !*ext;
}

int song_is_music_file(const char *path)
{
    return ext_is(path, "mp3") || ext_is(path, "flac") || ext_is(path, "ogg") || ext_is(path, "wav");
}

/* "Artist - Title" from the file name, the album from the folder. */
static void from_name(const char *path, SongTags *t)
{
    const char *sep1 = strrchr(path, '/'), *sep2 = strrchr(path, '\\');
    const char *base = sep1 > sep2 ? sep1 : sep2;
    char stem[256], folder[256] = "";
    base = base ? base + 1 : path;
    snprintf(stem, sizeof stem, "%s", base);
    char *dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    if (base > path) {
        size_t len = (size_t)(base - path - 1);
        const char *start = path + len;
        while (start > path && start[-1] != '/' && start[-1] != '\\') start--;
        snprintf(folder, sizeof folder, "%.*s", (int)(path + len - start), start);
    }
    char *dash = strstr(stem, " - ");
    if (!dash) {
        /* "My_Song" or "My-Song-Name": words, not punctuation */
        int spaces = strchr(stem, ' ') != NULL;
        for (char *p = stem; *p; p++)
            if (*p == '_' || (!spaces && *p == '-')) *p = ' ';
    }
    if (dash && !t->artist[0]) {
        *dash = 0;
        text_utf8((const uint8_t *)stem, strlen(stem), t->artist, sizeof t->artist);
        if (!t->title[0]) text_utf8((const uint8_t *)dash + 3, strlen(dash + 3), t->title, sizeof t->title);
    }
    if (!t->title[0]) text_utf8((const uint8_t *)stem, strlen(stem), t->title, sizeof t->title);
    if (!t->artist[0]) snprintf(t->artist, sizeof t->artist, "Unknown Artist");
    if (!t->album[0]) {
        if (folder[0] && strcmp(folder, "songs")) text_utf8((const uint8_t *)folder, strlen(folder), t->album, sizeof t->album);
        else snprintf(t->album, sizeof t->album, "Custom Songs");
    }
}

/* The first 4 MB of the file, and its last 128 bytes after them when the file is longer (tags
 * sit at the start: ID3v2, FLAC metadata, Ogg comments; ID3v1 at the end), so a long list of
 * songs reads quickly. */
static int read_head_tail(const char *path, uint8_t **data, size_t *n)
{
    FILE *f = open_utf8(path, "rb");
    *data = NULL;
    *n = 0;
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END)) { fclose(f); return 0; }
    long len = ftell(f);
    size_t head = len > (4L << 20) ? (4u << 20) : (size_t)(len > 0 ? len : 0);
    size_t tail = (size_t)len > head ? 128 : 0;
    *data = (uint8_t *)malloc(head + tail + 1);
    if (!*data || fseek(f, 0, SEEK_SET) || fread(*data, 1, head, f) != head ||
        (tail && (fseek(f, len - 128, SEEK_SET) || fread(*data + head, 1, tail, f) != tail))) {
        fclose(f);
        free(*data);
        *data = NULL;
        return 0;
    }
    fclose(f);
    *n = head + tail;
    return head > 0;
}

int song_read_tags(const char *path, SongTags *out)
{
    uint8_t *d;
    size_t n;
    memset(out, 0, sizeof *out);
    if (!read_head_tail(path, &d, &n)) return 0;
    if (ext_is(path, "mp3")) read_id3(d, n, out);
    else if (ext_is(path, "flac")) {
        drflac *f = drflac_open_memory_with_metadata(d, n, flac_meta, out, NULL);
        if (f) drflac_close(f);
    } else if (ext_is(path, "ogg")) {
        int e;
        stb_vorbis *v = stb_vorbis_open_memory(d, (int)n, &e, NULL);
        if (v) {
            stb_vorbis_comment c = stb_vorbis_get_comment(v);
            for (int i = 0; i < c.comment_list_length; i++) vorbis_comment(c.comment_list[i], strlen(c.comment_list[i]), out);
            stb_vorbis_close(v);
        }
    } else if (ext_is(path, "wav")) read_wav_info(d, n, out);
    free(d);
    from_name(path, out);
    return 1;
}

/* ---- decoding --------------------------------------------------------------------------------- */

typedef struct {
    const int16_t *pcm;
    int16_t *st;
    size_t out_frames;
    uint64_t count;
    unsigned ch;
    unsigned rate;
} ResampleCtx;

static void resample_worker(void *p, int wid, int nworkers)
{
    ResampleCtx *r = (ResampleCtx *)p;
    size_t chunk = (r->out_frames + (size_t)nworkers - 1) / (size_t)nworkers;
    size_t start = (size_t)wid * chunk;
    size_t end = start + chunk;
    if (end > r->out_frames) end = r->out_frames;
    const double step = (double)r->rate / (double)RATE;
    const uint64_t count = r->count;
    const int16_t *pcm = r->pcm;
    int16_t *st = r->st;
    if (r->ch == 2) {
        for (size_t i = start; i < end; i++) {
            double pos = (double)i * step;
            size_t a = (size_t)pos;
            double f = pos - (double)a;
            double f1 = 1.0 - f;
            size_t b = a + 1 < count ? a + 1 : a;
            double v0 = pcm[a * 2 + 0] * f1 + pcm[b * 2 + 0] * f;
            double v1 = pcm[a * 2 + 1] * f1 + pcm[b * 2 + 1] * f;
            st[i * 2 + 0] = (int16_t)(v0 < -32768 ? -32768 : v0 > 32767 ? 32767 : v0);
            st[i * 2 + 1] = (int16_t)(v1 < -32768 ? -32768 : v1 > 32767 ? 32767 : v1);
        }
    } else if (r->ch == 1) {
        for (size_t i = start; i < end; i++) {
            double pos = (double)i * step;
            size_t a = (size_t)pos;
            double f = pos - (double)a;
            size_t b = a + 1 < count ? a + 1 : a;
            double v = pcm[a] * (1.0 - f) + pcm[b] * f;
            int16_t s = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
            st[i * 2 + 0] = s;
            st[i * 2 + 1] = s;
        }
    } else {
        const unsigned ch = r->ch;
        for (size_t i = start; i < end; i++) {
            double pos = (double)i * step;
            size_t a = (size_t)pos;
            double f = pos - (double)a;
            double f1 = 1.0 - f;
            size_t b = a + 1 < count ? a + 1 : a;
            double v0 = pcm[a * ch + 0] * f1 + pcm[b * ch + 0] * f;
            double v1 = pcm[a * ch + 1] * f1 + pcm[b * ch + 1] * f;
            st[i * 2 + 0] = (int16_t)(v0 < -32768 ? -32768 : v0 > 32767 ? 32767 : v0);
            st[i * 2 + 1] = (int16_t)(v1 < -32768 ? -32768 : v1 > 32767 ? 32767 : v1);
        }
    }
}

/* Decoded, stereo, 44.1 kHz: frames * 2 int16. */
static int16_t *decode_file(const char *path, size_t *frames, SongDecodeProf *prof, char *err, size_t errn)
{
    uint8_t *d;
    size_t n;
    int16_t *pcm = NULL;
    unsigned ch = 0, rate = 0;
    uint64_t count = 0;
    uint64_t t0, t1;
    *frames = 0;
    if (prof) memset(prof, 0, sizeof *prof);
    t0 = song_now_ns();
    if (!read_all(path, &d, &n, MAX_FILE)) { fail(err, errn, "cannot read the file"); return NULL; }
    t1 = song_now_ns();
    if (prof) { prof->read_ms = (double)(t1 - t0) / 1e6; prof->in_bytes = n; }
    t0 = t1;
    if (ext_is(path, "mp3")) {
        drmp3_config cfg;
        drmp3_uint64 c = 0;
        pcm = drmp3_open_memory_and_read_pcm_frames_s16(d, n, &cfg, &c, NULL);
        ch = cfg.channels; rate = cfg.sampleRate; count = c;
    } else if (ext_is(path, "flac")) {
        drflac_uint64 c = 0;
        pcm = drflac_open_memory_and_read_pcm_frames_s16(d, n, &ch, &rate, &c, NULL);
        count = c;
    } else if (ext_is(path, "wav")) {
        drwav_uint64 c = 0;
        pcm = drwav_open_memory_and_read_pcm_frames_s16(d, n, &ch, &rate, &c, NULL);
        count = c;
    } else if (ext_is(path, "ogg")) {
        int c2 = 0, r2 = 0;
        short *out = NULL;
        int got = stb_vorbis_decode_memory(d, (int)n, &c2, &r2, &out);
        if (got > 0) { pcm = out; ch = (unsigned)c2; rate = (unsigned)r2; count = (uint64_t)got; }
        else free(out);
    }
    t1 = song_now_ns();
    if (prof) { prof->decode_ms = (double)(t1 - t0) / 1e6; prof->src_rate = rate; prof->src_ch = ch; }
    free(d);
    if (!pcm || !ch || !rate || !count) { free(pcm); fail(err, errn, "not a music file this game can read"); return NULL; }
    if (count / rate > MAX_SECONDS) count = (uint64_t)MAX_SECONDS * rate;
    if (count < (uint64_t)MIN_SECONDS * rate) { free(pcm); fail(err, errn, "shorter than 5 seconds"); return NULL; }
    /* Stereo at 44.1 kHz (linear interpolation; most files are 44.1 kHz already). */
    t0 = song_now_ns();
    size_t out_frames = (size_t)(count * RATE / rate);
    int16_t *st = NULL;
    if (rate == RATE && ch == 2) {
        st = pcm;
        pcm = NULL;
    } else {
        st = (int16_t *)malloc(out_frames * 2 * sizeof *st);
        if (!st) { free(pcm); fail(err, errn, "out of memory"); return NULL; }
        if (rate == RATE && ch == 1) {
            for (size_t i = 0; i < out_frames; i++) {
                int16_t s = pcm[i];
                st[i * 2 + 0] = s;
                st[i * 2 + 1] = s;
            }
        } else {
            int nw = song_worker_count();
            if (nw > 4) nw = 4;
            if (out_frames < 262144) nw = 1;
            ResampleCtx rctx = { pcm, st, out_frames, count, ch, rate };
            song_parallel_run(nw, resample_worker, &rctx);
        }
    }
    t1 = song_now_ns();
    if (prof) { prof->resample_ms = (double)(t1 - t0) / 1e6; prof->out_frames = out_frames; }
    free(pcm);
    *frames = out_frames;
    return st;
}

/* ---- EA-XA ------------------------------------------------------------------------------------ */

static const int32_t k_c1[4] = { 0, 240, 460, 392 }, k_c2[4] = { 0, 0, -208, -220 };

void song_eaxa_frame(const int16_t *x, int n, int32_t *h1, int32_t *h2, uint8_t out[15])
{
    int32_t xs[28];
    int32_t xs8[28];
    for (int i = 0; i < 28; i++) {
        int32_t s = i < n ? x[i] : 0;
        xs[i] = s;
        xs8[i] = s << 8;
    }
    int64_t best = -1;
    int bf = 0, bs = 0;
    uint8_t bn[28] = {0};
    int32_t h1_init = *h1, h2_init = *h2;
    int32_t bh1 = h1_init, bh2 = h2_init;
    for (int f = 0; f < 4 && best != 0; f++) {
        const int32_t c1 = k_c1[f], c2 = k_c2[f];
        for (int sh = 0; sh <= 12; sh++) {
            int32_t a = h1_init, b = h2_init;
            int64_t err = 0;
            const int k = 20 - sh;
            const int32_t half = 1 << (k - 1);
            uint8_t nib[28];
            int i;
            for (i = 0; i < 28; i++) {
                int32_t pred = c1 * a + c2 * b;
                int32_t nn = ((xs8[i] - pred) + half) >> k;
                if (nn < -8) nn = -8;
                else if (nn > 7) nn = 7;
                int32_t v = ((nn << k) + pred) >> 8;
                if (v < -32768) v = -32768;
                else if (v > 32767) v = 32767;
                int64_t d = (int64_t)(v - xs[i]);
                err += d * d;
                if (best >= 0 && err >= best) break;
                nib[i] = (uint8_t)(nn & 15);
                b = a;
                a = v;
            }
            if (i == 28 && (best < 0 || err < best)) {
                best = err; bf = f; bs = sh; memcpy(bn, nib, 28); bh1 = a; bh2 = b;
                if (best == 0) break;
            }
        }
    }
    out[0] = (uint8_t)(bf << 4 | bs);
    for (int i = 0; i < 14; i++) out[1 + i] = (uint8_t)(bn[2 * i] << 4 | bn[2 * i + 1]);
    *h1 = bh1;
    *h2 = bh2;
}

typedef struct { uint8_t *p; size_t n, cap; } Buf;

static int buf_reserve(Buf *b, size_t need)
{
    if (need <= b->cap) return 1;
    size_t cap = b->cap ? b->cap : (1u << 20);
    while (cap < need) cap *= 2;
    uint8_t *p = (uint8_t *)realloc(b->p, cap);
    if (!p) return 0;
    b->p = p;
    b->cap = cap;
    return 1;
}

static int buf_add(Buf *b, const void *data, size_t n)
{
    if (b->n + n > b->cap) {
        if (!buf_reserve(b, b->n + n)) return 0;
    }
    if (data) memcpy(b->p + b->n, data, n);
    else memset(b->p + b->n, 0, n);
    b->n += n;
    return 1;
}

static size_t stream_exact_bytes(const SongTemplate *t, size_t frames)
{
    size_t total = t->header_n + 12 + 8; /* hdr + SCCl + SCEl */
    for (size_t s = 0; s < frames; s += BLOCK) {
        uint32_t n = (uint32_t)(frames - s < BLOCK ? frames - s : BLOCK);
        uint32_t fr = (n + 27) / 28;
        total += 20 + 2 * (4 + (size_t)fr * 15);
    }
    return total;
}

/* One SCHl stream of frames stereo samples at pcm: the template's header with the sample count
 * and rate set, SCCl, SCDl blocks (split channels, each with its two history words), SCEl. */
static int write_stream(Buf *out, const SongTemplate *t, const int16_t *pcm, size_t frames)
{
    size_t need = out->n + stream_exact_bytes(t, frames);
    if (need > out->cap && !buf_reserve(out, need)) return 0;
    uint8_t hdr[128];
    memcpy(hdr, t->header, t->header_n);
    for (size_t i = 12; i < t->header_n;) {
        uint8_t tag = hdr[i++];
        if (tag == 0xFF) break;
        if (tag == 0xFC || tag == 0xFD || tag == 0xFE) continue;
        uint8_t len = hdr[i++];
        uint32_t v = tag == 0x85 ? (uint32_t)frames : tag == 0x84 ? RATE : 0;
        if ((tag == 0x85 || tag == 0x84) && len >= 1 && len <= 4)
            for (int k = 0; k < len; k++) hdr[i + k] = (uint8_t)(v >> (8 * (len - 1 - k)));
        i += len;
    }
    uint32_t blocks = (uint32_t)((frames + BLOCK - 1) / BLOCK);
    uint8_t cc[12] = { 'S', 'C', 'C', 'l' };
    wr32le(cc + 4, 12);
    wr32le(cc + 8, blocks);
    uint8_t *dst = out->p + out->n;
    memcpy(dst, hdr, t->header_n); dst += t->header_n;
    memcpy(dst, cc, 12); dst += 12;
    int32_t h1[2] = {0, 0}, h2[2] = {0, 0};
    int16_t chan[BLOCK];
    for (size_t s = 0; s < frames; s += BLOCK) {
        uint32_t n = (uint32_t)(frames - s < BLOCK ? frames - s : BLOCK);
        uint32_t fr = (n + 27) / 28, chsize = 4 + fr * 15;
        uint8_t head[20] = { 'S', 'C', 'D', 'l' };
        wr32le(head + 4, 20 + 2 * chsize);
        wr32le(head + 8, n);
        wr32le(head + 12, 0);
        wr32le(head + 16, chsize);
        memcpy(dst, head, 20); dst += 20;
        for (int c = 0; c < 2; c++) {
            uint8_t hist[4] = { (uint8_t)h1[c], (uint8_t)(h1[c] >> 8), (uint8_t)h2[c], (uint8_t)(h2[c] >> 8) };
            const int16_t *sp = pcm + s * 2 + c;
            for (uint32_t i = 0; i < n; i++) chan[i] = sp[i * 2];
            memcpy(dst, hist, 4); dst += 4;
            for (uint32_t f = 0; f < fr; f++) {
                int left = (int)(n - f * 28);
                song_eaxa_frame(chan + f * 28, left < 28 ? left : 28, &h1[c], &h2[c], dst);
                dst += 15;
            }
        }
    }
    uint8_t end[8] = { 'S', 'C', 'E', 'l', 8, 0, 0, 0 };
    memcpy(dst, end, 8); dst += 8;
    out->n = (size_t)(dst - out->p);
    return 1;
}

/* ---- the template's map ------------------------------------------------------------------------ */

typedef struct {
    uint32_t nodes, samples_table, track0;       /* track 0: samples 0 .. track0-1 */
    uint32_t full[256], nfull;                   /* 1-based sample numbers of the longest play */
} MapInfo;

static int map_info(const uint8_t *d, size_t n, MapInfo *m)
{
    memset(m, 0, sizeof *m);
    if (n < 0x40 || memcmp(d, "xDFP", 4) || d[4] != 4) return 0;
    uint32_t tracks = d[0x0D], events = d[0x0F], routers = d[0x10];
    m->nodes = rd16le(d + 0x12);
    if (!m->nodes || !events || !tracks || 0x20 + m->nodes * 2 > n) return 0;
#define CHECK(o, len) do { if ((size_t)(o) + (len) > n) return 0; } while (0)
    uint32_t so = 0x20, eo = rd16le(d + so + (m->nodes - 1) * 2) * 4;
    CHECK(eo, 8);
    uint32_t sub = (rd32be(d + eo + 4) >> 20) & 0xF;
    so = eo + 0x10 + sub * 4;
    CHECK(so, events * 2);
    eo = rd16le(d + so + (events - 1) * 2) * 4;
    CHECK(eo, 0x10);
    sub = (rd32be(d + eo + 0x0C) >> 8) & 0x3F;
    so = eo + 0x10 + sub * 0x10 + routers * 4;
    CHECK(so, 4);
    uint32_t tracks_table = rd32le(d + so) * 4;
    CHECK(tracks_table, (tracks + 1) * 4);
    m->samples_table = tracks_table + (tracks + 1) * 4;
    uint32_t t1 = rd32le(d + tracks_table + 4) * 4;
    if (t1 < m->samples_table) return 0;
    m->track0 = (t1 - m->samples_table) / 8;
    CHECK(m->samples_table, m->track0 * 8);
    /* The longest walk from a section's start node (sample 0), first route at each node. */
    for (uint32_t start = 0; start < m->nodes; start++) {
        uint32_t o = rd16le(d + 0x20 + start * 2) * 4;
        CHECK(o, 0x14);
        if (rd16le(d + o) != 0) continue;
        uint32_t walk[256], nw = 0, node = start;
        uint8_t seen[2048] = {0};
        while (node < m->nodes && node < 2048 && !seen[node] && nw < 256) {
            seen[node] = 1;
            uint32_t oo = rd16le(d + 0x20 + node * 2) * 4;
            CHECK(oo, 0x14);
            uint32_t seg = rd16le(d + oo);
            if (seg && seg != 0xFFFF && seg != 0xFFFD && seg <= m->track0) walk[nw++] = seg;
            if (!((rd32be(d + oo + 4) >> 20) & 0xF)) break;
            node = rd16le(d + oo + 0x12);
        }
        if (nw > m->nfull) { memcpy(m->full, walk, nw * sizeof walk[0]); m->nfull = nw; }
    }
#undef CHECK
    return m->nfull > 0;
}

/* ---- interactive: lanes ----------------------------------------------------------------------- */
/*
 * The licensed songs' maps (holler's is the template) branch four ways at every segment of their
 * fight sections: the route is picked by a value of the game's (0-0x7F, four ranges) and lands on
 * the same place of the song in one of four lanes (the song; a loop; two other mixes), so the
 * music changes its arrangement with the fight without losing its place. A custom song in this
 * mode fills lane 0 with the song and lanes 1-3 with the same pieces filtered three ways.
 *
 * Mapping: every section's lane-0 chain (first route at each node), longest first; a sample gets
 * the place it first has in a chain (the fight sections enter the same body cycle at different
 * points, so later chains agree), and each chain spreads the whole song over its samples. The
 * other routes of a branching node inherit their first route's place, as lanes 1-3.
 */
typedef struct {
    int chain[256], slot[256], lane[256];          /* per track-0 sample (0-based) */
    int nchains, count[64];                        /* samples given to each chain */
} LaneMap;

static int lane_map(const uint8_t *d, size_t n, const MapInfo *m, LaneMap *lm)
{
    enum { MAXN = 2048 };
    static uint32_t seg[MAXN], routes[MAXN][8];
    static int nroutes[MAXN], walk[MAXN];
    int starts[64], lens[64], nstarts = 0;
    uint32_t N = m->nodes < MAXN ? m->nodes : MAXN;
    memset(lm, 0, sizeof *lm);
    for (int s = 0; s < 256; s++) lm->chain[s] = -1;
    for (uint32_t i = 0; i < N; i++) {
        uint32_t o = rd16le(d + 0x20 + i * 2) * 4;
        if ((size_t)o + 0x14 > n) return 0;
        seg[i] = rd16le(d + o);
        nroutes[i] = (int)((rd32be(d + o + 4) >> 20) & 0xF);
        if (nroutes[i] > 8) nroutes[i] = 8;
        if ((size_t)o + 0x10 + 4 * (size_t)nroutes[i] > n) return 0;
        for (int k = 0; k < nroutes[i]; k++) routes[i][k] = rd16le(d + o + 0x10 + 4 * k + 2);
    }
    /* chains, longest first */
    for (uint32_t s = 0; s < N && nstarts < 64; s++) {
        if (seg[s] != 0) continue;
        static uint8_t seen[MAXN];
        int len = 0;
        memset(seen, 0, N);
        for (uint32_t x = s; x < N && !seen[x];) {
            seen[x] = 1;
            if (seg[x] && seg[x] <= m->track0) len++;
            if (!nroutes[x]) break;
            x = routes[x][0];
        }
        if (len) { starts[nstarts] = (int)s; lens[nstarts++] = len; }
    }
    for (int i = 1; i < nstarts; i++)
        for (int j = i; j > 0 && lens[j - 1] < lens[j]; j--) {
            int a = starts[j]; starts[j] = starts[j - 1]; starts[j - 1] = a;
            a = lens[j]; lens[j] = lens[j - 1]; lens[j - 1] = a;
        }
    for (int c = 0; c < nstarts; c++) {
        static uint8_t seen[MAXN];
        int nw = 0;
        memset(seen, 0, N);
        for (uint32_t x = (uint32_t)starts[c]; x < N && !seen[x];) {
            seen[x] = 1;
            walk[nw++] = (int)x;
            if (!nroutes[x]) break;
            x = routes[x][0];
        }
        for (int k = 0; k < nw; k++) {
            uint32_t s = seg[walk[k]];
            if (!s || s > m->track0 || s > 256 || lm->chain[s - 1] >= 0) continue;
            lm->chain[s - 1] = lm->nchains;
            lm->slot[s - 1] = lm->count[lm->nchains]++;
            lm->lane[s - 1] = 0;
        }
        if (lm->count[lm->nchains]) lm->nchains++;
    }
    /* lanes: the other routes of a branching node take their first route's place */
    for (int changed = 1; changed;) {
        changed = 0;
        for (uint32_t p = 0; p < N; p++) {
            if (nroutes[p] < 2 || routes[p][0] >= N) continue;
            uint32_t s0 = seg[routes[p][0]];
            if (!s0 || s0 > m->track0 || s0 > 256 || lm->chain[s0 - 1] < 0) continue;
            for (int k = 1; k < nroutes[p] && k < 4; k++) {
                uint32_t t = routes[p][k];
                if (t >= N) continue;
                uint32_t s = seg[t];
                if (!s || s > m->track0 || s > 256 || lm->chain[s - 1] >= 0) continue;
                lm->chain[s - 1] = lm->chain[s0 - 1];
                lm->slot[s - 1] = lm->slot[s0 - 1];
                lm->lane[s - 1] = k;
                changed = 1;
            }
        }
    }
    /* anything left: the longest chain's pieces in turn, as lane 0 */
    if (!lm->nchains) return 0;
    for (uint32_t s = 0, next = 0; s < m->track0 && s < 256; s++)
        if (lm->chain[s] < 0) { lm->chain[s] = 0; lm->slot[s] = (int)(next++ % (uint32_t)lm->count[0]); lm->lane[s] = 0; }
    return 1;
}

/* Lanes 1-3: the song filtered three ways (RBJ biquads), the same length and place. */
typedef struct { double b0, b1, b2, a1, a2, z1[2], z2[2]; } Biquad;

static void biquad_set(Biquad *q, int type, double freq, double gain_db)
{
    double w = 2 * 3.14159265358979 * freq / RATE, cw = cos(w), sw = sin(w), A = pow(10, gain_db / 40), Q = 0.707;
    double alpha = sw / (2 * Q), b0, b1, b2, a0, a1, a2;
    if (type == 0) {                                          /* low-pass */
        b0 = (1 - cw) / 2; b1 = 1 - cw; b2 = (1 - cw) / 2; a0 = 1 + alpha; a1 = -2 * cw; a2 = 1 - alpha;
    } else {                                                  /* shelves: 1 low, 2 high */
        double s = type == 1 ? 1 : -1, sq = 2 * sqrt(A) * alpha;
        b0 = A * ((A + 1) - s * (A - 1) * cw + sq);
        b1 = s * 2 * A * ((A - 1) - s * (A + 1) * cw);
        b2 = A * ((A + 1) - s * (A - 1) * cw - sq);
        a0 = (A + 1) + s * (A - 1) * cw + sq;
        a1 = -s * 2 * ((A - 1) + s * (A + 1) * cw);
        a2 = (A + 1) + s * (A - 1) * cw - sq;
    }
    memset(q, 0, sizeof *q);
    q->b0 = b0 / a0; q->b1 = b1 / a0; q->b2 = b2 / a0; q->a1 = a1 / a0; q->a2 = a2 / a0;
}

static double biquad_run(Biquad *q, int c, double x)
{
    double y = q->b0 * x + q->z1[c];
    q->z1[c] = q->b1 * x - q->a1 * y + q->z2[c];
    q->z2[c] = q->b2 * x - q->a2 * y;
    return y;
}

static int16_t *lane_pcm(const int16_t *pcm, size_t frames, int lane)
{
    int16_t *out = (int16_t *)malloc(frames * 2 * sizeof *out);
    Biquad a, b;
    double gain = 1.0;
    if (!out) return NULL;
    if (lane == 1) { biquad_set(&a, 0, 1200, 0); biquad_set(&b, 0, 1200, 0); gain = 1.1; }   /* muffled */
    else if (lane == 2) { biquad_set(&a, 1, 150, 6); biquad_set(&b, 0, 9000, 0); gain = 0.9; } /* heavy */
    else { biquad_set(&a, 2, 3500, 4); biquad_set(&b, 1, 90, 2); gain = 0.95; }              /* bright */
    for (size_t i = 0; i < frames; i++)
        for (int c = 0; c < 2; c++) {
            double v = biquad_run(&b, c, biquad_run(&a, c, pcm[i * 2 + c])) * gain;
            double m = fabs(v) / 32768.0;                               /* unity gain, a soft knee above 0.8 */
            if (m > 0.8) m = 0.8 + 0.2 * tanh((m - 0.8) / 0.2);
            v = (v < 0 ? -m : m) * 32767.0;
            out[i * 2 + c] = (int16_t)v;
        }
    return out;
}

/*
 * The song cut into the menu play's K pieces (m->nfull, on 28-sample frame edges), written once
 * per lane in the song's order: lane 0 the song, lanes 1-3 (interactive) filtered. Every track-0
 * sample of the map then names one of them: straight, the menu play's samples hold pieces 0..K-1
 * in turn and the others take pieces in turn; interactive, a sample's lane and place come from
 * lane_map (its chain's place, scaled to K). out_dir/pieces.txt lists the pieces for the play-time
 * remap (song_plan).
 */
typedef struct {
    const int16_t *src;
    size_t frames;
    size_t P;
    size_t piece_aligned_bytes;
    const size_t *edges;
    const SongTemplate *t;
    uint32_t K;
    Buf *piece_buf;
    int next_k;
    int fail_flag;
} PieceWorkCtx;

static void piece_encode_worker(void *p, int wid, int nworkers)
{
    (void)wid;
    (void)nworkers;
    PieceWorkCtx *ctx = (PieceWorkCtx *)p;
    int16_t *tail = NULL;
    for (;;) {
        uint32_t k = (uint32_t)__atomic_fetch_add(&ctx->next_k, 1, __ATOMIC_RELAXED);
        if (k >= ctx->K) break;
        if (__atomic_load_n(&ctx->fail_flag, __ATOMIC_RELAXED)) break;
        const int16_t *piece = ctx->src + ctx->edges[k] * 2;
        if (ctx->edges[k] + ctx->P > ctx->frames) {
            if (!tail) {
                tail = (int16_t *)calloc(ctx->P * 2, sizeof *tail);
                if (!tail) { __atomic_store_n(&ctx->fail_flag, 1, __ATOMIC_RELAXED); break; }
            } else {
                memset(tail, 0, ctx->P * 2 * sizeof *tail);
            }
            size_t have = ctx->edges[k] < ctx->frames ? ctx->frames - ctx->edges[k] : 0;
            if (have) memcpy(tail, ctx->src + ctx->edges[k] * 2, have * 2 * sizeof *tail);
            piece = tail;
        }
        Buf *b = &ctx->piece_buf[k];
        b->p = (uint8_t *)malloc(ctx->piece_aligned_bytes);
        b->n = 0;
        b->cap = b->p ? ctx->piece_aligned_bytes : 0;
        if (!b->p || !write_stream(b, ctx->t, piece, ctx->P) ||
            !buf_add(b, NULL, (STREAM_ALIGN - b->n % STREAM_ALIGN) % STREAM_ALIGN)) {
            __atomic_store_n(&ctx->fail_flag, 1, __ATOMIC_RELAXED);
            break;
        }
    }
    free(tail);
}

typedef struct {
    const int16_t *pcm;
    size_t frames;
    int16_t *out[3];
    int next_lane;
    int fail_flag;
} LaneFilterCtx;

static void lane_filter_worker(void *p, int wid, int nworkers)
{
    (void)wid;
    (void)nworkers;
    LaneFilterCtx *ctx = (LaneFilterCtx *)p;
    for (;;) {
        int l = __atomic_fetch_add(&ctx->next_lane, 1, __ATOMIC_RELAXED);
        if (l >= 3) break;
        if (__atomic_load_n(&ctx->fail_flag, __ATOMIC_RELAXED)) break;
        ctx->out[l] = lane_pcm(ctx->pcm, ctx->frames, l + 1);
        if (!ctx->out[l]) {
            __atomic_store_n(&ctx->fail_flag, 1, __ATOMIC_RELAXED);
            break;
        }
    }
}

static int convert_pieces(const int16_t *pcm, size_t frames, const SongTemplate *t, const MapInfo *m, int interactive,
                          uint8_t *mpf, Buf *mus, const char *out_dir, SongPiecesProf *prof, char *err, size_t errn)
{
    static uint32_t off[4][256], ms[4][256];
    static LaneMap lm;
    size_t edges[257];
    uint32_t K = m->nfull < 256 ? m->nfull : 256, lanes = interactive ? 4 : 1;
    uint64_t t0, t1;
    if (prof) { memset(prof, 0, sizeof *prof); prof->lanes = lanes; prof->pieces = K; }
    if (interactive && !lane_map(t->mpf, t->mpf_n, m, &lm)) return fail(err, errn, "the interactive template's map is not one this version reads");
    /* Every piece the same length, as the game's own songs' segments are (the last one padded
     * with silence): P frames, a whole number of 28-sample frames. */
    size_t P = (frames + K - 1) / K;
    P += (28 - P % 28) % 28;
    for (uint32_t k = 0; k <= K; k++) edges[k] = (size_t)k * P;
    const size_t piece_raw_bytes = stream_exact_bytes(t, P);
    const size_t piece_aligned_bytes = (piece_raw_bytes + STREAM_ALIGN - 1) & ~(size_t)(STREAM_ALIGN - 1);
    const size_t F = RATE - RATE % 28;                            /* a second of silence */
    const size_t silence_raw_bytes = stream_exact_bytes(t, F);
    const size_t silence_aligned_bytes = (silence_raw_bytes + STREAM_ALIGN - 1) & ~(size_t)(STREAM_ALIGN - 1);
    uint32_t total = K * lanes, lane_of[256];
    uint32_t extra_silence = (m->track0 < 256 ? m->track0 : 256) > total ? (m->track0 < 256 ? m->track0 : 256) - total : 0;

    if (!buf_reserve(mus, (size_t)total * piece_aligned_bytes + (size_t)extra_silence * silence_aligned_bytes))
        return fail(err, errn, "out of memory");

    int16_t *filtered[3] = { NULL, NULL, NULL };
    if (lanes > 1) {
        t0 = song_now_ns();
        LaneFilterCtx lctx = { pcm, frames, { NULL, NULL, NULL }, 0, 0 };
        song_parallel_run(3, lane_filter_worker, &lctx);
        for (int i = 0; i < 3; i++) filtered[i] = lctx.out[i];
        t1 = song_now_ns();
        if (prof) prof->filter_ms += (double)(t1 - t0) / 1e6;
        if (lctx.fail_flag) {
            for (int i = 0; i < 3; i++) free(filtered[i]);
            return fail(err, errn, "out of memory");
        }
    }

    int nw = song_worker_count();
    if (nw > 4) nw = 4;
    if ((int)K < nw) nw = (int)K;

    for (uint32_t lane = 0; lane < lanes; lane++) {
        const int16_t *src = lane ? filtered[lane - 1] : pcm;
        Buf piece_buf[256];
        memset(piece_buf, 0, sizeof piece_buf);
        t0 = song_now_ns();
        PieceWorkCtx pctx = { src, frames, P, piece_aligned_bytes, edges, t, K, piece_buf, 0, 0 };
        song_parallel_run(nw, piece_encode_worker, &pctx);
        if (pctx.fail_flag) {
            for (uint32_t k = 0; k < K; k++) free(piece_buf[k].p);
            for (int i = 0; i < 3; i++) free(filtered[i]);
            return fail(err, errn, "out of memory");
        }
        for (uint32_t k = 0; k < K; k++) {
            size_t at = mus->n;
            if (!buf_add(mus, piece_buf[k].p, piece_buf[k].n)) {
                for (uint32_t j = k; j < K; j++) free(piece_buf[j].p);
                for (int i = 0; i < 3; i++) free(filtered[i]);
                return fail(err, errn, "out of memory");
            }
            free(piece_buf[k].p);
            off[lane][k] = (uint32_t)(at / 0x80);
            ms[lane][k] = (uint32_t)(P * 1000 / RATE);
        }
        t1 = song_now_ns();
        if (prof) prof->eaxa_ms += (double)(t1 - t0) / 1e6;
    }
    for (int i = 0; i < 3; i++) free(filtered[i]);
    /*
     * The sample table: sample i names piece i in file order (the last piece for the samples past
     * the pieces), so consecutive entries step through main.mus exactly as the game's own songs'
     * do. The game sizes its music read buffer once from this table: 3000 ms times the largest
     * (next entry's offset - this one's) / this one's length (sub_001317C0); an entry order that
     * jumps around the file made that tens of megabytes and the reads overran the game's memory.
     * Which piece plays when is the play-time remap's (song_cursor.c), and a sample's lane (which
     * filter the game's route chose) is listed in pieces.txt.
     */
    Buf silence_buf = {0};
    t0 = song_now_ns();
    for (uint32_t i = 0; i < m->track0 && i < 256; i++) {
        lane_of[i] = interactive ? (uint32_t)lm.lane[i] & 3 : 0;
        if (i < total) {
            wr32le(mpf + m->samples_table + i * 8, off[i / K][i % K]);
            wr32le(mpf + m->samples_table + i * 8 + 4, ms[i / K][i % K]);
            continue;
        }
        /* Samples past the pieces (minitrack2 has 64 for 48 pieces) each get a stream of their
         * own after them, so every entry steps forward: the game played nothing at all for a
         * table whose last entries named one piece. The remap gives them pieces when they play. */
        if (!silence_buf.p) {
            int16_t *quiet = (int16_t *)calloc(F * 2, sizeof *quiet);
            int ok_s = quiet && write_stream(&silence_buf, t, quiet, F) &&
                       buf_add(&silence_buf, NULL, (STREAM_ALIGN - silence_buf.n % STREAM_ALIGN) % STREAM_ALIGN);
            free(quiet);
            if (!ok_s) {
                free(silence_buf.p);
                return fail(err, errn, "out of memory");
            }
        }
        size_t at = mus->n;
        if (!buf_add(mus, silence_buf.p, silence_buf.n)) {
            free(silence_buf.p);
            return fail(err, errn, "out of memory");
        }
        wr32le(mpf + m->samples_table + i * 8, (uint32_t)(at / 0x80));
        wr32le(mpf + m->samples_table + i * 8 + 4, (uint32_t)(F * 1000 / RATE));
    }
    t1 = song_now_ns();
    if (prof) prof->silence_ms = (double)(t1 - t0) / 1e6;
    free(silence_buf.p);
    t0 = song_now_ns();
    char file[1100];
    snprintf(file, sizeof file, "%s/pieces.txt", out_dir);
    FILE *f = open_utf8(file, "w");
    if (!f) return fail(err, errn, "cannot write the converted song");
    fprintf(f, "pieces %u lanes %u\n", K, lanes);
    for (uint32_t lane = 0; lane < lanes; lane++)
        for (uint32_t k = 0; k < K; k++) fprintf(f, "%u %u %u %u\n", lane, k, off[lane][k], ms[lane][k]);
    for (uint32_t i = 0; i < m->track0 && i < 256; i++) fprintf(f, "lane %u %u\n", i, lane_of[i]);
    int ok = !ferror(f);
    if (fclose(f) || !ok) return fail(err, errn, "cannot write the converted song");
    t1 = song_now_ns();
    if (prof) prof->pieces_txt_ms = (double)(t1 - t0) / 1e6;
    return 1;
}

/* The play-time order of a converted song (song_convert.h). */
int song_plan(const uint8_t *mpf, size_t n, const char *pieces_txt, SongPlan *p)
{
    MapInfo m;
    unsigned K = 0, lanes = 0;
    int used = 0;
    memset(p, 0, sizeof *p);
    if (!map_info(mpf, n, &m) || sscanf(pieces_txt, "pieces %u lanes %u%n", &K, &lanes, &used) != 2) return 0;
    if (!K || K > 256 || !lanes || lanes > 4) return 0;
    p->table = m.samples_table;
    p->track0 = (int)(m.track0 < 256 ? m.track0 : 256);
    p->pieces = (int)K;
    p->lanes = (int)lanes;
    const char *s = pieces_txt + used;
    unsigned lane, k, o, d;
    int got = 0;
    for (int adv = 0; sscanf(s, " %u %u %u %u%n", &lane, &k, &o, &d, &adv) == 4; s += adv) {
        if (lane < lanes && k < K) { p->off[lane][k] = o; p->ms[lane][k] = d; got++; }
    }
    if (got != (int)(K * lanes) || p->table + (size_t)p->track0 * 8 > n) return 0;
    unsigned i2, l2;
    for (int adv = 0; sscanf(s, " lane %u %u%n", &i2, &l2, &adv) == 2; s += adv)
        if ((int)i2 < p->track0 && l2 < lanes) p->lane[i2] = (uint8_t)l2;
    return 1;
}

/* ---- the template from the dump ----------------------------------------------------------------- */

static int big_find(const char *viv, const char *name, uint8_t **data, size_t *n, size_t limit, size_t max_read)
{
    FILE *f = open_utf8(viv, "rb");
    uint8_t h[16];
    int ok = 0;
    *data = NULL;
    *n = 0;
    if (!f) return 0;
    if (fread(h, 1, 16, f) == 16 && (!memcmp(h, "BIGF", 4) || !memcmp(h, "BIG4", 4))) {
        uint32_t count = rd32be(h + 8), hlen = rd32be(h + 12);
        if (hlen > 16 && hlen < (16u << 20)) {
            uint8_t *dir = (uint8_t *)malloc(hlen);
            if (dir && fread(dir, 1, hlen - 16, f) == hlen - 16) {
                size_t p = 0;
                for (uint32_t i = 0; i < count && p + 9 <= hlen - 16; i++) {
                    uint32_t off = rd32be(dir + p), len = rd32be(dir + p + 4);
                    const char *nm = (const char *)dir + p + 8;
                    size_t nl = strnlen(nm, hlen - 16 - p - 8);
                    if (!_stricmp(nm, name) && len && len <= limit) {
                        size_t want = (max_read && max_read < len) ? max_read : len;
                        *data = (uint8_t *)malloc(want);
                        if (*data && !fseek(f, (long)off, SEEK_SET) && fread(*data, 1, want, f) == want) { *n = want; ok = 1; }
                        else { free(*data); *data = NULL; }
                        break;
                    }
                    p += 8 + nl + 1;
                }
            }
            free(dir);
        }
    }
    fclose(f);
    return ok;
}

static uint32_t fnv(uint32_t h, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

void song_template_free(SongTemplate *t)
{
    free(t->mpf); free(t->loading); free(t->overlay);
    memset(t, 0, sizeof *t);
}

int song_template_load(const char *game_dir, int interactive, SongTemplate *t, char *err, size_t errn)
{
    /* straight: minitrack2 (a plain loop); interactive: holler (four lanes in its fight sections) */
    const char *song = interactive ? "holler" : "minitrack2";
    char names[4][64];
    snprintf(names[0], sizeof names[0], "music\\%s\\tune.mpf", song);
    snprintf(names[1], sizeof names[1], "music\\%s\\loading0.mus", song);
    snprintf(names[2], sizeof names[2], "music\\%s\\overlay0.mus", song);
    snprintf(names[3], sizeof names[3], "music\\%s\\main.mus", song);
    uint8_t *got[4] = {0};
    size_t len[4] = {0};
    double res_ms[4] = {0, 0, 0, 0};
    uint64_t t_tmpl0 = song_now_ns();
    memset(t, 0, sizeof *t);
    for (int v = 0; v < 5; v++) {
        char viv[1024];
        snprintf(viv, sizeof viv, "%s/audio/music%d.viv", game_dir, v);
        for (int k = 0; k < 4; k++)
            if (!got[k]) {
                uint64_t tr0 = song_now_ns();
                big_find(viv, names[k], &got[k], &len[k], k == 3 ? (64u << 20) : (4u << 20), k == 3 ? sizeof t->header : 0);
                res_ms[k] += (double)(song_now_ns() - tr0) / 1e6;
            }
    }
    fprintf(stderr, "[SONGS-PROF] template(mode=%d): total=%.1fms (mpf=%.1f load=%.1f ovl=%.1f main=%.1f main_bytes=%zu)\n",
            interactive, (double)(song_now_ns() - t_tmpl0) / 1e6,
            res_ms[0], res_ms[1], res_ms[2], res_ms[3], len[3]);
    if (!got[0] || !got[1] || !got[2] || !got[3] || len[3] < 64 || memcmp(got[3], "SCHl", 4) ||
        rd32le(got[3] + 4) > sizeof t->header || rd32le(got[3] + 4) < 16) {
        for (int k = 0; k < 4; k++) free(got[k]);
        return fail(err, errn, interactive ? "the interactive template song (holler) is not in the dump"
                                           : "the template song (minitrack2) is not in the dump");
    }
    t->mpf = got[0]; t->mpf_n = len[0];
    t->loading = got[1]; t->loading_n = len[1];
    t->overlay = got[2]; t->overlay_n = len[2];
    t->header_n = rd32le(got[3] + 4);
    memcpy(t->header, got[3], t->header_n);
    free(got[3]);
    MapInfo m;
    if (!map_info(t->mpf, t->mpf_n, &m)) { song_template_free(t); return fail(err, errn, "the template's map is not one this version reads"); }
    t->interactive = interactive;
    t->hash = fnv(fnv(fnv(fnv(2166136261u, t->mpf, t->mpf_n), t->loading, t->loading_n), t->overlay, t->overlay_n), t->header, t->header_n);
    return 1;
}

/* ---- a song ------------------------------------------------------------------------------------ */

/* Match measured median loudness of all 33 retail songs in music0-4.viv:
 *   median RMS  = -13.56 dBFS  (avg -14.08, range -22.16 .. -10.01)
 *   median peak =  -0.63 dBFS  (avg  -1.02, max   0.00) */
typedef struct {
    int16_t *pcm;
    size_t total;
    double gain;
    int actual_workers;
    uint64_t sum_sq[4];
    size_t active[4];
    int32_t peak[4];
    int32_t out_peak[4];
} NormCtx;

static void norm_stats_worker(void *p, int wid, int nworkers)
{
    NormCtx *c = (NormCtx *)p;
    if (wid == 0) c->actual_workers = nworkers;
    size_t chunk = (c->total + (size_t)nworkers - 1) / (size_t)nworkers;
    size_t start = (size_t)wid * chunk;
    size_t end = start + chunk;
    if (end > c->total) end = c->total;
    uint64_t sq = 0;
    size_t act = 0;
    int32_t pk = 0;
    const int16_t *pcm = c->pcm;
    for (size_t i = start; i < end; i++) {
        int32_t s = pcm[i];
        int32_t a = s < 0 ? -s : s;
        if (a > pk) pk = a;
        if (a > 130) {
            sq += (uint64_t)(s * s);
            act++;
        }
    }
    c->sum_sq[wid] = sq;
    c->active[wid] = act;
    c->peak[wid] = pk;
}

static void norm_apply_worker(void *p, int wid, int nworkers)
{
    NormCtx *c = (NormCtx *)p;
    if (wid == 0) c->actual_workers = nworkers;
    size_t chunk = (c->total + (size_t)nworkers - 1) / (size_t)nworkers;
    size_t start = (size_t)wid * chunk;
    size_t end = start + chunk;
    if (end > c->total) end = c->total;
    const double gain = c->gain;
    int16_t *pcm = c->pcm;
    int32_t out_pk = 0;
    for (size_t i = start; i < end; i++) {
        double v = (double)pcm[i] * gain;
        if (v >  32767.0) v =  32767.0;
        if (v < -32768.0) v = -32768.0;
        int16_t s = (int16_t)lrint(v);
        int32_t a = s < 0 ? -s : s;
        if (a > out_pk) out_pk = a;
        pcm[i] = s;
    }
    c->out_peak[wid] = out_pk;
}

static void normalize_pcm_to_retail(int16_t *pcm, size_t frames)
{
    if (!pcm || !frames) return;
    const size_t total = frames * 2;
    int nw = song_worker_count();
    if (nw > 4) nw = 4;
    if (total < 262144) nw = 1;
    NormCtx nctx;
    memset(&nctx, 0, sizeof nctx);
    nctx.pcm = pcm;
    nctx.total = total;
    song_parallel_run(nw, norm_stats_worker, &nctx);
    uint64_t sum_sq_int = 0;
    size_t active = 0;
    int32_t peak = 0;
    for (int w = 0; w < nctx.actual_workers; w++) {
        sum_sq_int += nctx.sum_sq[w];
        active += nctx.active[w];
        if (nctx.peak[w] > peak) peak = nctx.peak[w];
    }
    if (active < 44100 || peak < 256) return;

    double sum_sq = (double)sum_sq_int / (32768.0 * 32768.0);
    double rms = sqrt(sum_sq / (double)active);
    double rms_db = 20.0 * log10(rms + 1e-12);
    double peak_db = 20.0 * log10((double)peak / 32768.0 + 1e-12);

    const double target_rms_db  = -13.6;
    const double target_peak_db = -0.6;
    double gain_db = target_rms_db - rms_db;
    if (gain_db >  12.0) gain_db =  12.0;
    if (gain_db < -18.0) gain_db = -18.0;

    /* Respect retail peak headroom (-0.6 dBFS) so loud transients never clip. */
    double max_gain_db = target_peak_db - peak_db;
    if (gain_db > max_gain_db) gain_db = max_gain_db;

    double gain = pow(10.0, gain_db / 20.0);
    if (fabs(gain - 1.0) < 0.01) {
        fprintf(stderr, "[SONGS] loudness ok: rms %.1f dBFS, peak %.1f dBFS (gain 0.0 dB)\n",
                rms_db, peak_db);
        return;
    }

    nctx.gain = gain;
    nctx.actual_workers = 0;
    song_parallel_run(nw, norm_apply_worker, &nctx);
    int32_t out_peak = 0;
    for (int w = 0; w < nctx.actual_workers; w++)
        if (nctx.out_peak[w] > out_peak) out_peak = nctx.out_peak[w];
    fprintf(stderr, "[SONGS] normalized: rms %.1f -> %.1f dBFS, peak %.1f -> %.1f dBFS (gain %+.1f dB)\n",
            rms_db, rms_db + gain_db, peak_db,
            20.0 * log10((double)out_peak / 32768.0 + 1e-12), gain_db);
}

int song_convert(const char *path, const char *out_dir, const SongTemplate *t, int interactive, char *err, size_t errn)
{
    size_t frames;
    MapInfo m;
    char file[1100];
    int ok = 0;
    SongDecodeProf dp;
    SongPiecesProf pp;
    memset(&dp, 0, sizeof dp);
    memset(&pp, 0, sizeof pp);
    uint64_t t_all0 = song_now_ns(), t0, t1;
    double norm_ms = 0.0, write_main_ms = 0.0, write_other_ms = 0.0;
    if (!map_info(t->mpf, t->mpf_n, &m)) return fail(err, errn, "the template's map is not one this version reads");
    int16_t *pcm = decode_file(path, &frames, &dp, err, errn);
    if (!pcm) return 0;
    t0 = song_now_ns();
    normalize_pcm_to_retail(pcm, frames);
    t1 = song_now_ns();
    norm_ms = (double)(t1 - t0) / 1e6;
    uint8_t *mpf = (uint8_t *)malloc(t->mpf_n);
    Buf mus = {0};
    if (!mpf) { free(pcm); return fail(err, errn, "out of memory"); }
    memcpy(mpf, t->mpf, t->mpf_n);
    if (interactive != t->interactive) { fail(err, errn, "the template does not match the song's mode"); goto done; }
    if (!convert_pieces(pcm, frames, t, &m, interactive, mpf, &mus, out_dir, &pp, err, errn)) goto done;
    t0 = song_now_ns();
    snprintf(file, sizeof file, "%s/main.mus", out_dir);
    if (!write_all(file, mus.p, mus.n)) { fail(err, errn, "cannot write the converted song"); goto done; }
    t1 = song_now_ns();
    write_main_ms = (double)(t1 - t0) / 1e6;
    t0 = t1;
    snprintf(file, sizeof file, "%s/loading0.mus", out_dir);
    if (!write_all(file, t->loading, t->loading_n)) { fail(err, errn, "cannot write the converted song"); goto done; }
    snprintf(file, sizeof file, "%s/overlay0.mus", out_dir);
    if (!write_all(file, t->overlay, t->overlay_n)) { fail(err, errn, "cannot write the converted song"); goto done; }
    snprintf(file, sizeof file, "%s/tune.mpf", out_dir);          /* last: it marks a whole song */
    if (!write_all(file, mpf, t->mpf_n)) { fail(err, errn, "cannot write the converted song"); goto done; }
    t1 = song_now_ns();
    write_other_ms = (double)(t1 - t0) / 1e6;
    ok = 1;
    fprintf(stderr,
            "[SONGS-PROF] convert(%s) in=%uHz/%uch/%.1fKB frames=%zu(%.1fs) lanes=%u pieces=%u main=%.2fMB | "
            "read=%.1f decode=%.1f resample=%.1f norm=%.1f filter=%.1f eaxa=%.1f silence=%.1f txt=%.1f "
            "wr_main=%.1f wr_oth=%.1f total=%.1fms\n",
            interactive ? "interactive" : "straight",
            dp.src_rate, dp.src_ch, (double)dp.in_bytes / 1024.0,
            frames, (double)frames / (double)RATE, pp.lanes, pp.pieces,
            (double)mus.n / (1024.0 * 1024.0),
            dp.read_ms, dp.decode_ms, dp.resample_ms, norm_ms,
            pp.filter_ms, pp.eaxa_ms, pp.silence_ms, pp.pieces_txt_ms,
            write_main_ms, write_other_ms, (double)(song_now_ns() - t_all0) / 1e6);
done:
    free(pcm);
    free(mpf);
    free(mus.p);
    return ok;
}
