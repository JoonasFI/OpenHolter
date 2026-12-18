/* Polar Measurement Data (PMD) + BLE Heart Rate decoding for the Polar H10.
 * C port of OpenHolter's openholter/pmd.py; frames are byte-identical. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PMD_ECG 0x00
#define PMD_ACC 0x02

/* 2000-01-01T00:00:00Z in Unix ns; PMD sensor timestamps count from this epoch. */
#define PMD_EPOCH_UNIX_NS 946684800000000000ULL

#define PMD_MAX_SAMPLES 128

typedef struct {
    uint8_t measurement;     /* PMD_ECG / PMD_ACC */
    uint8_t frame_type;
    uint64_t sensor_ts_ns;   /* timestamp of the last sample, PMD epoch */
    int n;                   /* number of samples */
    int32_t ecg[PMD_MAX_SAMPLES];      /* µV */
    int32_t acc[PMD_MAX_SAMPLES][3];   /* mG */
} pmd_frame_t;

typedef struct {
    int bpm;
    int contact;            /* -1 unknown, 0 no, 1 yes */
    int n_rr;
    float rr_ms[8];
} hr_measurement_t;

/* Returns false on a malformed or unsupported frame. */
bool pmd_parse_frame(const uint8_t *data, size_t len, pmd_frame_t *out);
bool hr_parse(const uint8_t *data, size_t len, hr_measurement_t *out);

/* Encoders used by the synthetic strap; return the number of bytes written. */
size_t pmd_encode_ecg(uint8_t *buf, uint64_t sensor_ts_ns, const int32_t *uv, int n);
size_t pmd_encode_acc(uint8_t *buf, uint64_t sensor_ts_ns, const int32_t (*mg)[3], int n);
size_t hr_encode(uint8_t *buf, int bpm, const float *rr_ms, int n_rr, bool contact);

/* PMD control point commands (write to fb005c81-...). */
size_t pmd_cmd_start_ecg(uint8_t *buf, uint16_t sample_rate, uint16_t resolution);
size_t pmd_cmd_start_acc(uint8_t *buf, uint16_t sample_rate, uint16_t resolution, uint16_t range_g);
