/* USB to the computer: a disk with the recordings, and a serial port.
 *
 * The board's USB socket goes to the S3's USB-OTG controller (TinyUSB) instead of the
 * built-in USB-Serial-JTAG, so the device can be a mass-storage disk. It shows two
 * things to the computer:
 *  - a disk: the "storage" partition (FAT, /data on the device). The device and the
 *    computer never have it at the same time: when a computer is connected and nothing
 *    is being recorded, the device lets go of it and the computer sees the disk. When
 *    the computer ejects it or the cable comes out, the device takes it back. While a
 *    recording runs the disk stays with the device ("Levy avautuu, kun tallennus päättyy").
 *  - a serial port: the log, and one-line commands
 *      T<unix seconds>[.frac]  set the clock (tools/set_clock.py)
 *      ?                       clock source and time
 *      L / M                   list sessions with sizes / print the newest meta.json
 *      R                       restart
 *      B                       restart into the ROM download mode, for flashing
 *                              (tools/flash.sh sends it, then runs idf.py flash)
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <dirent.h>

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "soc/rtc_cntl_reg.h"
#include "diskio_wl.h"
#include "ff.h"
#include "tinyusb.h"
#include "tusb_cdc_acm.h"
#include "tusb_console.h"
#include "tusb_msc_storage.h"
#include "wear_levelling.h"

#include "board.h"
#include "platform.h"
#include "recorder.h"
#include "session_store.h"
extern const char *recorder_resume_note;
#include "usb_link.h"

static const char *TAG = "usb";
#define DATA_ROOT "/data"

static bool ready;
static volatile bool line_ready;
static char line_buf[48];
static int line_n;
static bool ejected;    /* the computer ejected the disk: keep it on the device until unplugged */

/* ---------- commands ---------- */

/* Where the main loop is: set by main.c, read by '!' from the TinyUSB task, so a hang
 * shows where it hangs. */
volatile const char *g_main_stage = "boot";
volatile uint32_t g_main_loops;

/* answer on the serial port directly (stdio may be wedged by the log) */
static void say(const char *fmt, ...) {
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof b - 1) n = sizeof b - 1;
    tinyusb_cdcacm_write_queue(TINYUSB_CDC_ACM_0, (const uint8_t *)b, n);
    tinyusb_cdcacm_write_flush(TINYUSB_CDC_ACM_0, 0);
}

void plat_clock_set_from_usb(double unix_s);   /* platform_esp.c */
bool plat_clock_is_build(void);

/* B: hand the USB socket to the ESP32's own USB-Serial-JTAG and keep running. Then
 * esptool (idf.py flash) resets the chip into download mode through it, as on any
 * ESP32-S3 board. (A restart from software does not work on this board: the ROM does
 * not take the forced download mode after it, and the BOOT pin is only read when the
 * PMIC powers the chip up.) Run from the main loop: from the TinyUSB task
 * tinyusb_driver_uninstall() would delete the calling task. */
static volatile bool handed_over;
static void download_task(void *arg) {
    vTaskDelay(pdMS_TO_TICKS(100));   /* let "OK B" go out */
    tinyusb_msc_storage_mount(DATA_ROOT);   /* the disk back to the device, if the computer had it */
    ready = false;                    /* usb_link_* leave TinyUSB alone from now on */
    esp_tusb_deinit_console(TINYUSB_CDC_ACM_0);   /* the log must not go to a CDC that is gone */
    tinyusb_driver_uninstall();
    CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG, RTC_CNTL_SW_HW_USB_PHY_SEL);
    handed_over = true;
    ESP_LOGI(TAG, "USB to USB-Serial-JTAG: ready for idf.py flash");
}

static void restart_task(void *arg) {
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
}

/* B: done by the main loop (usb_link_poll), the path that worked; a main loop that
 * is stuck is restarted by its watchdog anyway, and then B works again */
static volatile bool download_req;
static void reboot_to_download(void) {
    say("OK B\n");
    download_req = true;
}

static void run_line(char *l) {
    clearerr(stdout);
    if (l[0] == 'T') {
        double t = atof(l + 1);
        if (t < 1735689600.0) {
            printf("ERR time\n");
        } else {
            plat_clock_set_from_usb(t);
            printf("OK T%lld\n", (long long)t);
        }
    } else if (l[0] == '?') {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        board_battery_t bb = board_battery();
        printf("OK clock %s %lld free %llu total %llu rec %d resume %s vbus %d chg %d bat %d host %d susp %d\n",
               plat_clock_is_build() ? "build" : "usb", (long long)tv.tv_sec,
               (unsigned long long)plat_storage_free_bytes(), (unsigned long long)plat_storage_total_bytes(),
               recorder_active(), recorder_resume_note, bb.vbus, bb.charging, bb.pct, usb_link_host(), tud_suspended());
    } else if (l[0] == 'L' || l[0] == 'M') {   /* sessions with sizes / the newest meta.json */
        DIR *d = opendir(DATA_ROOT "/sessions");
        char newest[64] = "";
        struct dirent *e;
        while (d && (e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            if (strcmp(e->d_name, newest) > 0) snprintf(newest, sizeof newest, "%s", e->d_name);
            if (l[0] == 'L') {
                char p[160];
                long tot = 0;
                DIR *s2;
                snprintf(p, sizeof p, DATA_ROOT "/sessions/%s", e->d_name);
                if ((s2 = opendir(p))) {
                    struct dirent *f;
                    while ((f = readdir(s2))) {
                        char fp[240];
                        struct stat st;
                        snprintf(fp, sizeof fp, "%s/%s", p, f->d_name);
                        if (stat(fp, &st) == 0 && S_ISREG(st.st_mode)) tot += st.st_size;
                    }
                    closedir(s2);
                }
                printf("%s %ld\n", e->d_name, tot);
            }
        }
        if (d) closedir(d);
        if (l[0] == 'M' && l[1] && session_id_valid(l + 1)) snprintf(newest, sizeof newest, "%s", l + 1);   /* M<id> */
        if (l[0] == 'M' && newest[0]) {
            char p[160];
            snprintf(p, sizeof p, DATA_ROOT "/sessions/%s/meta.json", newest);
            FILE *f = fopen(p, "r");
            char b[256];
            size_t n;
            while (f && (n = fread(b, 1, sizeof b, f)) > 0) fwrite(b, 1, n, stdout);
            if (f) fclose(f);
        }
        printf("OK %c\n", l[0]);
    }
    fflush(stdout);
}

/* TinyUSB task: collect a line; the main loop runs it */
static void cdc_rx(int itf, cdcacm_event_t *event) {
    uint8_t b[64];
    size_t n = 0;
    if (tinyusb_cdcacm_read(itf, b, sizeof b, &n) != ESP_OK) return;
    /* these work even if the main loop is stuck */
    if (n >= 1 && (b[0] == 'B' || b[0] == 'R' || b[0] == '!') && (n == 1 || b[1] == '\n' || b[1] == '\r')) {
        if (b[0] == 'B') {
            reboot_to_download();
            return;
        }
        if (b[0] == 'R') {
            say("OK R\n");
            xTaskCreatePinnedToCore(restart_task, "rs", 4096, NULL, 20, NULL, 0);
        }
        say("OK main %s loops %u\n", (const char *)g_main_stage, (unsigned)g_main_loops);
        return;
    }
    for (size_t i = 0; i < n; i++) {
        if (line_ready) break;   /* one line at a time */
        if (b[i] == '\n' || b[i] == '\r') {
            if (line_n) {
                line_buf[line_n] = 0;
                line_ready = true;
            }
            line_n = 0;
        } else if (line_n < (int)sizeof line_buf - 1) {
            line_buf[line_n++] = (char)b[i];
        }
    }
}

/* ---------- disk ---------- */

static void mount_changed(tinyusb_msc_event_t *e) {
    ESP_LOGI(TAG, "disk %s", e->mount_changed_data.is_mounted ? "with the device" : "with the computer");
}

bool usb_link_init(void) {
    wl_handle_t wl;
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, "storage");
    if (!p || wl_mount(p, &wl) != ESP_OK) {
        ESP_LOGE(TAG, "storage partition");
        return false;
    }
    const tinyusb_msc_spiflash_config_t mc = {
        .wl_handle = wl,
        .callback_mount_changed = mount_changed,
        .mount_config = {.format_if_mount_failed = true, .max_files = 8, .allocation_unit_size = 4096},
    };
    if (tinyusb_msc_storage_init_spiflash(&mc) != ESP_OK || tinyusb_msc_storage_mount(DATA_ROOT) != ESP_OK) {
        ESP_LOGE(TAG, "storage mount");
        return false;
    }
    /* the name the computer shows for the disk (instead of "NO NAME") */
    char label[24] = "", drv[16], set[32];
    snprintf(drv, sizeof drv, "%u:", (unsigned)ff_diskio_get_pdrv_wl(wl));
    snprintf(set, sizeof set, "%sOPENHOLTER", drv);
    if (f_getlabel(drv, label, NULL) == FR_OK && strcmp(label, "OPENHOLTER")) f_setlabel(set);
    const tinyusb_config_t tc = {0};   /* descriptors from Kconfig: one CDC + one MSC */
    if (tinyusb_driver_install(&tc) != ESP_OK) {
        ESP_LOGE(TAG, "TinyUSB");
        return true;   /* the disk still works on the device */
    }
    const tinyusb_config_cdcacm_t cc = {
        .usb_dev = TINYUSB_USBDEV_0,
        .cdc_port = TINYUSB_CDC_ACM_0,
        .callback_rx = cdc_rx,
    };
    tusb_cdc_acm_init(&cc);
    esp_tusb_init_console(TINYUSB_CDC_ACM_0);   /* the log and printf go to the serial port */
    ready = true;
    return true;
}

/* A computer is there. Unplugged on battery, TinyUSB never sees a disconnect (no VBUS
 * sense on this board): the bus just goes suspended, and tud_mounted() stays true. A
 * suspended bus counts only while the PMIC still sees USB power (a sleeping computer). */
bool usb_link_host(void) {
    if (!ready || !tud_mounted()) return false;
    return !tud_suspended() || board_battery().vbus;
}

bool usb_link_disk_with_computer(void) { return ready && tinyusb_msc_storage_in_use_by_usb_host(); }

void usb_link_poll(void) {
    if (download_req && !handed_over) download_task(NULL);
    if (line_ready) {
        run_line(line_buf);
        line_ready = false;
    }
    if (!ready) return;
    /* No VBUS sense pin on this board, and on its battery the device stays powered when
     * the cable comes out: the USB controller never learns of it and does not answer the
     * next plug-in. The PMIC sees USB power: cable out = detach, cable in = attach again. */
    static int8_t had_vbus = -1;
    bool vbus = board_battery().vbus;
    if (board_battery().pct >= 0 && vbus != had_vbus) {
        if (had_vbus >= 0) {
            ESP_LOGI(TAG, "USB power %s", vbus ? "in: attach" : "out: detach");
            tud_disconnect();
            if (vbus) {
                vTaskDelay(pdMS_TO_TICKS(20));
                tud_connect();
            }
        }
        had_vbus = vbus;
    }
    bool host = usb_link_host();
    bool with_pc = tinyusb_msc_storage_in_use_by_usb_host();
    static bool was_with_pc;
    if (was_with_pc && !with_pc && host) ejected = true;   /* ejected on the computer */
    if (!host) ejected = false;
    was_with_pc = with_pc;

    /* the device takes the disk back only through TinyUSB's own callbacks (unplug:
     * tud_umount_cb, eject: tud_msc_start_stop_cb), never from here: mounting from two
     * tasks at once would corrupt the FATFS state */
    if (host && !with_pc && !ejected && !recorder_active() && !tud_suspended()) {
        if (tinyusb_msc_storage_unmount() == ESP_OK) ESP_LOGI(TAG, "disk to the computer");
    }
    /* The board runs on its battery, so the USB controller may not notice the cable
     * coming out (no VBUS sense): the PMIC does. No USB power: the disk comes back. */
    static uint32_t since;   /* cable out since (ms), 0 = not out */
    if (!(with_pc && !board_battery().vbus)) since = 0;
    else {
        uint32_t now = (uint32_t)(plat_mono_ns() / 1000000ULL) | 1;
        if (!since) since = now;
        if (now - since > 2000) {
            tinyusb_msc_storage_mount(DATA_ROOT);
            ESP_LOGI(TAG, "cable out: disk back to the device");
            since = 0;
        }
    }
}
