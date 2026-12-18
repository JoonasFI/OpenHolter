/* Writes sessions in OpenHolter's on-disk format (openholter/storage.py, format 1):
 *
 *   <root>/<YYYY-MM-DD_HHMMSS>/meta.json
 *   <root>/<id>/chunk-0000.rec.gz      one gzip stream per hour
 *
 * record: tag u8 | conn u16 | length u16 | wall_ns i64 | mono_ns i64 | payload
 * tag 1 = raw PMD notification, tag 2 = raw Heart Rate Measurement notification.
 * A session folder can be copied as-is into OpenHolter's sessions directory. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define REC_TAG_PMD 1
#define REC_TAG_HR 2

typedef struct {
    char name[40];     /* "Polar H10 8A2C41D7" */
    char address[24];
    int battery;       /* -1 unknown */
} rec_device_t;

#define RECORDER_APP_VERSION "0.2"

bool recorder_start(const rec_device_t *dev, bool manual);
/* At boot: continue a session left in state "recording" by a reset or power cut. */
bool recorder_resume(void);
/* At boot, after recorder_resume(): close older sessions left "recording". */
void recorder_close_stale(void);
/* The current meta of a session dir (meta.json or a newer meta.json.tmp); shared buffer. */
char *meta_read(const char *dir);
void recorder_write(int tag, const uint8_t *payload, size_t len, uint64_t wall_ns, uint64_t mono_ns);
void recorder_connection_started(const rec_device_t *dev);
void recorder_connection_ended(const char *reason);
void recorder_event(const char *kind);   /* e.g. "symptom" */
/* Remove the most recent event if it is of this kind (undo of a mistaken mark). */
bool recorder_event_undo_last(const char *kind);
bool recorder_stop(const char *reason);   /* true: a recording ran and its files were closed without errors */
void recorder_poll(void);                /* periodic flush; call ~1/s */

bool recorder_active(void);
const char *recorder_session_id(void);
uint64_t recorder_started_mono_ns(void);
uint64_t recorder_bytes_written(void);   /* compressed bytes on disk */
