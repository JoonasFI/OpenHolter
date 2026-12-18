# Recording format

🇫🇮 [Suomeksi](FORMAT.md)

This page describes how OpenHolter stores Polar H10 data on disk. The format is open: any recorder, such as a phone
app or a device of your own, can produce recordings that OpenHolter imports and analyses. The reader and writer
are in [`openholter/storage.py`](../openholter/storage.py).

The format version is `format: 1`.

## Folder

Each recording is a folder of its own. The folder name is the recording's id: the start time in local time as
`YYYY-MM-DD_hhmmss`.

```
2026-12-10_182415/
  meta.json            recording details, rewritten whole after every change
  chunk-0000.rec.gz    raw data, one file per hour of recording
  chunk-0001.rec.gz
  recorder.jsonl       optional: the recorder's own event log (phone.jsonl in older ones)
  cache/               data derived by OpenHolter, safe to delete
```

## Raw data: `chunk-NNNN.rec.gz`

A gzip stream of consecutive records. Each record is a 21-byte header followed by its payload:

| Field | Type | Meaning |
|---|---|---|
| `tag` | u8 | 1 = PMD data notification, 2 = Heart Rate Measurement notification |
| `conn` | u16 | number of the Bluetooth connection within the recording (0, 1, 2…) |
| `length` | u16 | payload length in bytes |
| `wall_ns` | i64 | time of receipt, Unix time in nanoseconds |
| `mono_ns` | i64 | time of receipt on the recorder's monotonic clock, in nanoseconds |
| payload | `length` bytes | the notification exactly as the strap sent it |

All numbers are little-endian (Python `struct` format `<BHHqq`).

The payload is stored unchanged, so decoding can be improved later without recording again.

- **Tag 1, PMD data:** `[measurement type, timestamp u64 (ns, last sample of the frame), frame type, samples…]`.
  For ECG (measurement type 0) the samples are int24 values in microvolts. For acceleration (measurement type 2)
  each sample is x, y and z in milli-G. See Polar's [PMD specification](https://github.com/polarofficial/polar-ble-sdk)
  and [`openholter/pmd.py`](../openholter/pmd.py).
- **Tag 2, heart rate:** the standard Bluetooth Heart Rate Measurement (0x2A37), with heart rate, RR intervals and
  skin contact.

Sample times come from the strap's own PMD timestamps, tied to the `wall_ns` clock, so Bluetooth delay does not
shift the samples.

**For writers:** do a gzip sync flush (`Z_SYNC_FLUSH`) every few seconds. Everything written up to then is then
readable, and a crash loses only the last seconds. The reader tolerates a truncated final block. Start a new chunk
file every hour and add its name to the `chunks` list in `meta.json`.

## `meta.json`

```json
{
  "id": "2026-12-10_182415",
  "format": 1,
  "state": "closed",
  "started_at": "2026-12-10T18:24:15+02:00",
  "started_wall_ns": 1796919855238157000,
  "ended_at": "2026-12-10T20:54:15+02:00",
  "ended_wall_ns": 1796928855238157000,
  "end_reason": "manual stop",
  "manual_start": true,
  "device": {"name": "Polar H10 1234ABCD", "address": "…", "model": "…", "firmware": "…", "battery": 87,
             "features": ["ecg", "acc"]},
  "settings": {"ecg_sample_rate": 130, "acc_sample_rate": 50, "acc_range_g": 4, "acc_resolution": 16},
  "recorder": {"kind": "desktop", "app_version": "0.8.0", "hardware": "arm64", "os": "macOS-15.6-arm64"},
  "connections": [
    {"conn": 0, "connected_at": "…", "connected_wall_ns": 0, "disconnected_at": "…",
     "disconnected_wall_ns": 0, "reason": "session closed"}
  ],
  "events": [
    {"id": "57221655", "kind": "symptom", "t": "…", "wall_ns": 0, "note": "optional text"}
  ],
  "chunks": ["chunk-0000.rec.gz", "chunk-0001.rec.gz"]
}
```

| Field | Meaning |
|---|---|
| `id` | same as the folder name |
| `format` | format version, now `1` |
| `state` | `recording` or `closed`. Only a closed recording can be imported. |
| `started_*`, `ended_*` | start and end as ISO 8601 time and Unix nanoseconds. `ended_*` is `null` while recording. |
| `end_reason` | free text. OpenHolter translates the known reasons (`manual stop`, `user`, `strap not seen for N min`, `no skin contact`, `write error`, `storage full`, `interrupted`) and shows others as they are. |
| `manual_start` | whether recording was started by hand or automatically |
| `device` | strap details, all fields optional |
| `settings` | sample rates the measurements were started with. The analysis uses `ecg_sample_rate` and `acc_sample_rate`. |
| `connections` | one row per Bluetooth connection. `conn` matches the records' `conn` field. For an open connection `disconnected_*` and `reason` are `null`. |
| `recorder` | what made the recording. `kind` is `desktop` (OpenHolter on a computer), `ios` (the iPhone app) or `esp32` (a recorder of your own). `app_version`, `hardware` and `os` are free text. When the field is missing, OpenHolter infers the kind: a `phone` object means the iPhone, a `"recorder": "openholter-band…"` string the ESP32 recorder, and otherwise a computer. |
| `events` | events. `kind: "symptom"` is a symptom mark, which may have a `note`. Other kinds (e.g. `resumed`) are informational. |
| `chunks` | the chunk files in time order |

Write `meta.json` atomically: to a temporary file first, then rename it. Write unknown values as `null` rather
than leaving them out.

A recorder may add fields of its own. OpenHolter ignores fields it does not know. A recording made with a phone,
for example, may have a `phone` object with the recorder's statistics.

## `recorder.jsonl` (optional)

The recorder's own event log, one JSON object per line. Each line has at least `kind`, `t` (ISO 8601) and
`wall_ns`. The analysis does not use this file. It is kept on import, so problems with the recorder can be looked
into afterwards. In older phone recordings the same log is named `phone.jsonl`.

## Import

OpenHolter imports a zip or a folder (the Import recording and Import folder buttons on the Recordings page, dropping
anywhere in the app, or `python -m openholter import path`). The zip or folder may hold one recording folder, the same
nested once more, or several recordings, such as a recorder's whole `sessions` folder. Every folder with a `meta.json`
is one recording, and its id is read from `meta.json`. The folder's name does not matter, so a renamed folder ("… 2")
works. Only `meta.json`, `recorder.jsonl`, `phone.jsonl` and the chunk files are taken. Recordings already imported
are skipped. A recording is refused if it is still running (`state` is not `closed`) or a file in the `chunks` list is
missing. One summary covers them all at the end.
