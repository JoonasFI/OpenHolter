/* Session folders on the device's own storage. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    SESSION_DELETE_OK = 0,
    SESSION_DELETE_INVALID_ID = -1,   /* not a YYYY-MM-DD_HHMMSS session id */
    SESSION_DELETE_RECORDING = -2,    /* the session that is being recorded now */
    SESSION_DELETE_FS_ERROR = -3,
} session_delete_result_t;

typedef struct {
    char id[24];          /* "2026-12-09_214012" */
    uint64_t bytes;       /* all files in the folder */
    uint64_t started_wall_ns;
    double secs;          /* duration; up to now for the live one */
    bool live;            /* state "recording" */
    bool transferred;     /* OpenHolter left a ".imported" marker file in the folder */
    bool demo;            /* made with an invented strap (address "demo" or "simulated") */
    int symptoms;         /* events of kind "symptom" */
    int gaps;             /* connections - 1, i.e. reconnects */
} session_info_t;

/* "2026-12-09_214012" */
bool session_id_valid(const char *id);

/* Removes <root>/<id> with its files and its cache/ folder. Refuses anything that is
 * not a session id (so a bad id can never reach outside the sessions root) and the
 * session that is being recorded. */
session_delete_result_t session_delete(const char *id);

/* Newest first. Returns the number filled (<= max). Reads meta.json of each. */
int session_list(session_info_t *out, int max);
