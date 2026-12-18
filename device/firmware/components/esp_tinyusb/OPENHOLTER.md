# Local copy of espressif/esp_tinyusb 1.7.6

Two changes, both in tusb_msc_storage.c:
- tud_mount_cb() does not hand the disk to the computer: the app does (firmware/main/usb_link.c),
  never while a recording runs.
- mount/unmount take a recursive mutex: they are called from the TinyUSB task (callbacks) and
  from the app's main task.
