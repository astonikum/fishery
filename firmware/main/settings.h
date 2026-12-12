#ifndef FISHERY_SETTINGS_H
#define FISHERY_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>
#include "nvs.h"

#include "board.h"

enum { WIFI_SETTINGS_MAX = 4 };

typedef struct {
    char ssid[33], password[64];
} SavedNetwork;

typedef struct {
    uint8_t count;
    SavedNetwork entries[WIFI_SETTINGS_MAX];
} SavedNetworks;

DeviceConfig config_defaults(int panel, bool battery, bool simulated);
bool config_valid(const DeviceConfig *config);
esp_err_t config_load(nvs_handle_t flash, DeviceConfig *config);
esp_err_t config_save(nvs_handle_t flash, const DeviceConfig *config);
esp_err_t networks_load(nvs_handle_t flash, SavedNetworks *list);
esp_err_t networks_save(nvs_handle_t flash, const SavedNetworks *list);
int battery_adc_channel(int gpio);

#endif
