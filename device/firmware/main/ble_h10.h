/* Polar H10 over BLE (NimBLE central); see ble_h10.c. */
#pragma once

void ble_h10_init(void);                  /* after settings_load() */
void ble_h10_select(const char *address); /* "" none, "demo" the synthetic strap */
void ble_h10_poll(void);                  /* main task, every loop */
