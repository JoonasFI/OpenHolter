/* USB to the computer: the recordings disk and a serial port; see usb_link.c. */
#pragma once
#include <stdbool.h>

bool usb_link_init(void);               /* mounts /data; before anything uses it */
void usb_link_poll(void);               /* main task, every loop */
bool usb_link_host(void);               /* a computer has the device enumerated */
bool usb_link_disk_with_computer(void); /* the computer has the disk: /data is gone */
