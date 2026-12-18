#include "pmd.h"

#include <math.h>
#include <string.h>

static uint64_t rd_u64(const uint8_t *p) {
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
    return v;
}

static void wr_u64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; i++) { p[i] = (uint8_t)v; v >>= 8; }
}

static int32_t rd_i24(const uint8_t *p) {
    int32_t v = p[0] | (p[1] << 8) | (p[2] << 16);
    return (v & 0x800000) ? v - 0x1000000 : v;
}

bool pmd_parse_frame(const uint8_t *data, size_t len, pmd_frame_t *out) {
    if (len < 10) return false;
    out->measurement = data[0];
    out->sensor_ts_ns = rd_u64(data + 1);
    out->frame_type = data[9];
    const uint8_t *b = data + 10;
    size_t blen = len - 10;
    if (out->frame_type & 0x80) return false; /* delta frames: not used by the H10 */
    if (out->measurement == PMD_ECG) {
        if (out->frame_type != 0) return false;
        int n = (int)(blen / 3);
        if (n > PMD_MAX_SAMPLES) n = PMD_MAX_SAMPLES;
        for (int i = 0; i < n; i++) out->ecg[i] = rd_i24(b + 3 * i);
        out->n = n;
        return true;
    }
    if (out->measurement == PMD_ACC) {
        int w = out->frame_type == 0 ? 1 : out->frame_type == 1 ? 2 : out->frame_type == 2 ? 3 : 0;
        if (!w) return false;
        int n = (int)(blen / (3 * w));
        if (n > PMD_MAX_SAMPLES) n = PMD_MAX_SAMPLES;
        for (int i = 0; i < n; i++)
            for (int a = 0; a < 3; a++) {
                const uint8_t *p = b + (3 * i + a) * w;
                out->acc[i][a] = w == 1 ? (int8_t)p[0] : w == 2 ? (int16_t)(p[0] | (p[1] << 8)) : rd_i24(p);
            }
        out->n = n;
        return true;
    }
    return false;
}

bool hr_parse(const uint8_t *d, size_t len, hr_measurement_t *out) {
    if (len < 2) return false;
    uint8_t flags = d[0];
    size_t i = 1;
    if (flags & 0x01) {
        if (len < 3) return false;
        out->bpm = d[1] | (d[2] << 8);
        i = 3;
    } else {
        out->bpm = d[1];
        i = 2;
    }
    out->contact = (flags & 0x04) ? ((flags & 0x02) ? 1 : 0) : -1;
    if (flags & 0x08) i += 2;
    out->n_rr = 0;
    if (flags & 0x10)
        while (i + 2 <= len && out->n_rr < 8) {
            uint16_t raw = d[i] | (d[i + 1] << 8);
            out->rr_ms[out->n_rr++] = raw * 1000.0f / 1024.0f;
            i += 2;
        }
    return true;
}

size_t pmd_encode_ecg(uint8_t *buf, uint64_t ts, const int32_t *uv, int n) {
    buf[0] = PMD_ECG;
    wr_u64(buf + 1, ts);
    buf[9] = 0x00;
    for (int i = 0; i < n; i++) {
        uint32_t v = (uint32_t)uv[i] & 0xFFFFFF;
        buf[10 + 3 * i] = v;
        buf[11 + 3 * i] = v >> 8;
        buf[12 + 3 * i] = v >> 16;
    }
    return 10 + 3 * (size_t)n;
}

size_t pmd_encode_acc(uint8_t *buf, uint64_t ts, const int32_t (*mg)[3], int n) {
    buf[0] = PMD_ACC;
    wr_u64(buf + 1, ts);
    buf[9] = 0x01; /* int16 */
    uint8_t *p = buf + 10;
    for (int i = 0; i < n; i++)
        for (int a = 0; a < 3; a++) {
            int16_t v = (int16_t)mg[i][a];
            *p++ = (uint8_t)v;
            *p++ = (uint8_t)((uint16_t)v >> 8);
        }
    return (size_t)(p - buf);
}

size_t hr_encode(uint8_t *buf, int bpm, const float *rr_ms, int n_rr, bool contact) {
    buf[0] = 0x10 | 0x04 | (contact ? 0x02 : 0);
    buf[1] = (uint8_t)(bpm < 0 ? 0 : bpm > 255 ? 255 : bpm);
    size_t i = 2;
    for (int k = 0; k < n_rr; k++) {
        uint16_t raw = (uint16_t)lroundf(rr_ms[k] * 1024.0f / 1000.0f);
        buf[i++] = raw;
        buf[i++] = raw >> 8;
    }
    return i;
}

static size_t setting(uint8_t *p, uint8_t kind, uint16_t v) {
    p[0] = kind; p[1] = 1; p[2] = v; p[3] = v >> 8;
    return 4;
}

size_t pmd_cmd_start_ecg(uint8_t *buf, uint16_t sr, uint16_t res) {
    size_t i = 0;
    buf[i++] = 0x02; buf[i++] = PMD_ECG;
    i += setting(buf + i, 0x00, sr);
    i += setting(buf + i, 0x01, res);
    return i;
}

size_t pmd_cmd_start_acc(uint8_t *buf, uint16_t sr, uint16_t res, uint16_t range_g) {
    size_t i = 0;
    buf[i++] = 0x02; buf[i++] = PMD_ACC;
    i += setting(buf + i, 0x00, sr);
    i += setting(buf + i, 0x01, res);
    i += setting(buf + i, 0x02, range_g);
    return i;
}
