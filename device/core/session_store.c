#include "session_store.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "platform.h"
#include "recorder.h"

bool session_id_valid(const char *id) {
    static const char pat[] = "dddd-dd-dd_dddddd";
    if (!id || strlen(id) != sizeof pat - 1) return false;
    for (size_t i = 0; i < sizeof pat - 1; i++) {
        if (pat[i] == 'd' ? !isdigit((unsigned char)id[i]) : id[i] != pat[i]) return false;
    }
    return true;
}

/* depth 0: the session folder, depth 1: its cache/ folder; nothing deeper is expected */
static bool remove_tree(const char *path, int depth) {
    DIR *d = opendir(path);
    if (!d) return false;
    bool ok = true;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char p[320];
        snprintf(p, sizeof p, "%s/%s", path, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) { ok = false; continue; }
        if (S_ISDIR(st.st_mode)) {
            if (depth >= 1 || !remove_tree(p, depth + 1)) ok = false;
        } else if (unlink(p) != 0) {
            ok = false;
        }
    }
    closedir(d);
    if (ok && rmdir(path) != 0) ok = false;
    return ok;
}

session_delete_result_t session_delete(const char *id) {
    if (!session_id_valid(id)) return SESSION_DELETE_INVALID_ID;
    if (recorder_active() && !strcmp(recorder_session_id(), id)) return SESSION_DELETE_RECORDING;
    char path[200];
    snprintf(path, sizeof path, "%s/%s", plat_sessions_root(), id);
    return remove_tree(path, 0) ? SESSION_DELETE_OK : SESSION_DELETE_FS_ERROR;
}

/* ---------- listing ---------- */

#include <stdlib.h>

static uint64_t json_u64(const char *js, const char *key) {
    const char *p = strstr(js, key);
    if (!p) return 0;
    p += strlen(key);
    while (*p == ' ' || *p == ':') p++;
    return strtoull(p, NULL, 10);
}

static int count_of(const char *js, const char *needle) {
    int n = 0;
    for (const char *p = js; (p = strstr(p, needle)); p += strlen(needle)) n++;
    return n;
}

static bool read_info(const char *id, session_info_t *s) {
    char dir[200], p[260];
    snprintf(dir, sizeof dir, "%s/%s", plat_sessions_root(), id);
    snprintf(p, sizeof p, "%s/meta.json", dir);
    const char *js = meta_read(dir);
    if (!js) return false;

    memset(s, 0, sizeof *s);
    snprintf(s->id, sizeof s->id, "%s", id);
    s->started_wall_ns = json_u64(js, "\"started_wall_ns\"");
    uint64_t ended = json_u64(js, "\"ended_wall_ns\"");
    s->live = strstr(js, "\"state\": \"recording\"") && recorder_active() && !strcmp(recorder_session_id(), id);
    if (s->live) {
        s->secs = (plat_mono_ns() - recorder_started_mono_ns()) / 1e9;
    } else if (ended > s->started_wall_ns) {
        s->secs = (ended - s->started_wall_ns) / 1e9;
    } else {
        /* never closed (power loss): last write time of meta.json */
        struct stat st;
        if (stat(p, &st) == 0 && (uint64_t)st.st_mtime * 1000000000ULL > s->started_wall_ns)
            s->secs = ((uint64_t)st.st_mtime * 1000000000ULL - s->started_wall_ns) / 1e9;
    }
    s->demo = strstr(js, "\"address\": \"demo\"") || strstr(js, "\"address\": \"simulated\"");
    s->symptoms = count_of(js, "\"kind\": \"symptom\"");
    int conns = count_of(js, "{\"conn\":");
    s->gaps = conns > 1 ? conns - 1 : 0;

    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.' && strcmp(e->d_name, ".imported")) continue;
            if (!strcmp(e->d_name, ".imported")) { s->transferred = true; continue; }
            char fp[300];
            snprintf(fp, sizeof fp, "%s/%s", dir, e->d_name);
            struct stat st;
            if (stat(fp, &st) == 0 && S_ISREG(st.st_mode)) s->bytes += st.st_size;
        }
        closedir(d);
    }
    return true;
}

int session_list(session_info_t *out, int max) {
    DIR *d = opendir(plat_sessions_root());
    if (!d) return 0;
    /* collect ids first, newest first, then read only the ones that fit */
    static char ids[256][24];
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < 256) {
        if (session_id_valid(e->d_name)) snprintf(ids[n++], 24, "%s", e->d_name);
    }
    closedir(d);
    qsort(ids, n, 24, (int (*)(const void *, const void *))strcmp);
    int k = 0;
    for (int i = n - 1; i >= 0 && k < max; i--)
        if (read_info(ids[i], &out[k])) k++;
    return k;
}
