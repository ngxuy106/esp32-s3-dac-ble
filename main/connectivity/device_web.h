#pragma once
#include <stdbool.h>
#include <stdatomic.h>

void device_web_start(atomic_bool *ble_connected);
bool device_web_station_connected(void);
void device_web_record_channel(int channel, int frequency_hz, int amplitude_percent, const char *source);
