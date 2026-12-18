/* Polar H10 over BLE (NimBLE central).
 *
 * - Pairing list: while the UI scans, every advertiser whose name starts with
 *   "Polar H10" is listed with its RSSI (the demo strap is a switch in the settings).
 * - The selected strap (g_settings.strap_address, "aa:bb:cc:dd:ee:ff/t", t = address
 *   type) is connected directly and kept connected: after a drop or a failed attempt
 *   the next try starts a few seconds later.
 * - On connect: MTU 247, discover the characteristics, subscribe to the PMD control
 *   point (indications), PMD data and Heart Rate (notifications), read the battery,
 *   start ECG 130 Hz / 14 bit and ACC 50 Hz / 16 bit / 4 g (as OpenHolter's collector).
 *   If the strap wants encryption the link is paired (Just Works) and the step retried.
 * - Everything the app sees goes through a queue and is handed over in ble_h10_poll()
 *   on the UI/main task: the app and recorder are single-threaded.
 * - "demo" as the address: the synthetic H10 (core/synth_h10.c) instead of the radio. */
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_heap_caps.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

#include "app.h"
#include "ble_h10.h"
#include "platform.h"
#include "settings.h"
#include "synth_h10.h"

static const char *TAG = "h10";

void ble_store_config_init(void);

/* ---------- UUIDs ---------- */

static const ble_uuid128_t UUID_PMD_CP = BLE_UUID128_INIT(0xc8, 0xf0, 0x8d, 0x2d, 0xcd, 0x8a, 0xad, 0x1c, 0x87, 0xf3,
                                                          0xe7, 0x02, 0x81, 0x5c, 0x00, 0xfb);
static const ble_uuid128_t UUID_PMD_DATA = BLE_UUID128_INIT(0xc8, 0xf0, 0x8d, 0x2d, 0xcd, 0x8a, 0xad, 0x1c, 0x87, 0xf3,
                                                            0xe7, 0x02, 0x82, 0x5c, 0x00, 0xfb);
#define UUID16_HR_MEAS 0x2A37
#define UUID16_BATTERY 0x2A19
#define UUID16_CCCD 0x2902

/* ---------- queue to the main task ---------- */

typedef enum { EV_DATA_PMD = 1, EV_DATA_HR = 2, EV_UP, EV_DOWN, EV_BATTERY } ev_kind_t;
typedef struct {
    uint8_t kind;
    uint16_t len;
    uint8_t data[244];
} ev_t;
static QueueHandle_t q;

static void post(ev_kind_t k, const void *d, size_t n) {
    if (!q) return;
    ev_t e = {.kind = (uint8_t)k, .len = (uint16_t)(n > sizeof e.data ? sizeof e.data : n)};
    if (d && e.len) memcpy(e.data, d, e.len);
    if (xQueueSend(q, &e, 0) != pdTRUE) ESP_LOGW(TAG, "queue full, dropped %d", k);
}

/* ---------- scan results for the pairing list ---------- */

#define SCAN_MAX 8
typedef struct {
    plat_ble_dev_t d;
    uint32_t seen_ms;
} seen_t;
static seen_t seen[SCAN_MAX];
static int n_seen;
static portMUX_TYPE seen_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool want_scan;   /* the pairing view is open */

static uint32_t now_ms(void) { return (uint32_t)(plat_mono_ns() / 1000000ULL); }

static void fmt_addr(char *out, size_t n, const ble_addr_t *a) {
    snprintf(out, n, "%02x:%02x:%02x:%02x:%02x:%02x/%u", a->val[5], a->val[4], a->val[3], a->val[2], a->val[1],
             a->val[0], a->type);
}

static bool parse_addr(const char *s, ble_addr_t *a) {
    unsigned v[6], t = 0;
    if (sscanf(s, "%x:%x:%x:%x:%x:%x/%u", &v[5], &v[4], &v[3], &v[2], &v[1], &v[0], &t) < 6) return false;
    for (int i = 0; i < 6; i++) a->val[i] = (uint8_t)v[i];
    a->type = (uint8_t)t;
    return true;
}

static void seen_add(const ble_addr_t *addr, const char *name, int rssi) {
    char a[24];
    fmt_addr(a, sizeof a, addr);
    portENTER_CRITICAL(&seen_mux);
    int i;
    for (i = 0; i < n_seen; i++)
        if (!strcmp(seen[i].d.address, a)) break;
    if (i == n_seen) {
        if (n_seen == SCAN_MAX) i = n_seen - 1;   /* full: replace the last */
        else n_seen++;
        snprintf(seen[i].d.address, sizeof seen[i].d.address, "%s", a);
    }
    if (name) snprintf(seen[i].d.name, sizeof seen[i].d.name, "%s", name);
    seen[i].d.rssi = rssi;
    seen[i].seen_ms = now_ms();
    portEXIT_CRITICAL(&seen_mux);
}

/* ---------- connection state (NimBLE task) ---------- */

static uint8_t own_addr_type;
static bool synced;
static volatile uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
static volatile bool connecting, streaming;
static uint32_t retry_at_ms;
static char target[24];          /* address being kept connected, "" none */
static volatile bool demo;
static double demo_t0;           /* s, when the demo strap was switched on */

static struct {
    uint16_t cp, cp_cccd, data, data_cccd, hr, hr_cccd, bat;
    uint16_t pending_dsc_chr;   /* characteristic whose descriptors are being found */
} h;
typedef struct {
    uint16_t def, val;
} chr_t;
static chr_t chrs[48];
static int n_chrs;
static int step;              /* connect sequence position */
static bool secured;
static bool sec_retry;   /* a step was refused for want of encryption: redo it once encrypted */
static uint8_t cp_cmd[16];
static size_t cp_cmd_len;

static int gap_event(struct ble_gap_event *e, void *arg);
static void seq_next(void);

static void fail(const char *why) {
    ESP_LOGW(TAG, "setup failed: %s", why);
    if (conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

/* attribute errors that mean "pair first" */
static bool needs_security(int rc) {
    return rc == BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_AUTHEN) || rc == BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_ENC);
}

static int on_write(uint16_t c, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg) {
    if (err->status == 0) {
        step++;
        seq_next();
    } else if (needs_security(err->status) && !secured) {
        ESP_LOGI(TAG, "strap wants encryption: pairing");
        sec_retry = true;
        ble_gap_security_initiate(c);   /* ENC_CHANGE re-runs this step */
    } else {
        fail("write");
    }
    return 0;
}

static int on_battery(uint16_t c, const struct ble_gatt_error *err, struct ble_gatt_attr *attr, void *arg) {
    if (err->status == 0 && attr && OS_MBUF_PKTLEN(attr->om) >= 1) {
        uint8_t b = 0;
        os_mbuf_copydata(attr->om, 0, 1, &b);
        post(EV_BATTERY, &b, 1);
    }
    if (arg) {   /* part of the connect sequence */
        step++;
        seq_next();
    }
    return 0;
}

static int on_dsc(uint16_t c, const struct ble_gatt_error *err, uint16_t chr_val, const struct ble_gatt_dsc *dsc,
                  void *arg) {
    if (err->status == 0 && dsc) {
        if (ble_uuid_cmp(&dsc->uuid.u, BLE_UUID16_DECLARE(UUID16_CCCD)) == 0) {
            if (chr_val == h.cp) h.cp_cccd = dsc->handle;
            if (chr_val == h.data) h.data_cccd = dsc->handle;
            if (chr_val == h.hr) h.hr_cccd = dsc->handle;
        }
        return 0;
    }
    if (err->status == BLE_HS_EDONE) {
        step++;
        seq_next();
    } else {
        fail("descriptors");
    }
    return 0;
}

static int on_chr(uint16_t c, const struct ble_gatt_error *err, const struct ble_gatt_chr *chr, void *arg) {
    if (err->status == 0 && chr) {
        if (n_chrs < (int)(sizeof chrs / sizeof chrs[0])) chrs[n_chrs++] = (chr_t){chr->def_handle, chr->val_handle};
        if (ble_uuid_cmp(&chr->uuid.u, &UUID_PMD_CP.u) == 0) h.cp = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, &UUID_PMD_DATA.u) == 0) h.data = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, BLE_UUID16_DECLARE(UUID16_HR_MEAS)) == 0) h.hr = chr->val_handle;
        else if (ble_uuid_cmp(&chr->uuid.u, BLE_UUID16_DECLARE(UUID16_BATTERY)) == 0) h.bat = chr->val_handle;
        return 0;
    }
    if (err->status == BLE_HS_EDONE) {
        if (!h.cp || !h.data) {
            fail("no PMD service");
            return 0;
        }
        step++;
        seq_next();
    } else {
        fail("characteristics");
    }
    return 0;
}

static int on_mtu(uint16_t c, const struct ble_gatt_error *err, uint16_t mtu, void *arg) {
    ESP_LOGI(TAG, "MTU %u", mtu);
    step++;
    seq_next();
    return 0;
}

/* end handle of a characteristic: just before the next one's declaration */
static uint16_t chr_end(uint16_t val) {
    uint16_t end = 0xffff;
    for (int i = 0; i < n_chrs; i++)
        if (chrs[i].def > val && chrs[i].def - 1 < end) end = chrs[i].def - 1;
    return end;
}

static void write_cccd(uint16_t handle, uint16_t value) {
    uint8_t v[2] = {(uint8_t)value, (uint8_t)(value >> 8)};
    if (!handle) {   /* nothing to subscribe: skip */
        step++;
        seq_next();
        return;
    }
    if (ble_gattc_write_flat(conn, handle, v, 2, on_write, NULL)) fail("cccd");
}

static void cp_write(const uint8_t *cmd, size_t n) {
    memcpy(cp_cmd, cmd, n);
    cp_cmd_len = n;
    if (ble_gattc_write_flat(conn, h.cp, cp_cmd, (uint16_t)n, on_write, NULL)) fail("control point");
}

/* the connect sequence; each step's callback advances `step` and calls this again */
static void seq_next(void) {
    static const uint8_t START_ECG[] = {0x02, 0x00, 0x00, 0x01, 130, 0x00, 0x01, 0x01, 14, 0x00};
    static const uint8_t START_ACC[] = {0x02, 0x02, 0x00, 0x01, 50, 0x00, 0x01, 0x01, 16, 0x00, 0x02, 0x01, 4, 0x00};
    if (conn == BLE_HS_CONN_HANDLE_NONE) return;
    switch (step) {
    case 0: ble_gattc_exchange_mtu(conn, on_mtu, NULL); break;
    case 1:
        n_chrs = 0;
        memset(&h, 0, sizeof h);
        if (ble_gattc_disc_all_chrs(conn, 1, 0xffff, on_chr, NULL)) fail("discover");
        break;
    case 2: ble_gattc_disc_all_dscs(conn, h.cp, chr_end(h.cp), on_dsc, NULL); break;
    case 3: ble_gattc_disc_all_dscs(conn, h.data, chr_end(h.data), on_dsc, NULL); break;
    case 4:
        if (h.hr) ble_gattc_disc_all_dscs(conn, h.hr, chr_end(h.hr), on_dsc, NULL);
        else { step++; seq_next(); }
        break;
    case 5:
        if (h.bat) ble_gattc_read(conn, h.bat, on_battery, (void *)1);
        else { step++; seq_next(); }
        break;
    case 6: write_cccd(h.cp_cccd, 0x0002); break;     /* indications */
    case 7: write_cccd(h.data_cccd, 0x0001); break;   /* notifications */
    case 8: write_cccd(h.hr_cccd, 0x0001); break;
    case 9: cp_write(START_ECG, sizeof START_ECG); break;   /* the answer comes as an indication */
    case 10: break;                                           /* waiting for it */
    case 11: cp_write(START_ACC, sizeof START_ACC); break;
    case 12: break;
    case 13:
        streaming = true;
        ESP_LOGI(TAG, "streaming");
        post(EV_UP, NULL, 0);
        break;
    default: break;
    }
}

/* PMD control point indication: [0xF0, op, measurement, status, more, params...] */
static void on_cp(const uint8_t *d, size_t n) {
    if (n < 4 || d[0] != 0xF0 || d[1] != 0x02) return;
    int st = d[3];
    if (d[2] == 0x00) {   /* ECG start */
        if (st != 0 && st != 6) {
            ESP_LOGW(TAG, "ECG start refused: %d", st);
            fail("ECG start");
            return;
        }
        if (step == 10) { step = 11; seq_next(); }
    } else if (d[2] == 0x02) {   /* ACC start: ECG alone is enough */
        if (st != 0 && st != 6) ESP_LOGW(TAG, "ACC start refused: %d (ECG only)", st);
        if (step == 12) { step = 13; seq_next(); }
    }
}

static void start_scan(void);

static void try_connect(void) {
    ble_addr_t a;
    if (!synced || conn != BLE_HS_CONN_HANDLE_NONE || connecting || !target[0] || demo) return;
    if (!parse_addr(target, &a)) return;
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    int rc = ble_gap_connect(own_addr_type, &a, 8000, NULL, gap_event, NULL);
    if (rc == 0) {
        connecting = true;
        ESP_LOGI(TAG, "connecting %s", target);
    } else {
        ESP_LOGW(TAG, "connect rc %d", rc);
        retry_at_ms = now_ms() + 3000;
    }
}

static int gap_event(struct ble_gap_event *e, void *arg) {
    switch (e->type) {
    case BLE_GAP_EVENT_DISC: {
        struct ble_hs_adv_fields f;
        char name[40] = "";
        if (ble_hs_adv_parse_fields(&f, e->disc.data, e->disc.length_data) == 0 && f.name && f.name_len) {
            int n = f.name_len < sizeof name - 1 ? f.name_len : (int)sizeof name - 1;
            memcpy(name, f.name, n);
            name[n] = 0;
        }
        if (!strncmp(name, "Polar H10", 9)) {
            static uint32_t logged;
            if (now_ms() - logged > 5000) {
                logged = now_ms();
                ESP_LOGI(TAG, "heard %s, %d dBm", name, e->disc.rssi);
            }
            seen_add(&e->disc.addr, name, e->disc.rssi);
        }
        return 0;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (want_scan) start_scan();
        return 0;
    case BLE_GAP_EVENT_CONNECT:
        connecting = false;
        if (e->connect.status != 0) {
            ESP_LOGI(TAG, "connect failed %d", e->connect.status);
            retry_at_ms = now_ms() + 3000;
            if (want_scan) start_scan();
            return 0;
        }
        conn = e->connect.conn_handle;
        if (demo || !target[0]) {   /* deselected while connecting */
            ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }
        secured = false;
        sec_retry = false;
        step = 0;
        seq_next();
        if (want_scan) start_scan();
        return 0;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "disconnected, reason 0x%x", e->disconnect.reason);
        conn = BLE_HS_CONN_HANDLE_NONE;
        connecting = false;
        if (streaming) post(EV_DOWN, NULL, 0);
        streaming = false;
        retry_at_ms = now_ms() + 2000;
        if (want_scan) start_scan();
        return 0;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (e->enc_change.status == 0) {
            secured = true;
            /* a bonded strap encrypts on its own in the middle of discovery: only a step
             * that was refused is redone, anything in flight just carries on */
            if (sec_retry) {
                sec_retry = false;
                ESP_LOGI(TAG, "encrypted; retrying");
                seq_next();
            }
        } else {
            fail("pairing");
        }
        return 0;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* the strap forgot us: drop the old bond and pair again */
        struct ble_gap_conn_desc d;
        if (ble_gap_conn_find(e->repeat_pairing.conn_handle, &d) == 0) ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_NOTIFY_RX: {
        uint8_t buf[244];
        uint16_t n = OS_MBUF_PKTLEN(e->notify_rx.om);
        if (n > sizeof buf) n = sizeof buf;
        os_mbuf_copydata(e->notify_rx.om, 0, n, buf);
        uint16_t ah = e->notify_rx.attr_handle;
        if (ah == h.data) post(EV_DATA_PMD, buf, n);
        else if (ah == h.hr) post(EV_DATA_HR, buf, n);
        else if (ah == h.cp) on_cp(buf, n);
        return 0;
    }
    case BLE_GAP_EVENT_MTU: return 0;
    default: return 0;
    }
}

static void start_scan(void) {
    if (!synced || connecting || ble_gap_disc_active()) return;
    struct ble_gap_disc_params p = {0};
    p.passive = 0;   /* active: the name is in the scan response */
    p.itvl = 160;    /* 100 ms */
    p.window = 80;
    p.filter_duplicates = 0;
    int rc = ble_gap_disc(own_addr_type, 10000, &p, gap_event, NULL);
    if (rc && rc != BLE_HS_EALREADY) ESP_LOGW(TAG, "scan rc %d", rc);
}

static void on_sync(void) {
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &own_addr_type);
    synced = true;
    ESP_LOGI(TAG, "BLE ready");
}

static void on_reset(int reason) { synced = false; }

static void host_task(void *p) {
    nimble_port_run();
    nimble_port_freertos_deinit();
}

/* ---------- synthetic strap ---------- */

static void synth_notify(h10_notify_t kind, const uint8_t *d, size_t n, void *u) { app_on_notify(kind, d, n); }

static void demo_set(bool on) {
    if (on == demo) return;
    demo = on;
    if (on) {
        if (g_app.link == LINK_STREAMING) app_link_down("strap changed");
        /* from zero each time: it makes every sample since its start, so a start at boot
         * would mean catching up hours in one go */
        synth_h10_init(esp_random(), plat_wall_ns(), synth_notify, NULL);
        demo_t0 = plat_mono_ns() / 1e9;
        rec_device_t dev = {.name = "Polar H10 DEMO0001", .address = "demo", .battery = 82};
        g_app.rssi = -55;
        app_link_up(&dev);
    } else if (g_app.link == LINK_STREAMING) {
        app_link_down("strap changed");
    }
}

/* ---------- public ---------- */

void ble_h10_init(void) {
    q = xQueueCreateWithCaps(48, sizeof(ev_t), MALLOC_CAP_SPIRAM);   /* 12 KB, not internal RAM */
    if (nimble_port_init() != ESP_OK) {
        ESP_LOGE(TAG, "NimBLE init failed");
        return;
    }
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_att_set_preferred_mtu(247);
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    ble_h10_select(g_settings.strap_address);
}

void ble_h10_select(const char *address) {
    if (!strcmp(address, "demo")) {
        target[0] = 0;
        if (conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        demo_set(true);
        return;
    }
    demo_set(false);
    if (strcmp(target, address)) {
        snprintf(target, sizeof target, "%s", address);
        if (conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
        retry_at_ms = 0;
    }
}

/* main task: hand over queued data, keep the link up, refresh battery and RSSI */
void ble_h10_poll(void) {
    if (demo) {
        ev_t old;   /* what the real strap still had queued */
        while (q && xQueueReceive(q, &old, 0) == pdTRUE) {}
        synth_h10_advance(plat_mono_ns() / 1e9 - demo_t0);
        return;
    }
    ev_t ev;
    while (q && xQueueReceive(q, &ev, 0) == pdTRUE) {
        switch (ev.kind) {
        case EV_DATA_PMD: app_on_notify(1, ev.data, ev.len); break;
        case EV_DATA_HR: app_on_notify(2, ev.data, ev.len); break;
        case EV_BATTERY: g_app.strap.battery = ev.data[0]; break;
        case EV_UP: {
            rec_device_t dev = {.battery = g_app.strap.battery};
            snprintf(dev.name, sizeof dev.name, "%s", g_settings.strap_name[0] ? g_settings.strap_name : "Polar H10");
            snprintf(dev.address, sizeof dev.address, "%s", target);
            app_link_up(&dev);
            break;
        }
        case EV_DOWN: app_link_down("link lost"); break;
        }
    }
    uint32_t t = now_ms();
    if (!synced) return;
    if (conn == BLE_HS_CONN_HANDLE_NONE && !connecting && target[0] && (int32_t)(t - retry_at_ms) >= 0) {
        if (g_app.link == LINK_SEARCHING) g_app.link = LINK_CONNECTING;
        try_connect();
    }
    if (want_scan && !connecting && !ble_gap_disc_active()) start_scan();

    static uint32_t rssi_t, bat_t;
    if (streaming && t - rssi_t >= 2000) {
        rssi_t = t;
        int8_t r;
        if (ble_gap_conn_rssi(conn, &r) == 0) g_app.rssi = r;
    }
    if (streaming && h.bat && t - bat_t >= 300000) {
        bat_t = t;
        ble_gattc_read(conn, h.bat, on_battery, NULL);
    }
}

void plat_ble_scan(bool on) {
    want_scan = on;
    if (on) {
        portENTER_CRITICAL(&seen_mux);
        n_seen = 0;
        portEXIT_CRITICAL(&seen_mux);
    } else if (synced && ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }
}

int plat_ble_scan_results(plat_ble_dev_t *out, int max) {
    int n = 0;
    uint32_t t = now_ms();
    portENTER_CRITICAL(&seen_mux);
    for (int i = 0; i < n_seen && n < max; i++)
        if (t - seen[i].seen_ms < 15000) out[n++] = seen[i].d;
    portEXIT_CRITICAL(&seen_mux);
    /* the connected strap does not advertise: keep it on the list */
    if (streaming && n < max) {
        bool listed = false;
        for (int i = 0; i < n; i++) listed |= !strcmp(out[i].address, target);
        if (!listed) {
            plat_ble_dev_t d = {.rssi = g_app.rssi};
            snprintf(d.name, sizeof d.name, "%s", g_settings.strap_name[0] ? g_settings.strap_name : "Polar H10");
            snprintf(d.address, sizeof d.address, "%s", target);
            out[n++] = d;
        }
    }
    return n;
}

void plat_ble_select(const char *address) { ble_h10_select(address); }
