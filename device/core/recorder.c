#include "recorder.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#include "platform.h"
#include "session_store.h"

#define CHUNK_SECONDS 3600ULL
#define FLUSH_SECONDS 2ULL
/* FAT updates a file's size in its directory entry only on fsync/close: without it a
 * power cut or reset leaves a chunk that looks empty. Every SYNC_SECONDS at most that
 * much is lost (and the flash sees a FAT + directory write that often). */
#define SYNC_SECONDS 10ULL
#define MAX_CONNS 256      /* a day with a flaky strap; past it the last one is reopened */
#define MAX_EVENTS 512
#define META_MAX (96 * 1024)   /* a full meta is ~70 KB */

/* the recorder state is large: in PSRAM on the device */
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define REC_BSS EXT_RAM_BSS_ATTR
#else
#define REC_BSS
#endif
#define MAX_CHUNKS 256

typedef struct {
    int conn;
    char connected_at[32];
    uint64_t connected_wall_ns;
    char disconnected_at[32];
    uint64_t disconnected_wall_ns;
    char reason[32];
} conn_t;

typedef struct {
    char id[12];
    char t[32];
    uint64_t wall_ns;
    char kind[24];
} event_t;

static struct {
    bool active;
    char id[24];
    char dir[160];
    rec_device_t dev;
    bool manual;
    bool clock_set;   /* the clock was valid when the recording started */
    uint64_t started_wall_ns, started_mono_ns, ended_wall_ns;
    char started_at[32], ended_at[32], end_reason[32];
    conn_t conns[MAX_CONNS];
    int n_conns;
    int cur_conn;
    event_t events[MAX_EVENTS];
    int n_events;
    int n_chunks;
    FILE *fp;
    z_stream z;
    bool z_open;
    uint64_t last_flush_mono;
    uint64_t last_sync_mono;
    uint64_t bytes_written;
    uint8_t out[16384];
} R REC_BSS;

/* ISO 8601 with local UTC offset, seconds precision, like Python's isoformat(timespec="seconds"). */
static void iso_local(uint64_t wall_ns, char *buf, size_t n) {
    time_t t = (time_t)(wall_ns / 1000000000ULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char tz[8];
    strftime(tz, sizeof tz, "%z", &tm); /* +0200 */
    char base[24];
    strftime(base, sizeof base, "%Y-%m-%dT%H:%M:%S", &tm);
    snprintf(buf, n, "%s%.3s:%.2s", base, tz, tz + 3);
}

static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        fputc(*s, f);
    }
    fputc('"', f);
}

static void json_str_or_null(FILE *f, const char *s) {
    if (s && *s) json_str(f, s); else fputs("null", f);
}

static void json_u64_or_null(FILE *f, uint64_t v) {
    if (v) fprintf(f, "%llu", (unsigned long long)v); else fputs("null", f);
}

/* FAT (the device) does not rename over an existing file: remove it first. If power goes
 * in between, only meta.json.tmp is left, and readers take that (meta_open). */
static void replace_file(const char *tmp, const char *path) {
    if (rename(tmp, path) != 0) {
        remove(path);
        rename(tmp, path);
    }
}

static bool save_meta(void) {
    char path[200], tmp[208];
    snprintf(path, sizeof path, "%s/meta.json", R.dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return false;
    fprintf(f, "{\n  \"id\": "); json_str(f, R.id);
    fprintf(f, ",\n  \"format\": 1,\n  \"state\": \"%s\"", R.active ? "recording" : "closed");
    fprintf(f, ",\n  \"started_at\": "); json_str(f, R.started_at);
    fprintf(f, ",\n  \"started_wall_ns\": %llu", (unsigned long long)R.started_wall_ns);
    fprintf(f, ",\n  \"ended_at\": "); json_str_or_null(f, R.active ? NULL : R.ended_at);
    fprintf(f, ",\n  \"ended_wall_ns\": "); json_u64_or_null(f, R.active ? 0 : R.ended_wall_ns);
    fprintf(f, ",\n  \"end_reason\": "); json_str_or_null(f, R.active ? NULL : R.end_reason);
    fprintf(f, ",\n  \"manual_start\": %s", R.manual ? "true" : "false");
    fprintf(f, ",\n  \"device\": {\"name\": "); json_str_or_null(f, R.dev.name);
    fprintf(f, ", \"address\": "); json_str_or_null(f, R.dev.address);
    if (R.dev.battery >= 0) fprintf(f, ", \"battery\": %d", R.dev.battery);
    fprintf(f, "}");
    fprintf(f, ",\n  \"settings\": {\"ecg_sample_rate\": 130, \"acc_sample_rate\": 50, "
               "\"acc_range_g\": 4, \"acc_resolution\": 16}");
    /* what made it; clock_set false = no RTC time yet, the clock times are a guess */
    fprintf(f, ",\n  \"recorder\": {\"kind\": \"esp32\", \"app_version\": \"%s\", "
               "\"hardware\": \"Waveshare ESP32-S3-Touch-AMOLED-1.75C\", \"os\": \"ESP-IDF\", \"clock_set\": %s}",
            RECORDER_APP_VERSION, R.clock_set ? "true" : "false");
    fprintf(f, ",\n  \"connections\": [");
    for (int i = 0; i < R.n_conns; i++) {
        conn_t *c = &R.conns[i];
        fprintf(f, "%s\n    {\"conn\": %d, \"connected_at\": ", i ? "," : "", c->conn);
        json_str(f, c->connected_at);
        fprintf(f, ", \"connected_wall_ns\": %llu, \"disconnected_at\": ", (unsigned long long)c->connected_wall_ns);
        json_str_or_null(f, c->disconnected_at);
        fprintf(f, ", \"disconnected_wall_ns\": ");
        json_u64_or_null(f, c->disconnected_wall_ns);
        fprintf(f, ", \"reason\": ");
        json_str_or_null(f, c->reason);
        fprintf(f, "}");
    }
    fprintf(f, "%s],\n  \"events\": [", R.n_conns ? "\n  " : "");
    for (int i = 0; i < R.n_events; i++) {
        event_t *e = &R.events[i];
        fprintf(f, "%s\n    {\"id\": ", i ? "," : "");
        json_str(f, e->id);
        fprintf(f, ", \"t\": "); json_str(f, e->t);
        fprintf(f, ", \"wall_ns\": %llu, \"kind\": ", (unsigned long long)e->wall_ns);
        json_str(f, e->kind);
        fprintf(f, "}");
    }
    fprintf(f, "%s],\n  \"chunks\": [", R.n_events ? "\n  " : "");
    for (int i = 0; i < R.n_chunks; i++) fprintf(f, "%s\"chunk-%04d.rec.gz\"", i ? ", " : "", i);
    fprintf(f, "]\n}\n");
    bool ok = fflush(f) == 0 && !ferror(f);
    if (ok) fsync(fileno(f));
    if (fclose(f) != 0) ok = false;
    if (!ok) return false;   /* keep the old meta.json rather than a broken one */
    replace_file(tmp, path);
    return true;
}

static void z_pump(int flush) {
    do {
        R.z.next_out = R.out;
        R.z.avail_out = sizeof R.out;
        deflate(&R.z, flush);
        size_t have = sizeof R.out - R.z.avail_out;
        if (have) {
            fwrite(R.out, 1, have, R.fp);
            R.bytes_written += have;
        }
    } while (R.z.avail_out == 0);
}

static bool close_chunk(void) {
    if (!R.z_open) return true;
    R.z.next_in = NULL;
    R.z.avail_in = 0;
    z_pump(Z_FINISH);
    deflateEnd(&R.z);
    bool ok = !ferror(R.fp);
    if (fclose(R.fp) != 0) ok = false;
    R.fp = NULL;
    R.z_open = false;
    return ok;
}

static bool open_chunk(void) {
    char path[200];
    snprintf(path, sizeof path, "%s/chunk-%04d.rec.gz", R.dir, R.n_chunks);
    R.fp = fopen(path, "wb");
    if (!R.fp) return false;
    memset(&R.z, 0, sizeof R.z);
    /* windowBits 15 + 16 = gzip wrapper; memLevel 8 ≈ 256 KB state (PSRAM on the ESP32) */
    if (deflateInit2(&R.z, 6, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        fclose(R.fp);
        return false;
    }
    R.z_open = true;
    R.n_chunks++;
    return true;
}

static void flush_now(void) {
    if (!R.z_open) return;
    R.z.next_in = NULL;
    R.z.avail_in = 0;
    z_pump(Z_SYNC_FLUSH); /* everything so far is decodable, like OpenHolter's writer */
    fflush(R.fp);
    R.last_flush_mono = plat_mono_ns();
    if (R.last_flush_mono - R.last_sync_mono >= SYNC_SECONDS * 1000000000ULL) {
        fsync(fileno(R.fp));
        R.last_sync_mono = R.last_flush_mono;
    }
}

bool recorder_start(const rec_device_t *dev, bool manual) {
    if (R.active) return true;
    memset(&R, 0, sizeof R);
    R.started_wall_ns = plat_wall_ns();
    R.started_mono_ns = plat_mono_ns();
    time_t t = (time_t)(R.started_wall_ns / 1000000000ULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(R.id, sizeof R.id, "%Y-%m-%d_%H%M%S", &tm);
    iso_local(R.started_wall_ns, R.started_at, sizeof R.started_at);
    mkdir(plat_sessions_root(), 0755);
    snprintf(R.dir, sizeof R.dir, "%s/%s", plat_sessions_root(), R.id);
    if (mkdir(R.dir, 0755) != 0 && errno != EEXIST) return false;
    R.dev = *dev;
    R.manual = manual;
    R.clock_set = plat_clock_valid();
    R.cur_conn = -1;
    if (!open_chunk()) return false;
    R.active = true;
    R.last_flush_mono = R.last_sync_mono = R.started_mono_ns;
    recorder_connection_started(dev);
    return true;
}

void recorder_connection_started(const rec_device_t *dev) {
    if (!R.active) return;
    if (R.n_conns >= MAX_CONNS) {   /* full: go on under the last connection, never drop data */
        conn_t *c = &R.conns[R.n_conns - 1];
        c->disconnected_wall_ns = 0;
        c->disconnected_at[0] = c->reason[0] = 0;
        R.cur_conn = c->conn;
        save_meta();
        return;
    }
    if (dev) {
        if (dev->name[0]) strcpy(R.dev.name, dev->name);
        if (dev->address[0]) strcpy(R.dev.address, dev->address);
        if (dev->battery >= 0) R.dev.battery = dev->battery;
    }
    conn_t *c = &R.conns[R.n_conns];
    memset(c, 0, sizeof *c);
    c->conn = R.n_conns;
    c->connected_wall_ns = plat_wall_ns();
    iso_local(c->connected_wall_ns, c->connected_at, sizeof c->connected_at);
    R.cur_conn = c->conn;
    R.n_conns++;
    save_meta();
}

void recorder_connection_ended(const char *reason) {
    if (!R.active) return;
    for (int i = 0; i < R.n_conns; i++) {
        conn_t *c = &R.conns[i];
        if (!c->disconnected_wall_ns) {
            c->disconnected_wall_ns = plat_wall_ns();
            iso_local(c->disconnected_wall_ns, c->disconnected_at, sizeof c->disconnected_at);
            snprintf(c->reason, sizeof c->reason, "%s", reason);
        }
    }
    R.cur_conn = -1;
    save_meta();
}

void recorder_event(const char *kind) {
    if (!R.active || R.n_events >= MAX_EVENTS) return;
    event_t *e = &R.events[R.n_events++];
    e->wall_ns = plat_wall_ns();
    snprintf(e->id, sizeof e->id, "%08x", (unsigned)(e->wall_ns ^ (e->wall_ns >> 29)));
    iso_local(e->wall_ns, e->t, sizeof e->t);
    snprintf(e->kind, sizeof e->kind, "%s", kind);
    save_meta();
}

bool recorder_event_undo_last(const char *kind) {
    if (!R.active || R.n_events == 0 || strcmp(R.events[R.n_events - 1].kind, kind)) return false;
    R.n_events--;
    save_meta();
    return true;
}

void recorder_write(int tag, const uint8_t *payload, size_t len, uint64_t wall_ns, uint64_t mono_ns) {
    if (!R.active || R.cur_conn < 0) return;
    if ((mono_ns - R.started_mono_ns) / 1000000000ULL >= (uint64_t)R.n_chunks * CHUNK_SECONDS &&
        R.n_chunks < MAX_CHUNKS) {
        close_chunk();
        open_chunk();
        save_meta();
    }
    if (!R.z_open) return;
    uint8_t h[21];
    h[0] = (uint8_t)tag;
    h[1] = (uint8_t)R.cur_conn; h[2] = (uint8_t)(R.cur_conn >> 8);
    h[3] = (uint8_t)len; h[4] = (uint8_t)(len >> 8);
    for (int i = 0; i < 8; i++) {
        h[5 + i] = (uint8_t)(wall_ns >> (8 * i));
        h[13 + i] = (uint8_t)(mono_ns >> (8 * i));
    }
    R.z.next_in = h;
    R.z.avail_in = sizeof h;
    z_pump(Z_NO_FLUSH);
    R.z.next_in = (Bytef *)payload;
    R.z.avail_in = (uInt)len;
    z_pump(Z_NO_FLUSH);
}

void recorder_poll(void) {
    if (R.active && plat_mono_ns() - R.last_flush_mono >= FLUSH_SECONDS * 1000000000ULL) flush_now();
}

bool recorder_stop(const char *reason) {
    if (!R.active) return false;
    recorder_connection_ended("session closed");
    bool ok = close_chunk();
    R.active = false;
    R.ended_wall_ns = plat_wall_ns();
    iso_local(R.ended_wall_ns, R.ended_at, sizeof R.ended_at);
    snprintf(R.end_reason, sizeof R.end_reason, "%s", reason);
    return save_meta() && ok;
}

/* ---------- resume after a reset ----------
 * A session left in state "recording" (power cut, crash, reflash) is continued rather than
 * a new one started, as OpenHolter's SessionWriter.resume(): its open connection is closed
 * with reason "device restarted", a "resumed" event is added and the data goes on in a
 * new chunk. The meta is our own output, so a line-based reader is enough. */

/* The newer of meta.json and meta.json.tmp (the tmp is left when the rename failed, as
 * with every meta write of builds before the remove + rename), read into a shared
 * META_MAX heap buffer. NULL if neither exists. */
char *meta_read(const char *dir) {
    static char *buf;
    if (!buf && !(buf = malloc(META_MAX))) return NULL;
    char a[220], b[228];
    snprintf(a, sizeof a, "%s/meta.json", dir);
    snprintf(b, sizeof b, "%s/meta.json.tmp", dir);
    struct stat sa, sb;
    bool ha = stat(a, &sa) == 0, hb = stat(b, &sb) == 0;
    const char *use = ha && (!hb || sa.st_mtime > sb.st_mtime) ? a : hb ? b : NULL;
    if (!use) return NULL;
    FILE *f = fopen(use, "r");
    if (!f) return NULL;
    size_t n = fread(buf, 1, META_MAX - 1, f);
    fclose(f);
    buf[n] = 0;
    return buf;
}

static int chunks_on_disk(const char *dir) {
    int n = 0;
    for (; n < MAX_CHUNKS; n++) {
        char cp[240];
        struct stat st;
        snprintf(cp, sizeof cp, "%s/chunk-%04d.rec.gz", dir, n);
        if (stat(cp, &st) != 0) break;
    }
    return n;
}

static const char *jfind(const char *js, const char *key) {
    char k[40];
    snprintf(k, sizeof k, "\"%s\": ", key);
    const char *p = strstr(js, k);
    return p ? p + strlen(k) : NULL;
}

static void jstr(const char *js, const char *key, char *out, size_t n) {
    out[0] = 0;
    const char *p = jfind(js, key);
    if (!p || *p != '"') return;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < n) {
        if (*p == '\\' && p[1]) p++;
        out[i++] = *p++;
    }
    out[i] = 0;
}

static uint64_t jnum(const char *js, const char *key) {
    const char *p = jfind(js, key);
    return p ? strtoull(p, NULL, 10) : 0;
}

const char *recorder_resume_note = "not tried";
#define RFAIL(why) do { recorder_resume_note = why; return false; } while (0)

static bool resume_dir(const char *dir) {
    char path[200];
    (void)path;
    char *js = meta_read(dir);
    if (!js) RFAIL("no meta");
    if (!strstr(js, "\"state\": \"recording\"")) RFAIL("newest is closed");
    /* the demo strap is off after a restart: a real strap must not go on in its recording */
    if (strstr(js, "\"address\": \"demo\"")) RFAIL("demo");

    memset(&R, 0, sizeof R);
    snprintf(R.dir, sizeof R.dir, "%s", dir);
    jstr(js, "id", R.id, sizeof R.id);
    jstr(js, "started_at", R.started_at, sizeof R.started_at);
    R.started_wall_ns = jnum(js, "started_wall_ns");
    R.manual = strstr(js, "\"manual_start\": true") != NULL;
    R.clock_set = !strstr(js, "\"clock_set\": false");
    const char *d = strstr(js, "\"device\": {");
    if (d) {
        jstr(d, "name", R.dev.name, sizeof R.dev.name);
        jstr(d, "address", R.dev.address, sizeof R.dev.address);
        const char *b = jfind(d, "battery");
        R.dev.battery = b && b < strchr(d, '}') ? atoi(b) : -1;
    }
    /* connections and events: one per line */
    const char *ev = strstr(js, "\"events\": [");
    for (const char *p = strstr(js, "{\"conn\": "); p && R.n_conns < MAX_CONNS; p = strstr(p + 1, "{\"conn\": ")) {
        if (ev && p > ev) break;
        char line[400];
        const char *e = strchr(p, '}');
        size_t len = e ? (size_t)(e - p + 1) : strlen(p);
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = 0;
        conn_t *c = &R.conns[R.n_conns++];
        c->conn = (int)jnum(line, "conn");
        jstr(line, "connected_at", c->connected_at, sizeof c->connected_at);
        c->connected_wall_ns = jnum(line, "connected_wall_ns");
        jstr(line, "disconnected_at", c->disconnected_at, sizeof c->disconnected_at);
        c->disconnected_wall_ns = jnum(line, "disconnected_wall_ns");
        jstr(line, "reason", c->reason, sizeof c->reason);
    }
    for (const char *p = ev ? strstr(ev, "{\"id\": ") : NULL; p && R.n_events < MAX_EVENTS; p = strstr(p + 1, "{\"id\": ")) {
        char line[200];
        const char *e = strchr(p, '}');
        size_t len = e ? (size_t)(e - p + 1) : strlen(p);
        if (len >= sizeof line) len = sizeof line - 1;
        memcpy(line, p, len);
        line[len] = 0;
        event_t *x = &R.events[R.n_events++];
        jstr(line, "id", x->id, sizeof x->id);
        jstr(line, "t", x->t, sizeof x->t);
        x->wall_ns = jnum(line, "wall_ns");
        jstr(line, "kind", x->kind, sizeof x->kind);
    }
    /* the next chunk after those on disk (the meta may lag behind: never reopen one) */
    R.n_chunks = chunks_on_disk(dir);
    if (!R.id[0] || !R.started_wall_ns) RFAIL("meta unreadable");

    /* durations go on from the wall clock (it survives a reset; after a power cut it is
     * the restored guess) */
    uint64_t now_w = plat_wall_ns(), now_m = plat_mono_ns();
    uint64_t elapsed = now_w > R.started_wall_ns ? now_w - R.started_wall_ns : 0;
    R.started_mono_ns = now_m > elapsed ? now_m - elapsed : 0;
    for (int i = 0; i < R.n_conns; i++) {
        conn_t *c = &R.conns[i];
        if (!c->disconnected_wall_ns) {
            c->disconnected_wall_ns = now_w;
            iso_local(now_w, c->disconnected_at, sizeof c->disconnected_at);
            snprintf(c->reason, sizeof c->reason, "device restarted");
        }
    }
    /* chunk rotation counts from the start: the next one is due after the chunks so far */
    int done = R.n_chunks;
    if (!open_chunk()) RFAIL("chunk open");
    (void)done;
    recorder_resume_note = "resumed";
    R.active = true;
    R.cur_conn = -1;
    R.last_flush_mono = R.last_sync_mono = now_m;
    recorder_event("resumed");
    return true;
}

/* replace the first `from` in js (len n, cap) by `to` */
static bool js_replace(char *js, size_t cap, const char *from, const char *to) {
    char *p = strstr(js, from);
    if (!p) return false;
    size_t lf = strlen(from), lt = strlen(to), rest = strlen(p + lf);
    if (strlen(js) - lf + lt + 1 > cap) return false;
    memmove(p + lt, p + lf, rest + 1);
    memcpy(p, to, lt);
    return true;
}

/* A session left "recording" that is not being continued: close it, ending at the last
 * write of its data (the chunks' modification time). */
static void close_stale(const char *dir) {
    char path[220], tmp[228];
    snprintf(path, sizeof path, "%s/meta.json", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    /* a newer meta.json.tmp left by a failed rename becomes meta.json (the computer
     * reads only that) */
    struct stat sa, sb;
    if (stat(tmp, &sb) == 0 && (stat(path, &sa) != 0 || sb.st_mtime >= sa.st_mtime)) replace_file(tmp, path);
    else if (stat(tmp, &sb) == 0) remove(tmp);   /* an older leftover */
    char *js = meta_read(dir);
    if (!js || !strstr(js, "\"state\": \"recording\"")) return;
    FILE *f;
    time_t last = 0;
    for (int i = 0; i < MAX_CHUNKS; i++) {
        char cp[240];
        struct stat st;
        snprintf(cp, sizeof cp, "%s/chunk-%04d.rec.gz", dir, i);
        if (stat(cp, &st) != 0) break;
        if (st.st_mtime > last) last = st.st_mtime;
    }
    if (!last) {   /* no data at all: it ends where it started */
        struct stat st;
        snprintf(tmp, sizeof tmp, "%s/meta.json", dir);
        last = stat(tmp, &st) == 0 ? st.st_mtime : 0;
        if (!last) return;
    }
    uint64_t end_ns = (uint64_t)last * 1000000000ULL;
    char iso[32], a[64], b[64];
    iso_local(end_ns, iso, sizeof iso);
    js_replace(js, META_MAX, "\"state\": \"recording\"", "\"state\": \"closed\"");
    snprintf(a, sizeof a, "\"ended_at\": \"%s\"", iso);
    js_replace(js, META_MAX, "\"ended_at\": null", a);
    snprintf(b, sizeof b, "\"ended_wall_ns\": %llu", (unsigned long long)end_ns);
    js_replace(js, META_MAX, "\"ended_wall_ns\": null", b);
    js_replace(js, META_MAX, "\"end_reason\": null", "\"end_reason\": \"device restarted\"");
    /* open connections end there too */
    char da[64], dw[64];
    snprintf(da, sizeof da, "\"disconnected_at\": \"%s\"", iso);
    snprintf(dw, sizeof dw, "\"disconnected_wall_ns\": %llu", (unsigned long long)end_ns);
    while (js_replace(js, META_MAX, "\"disconnected_at\": null", da)) {
        js_replace(js, META_MAX, "\"disconnected_wall_ns\": null", dw);
        js_replace(js, META_MAX, "\"reason\": null", "\"reason\": \"device restarted\"");
    }
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "w");
    if (!f) return;
    bool ok = fputs(js, f) >= 0 && fflush(f) == 0;
    if (ok) fsync(fileno(f));
    if (fclose(f) != 0) ok = false;
    if (ok) replace_file(tmp, path);
}

void recorder_close_stale(void) {
    static session_info_t list[64];
    int n = session_list(list, 64);
    for (int i = 0; i < n; i++) {
        if (R.active && !strcmp(list[i].id, R.id)) continue;
        char dir[200];
        snprintf(dir, sizeof dir, "%s/%s", plat_sessions_root(), list[i].id);
        close_stale(dir);
    }
}

bool recorder_resume(void) {
    if (R.active) return true;
    /* the newest session is the only one that can be open */
    session_info_t s;
    if (session_list(&s, 1) < 1) RFAIL("no sessions");
    char dir[200];
    snprintf(dir, sizeof dir, "%s/%s", plat_sessions_root(), s.id);
    return resume_dir(dir);
}

bool recorder_active(void) { return R.active; }
const char *recorder_session_id(void) { return R.id; }
uint64_t recorder_started_mono_ns(void) { return R.started_mono_ns; }
uint64_t recorder_bytes_written(void) { return R.bytes_written; }
