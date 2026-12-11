#include "settings.h"
#include "esp_wifi_types.h"
#include <string.h>

_Static_assert(sizeof(DeviceConfig) == 19, "Stable v1 flash representation");

enum { CONFIG_VERSION = 1, NETWORK_VERSION = 1, NETWORK_BYTES = 2 + WIFI_SETTINGS_MAX * (2 + 32 + 63) };

DeviceConfig config_defaults(int panel, bool battery, bool simulated)
{
    static const uint8_t x[] = {0, 52, 34}, y[] = {0, 40, 0};
    return (DeviceConfig){
        .version = CONFIG_VERSION, .panel = panel,
        .flags = (battery || simulated ? CFG_BATTERY : 0) | (simulated ? CFG_BATTERY_FIXED : 0),
        .display_flags = LCD_INVERT, .battery_pin = 34, .battery_value = 100,
        .spi_mhz = 24, .x_gap = x[panel], .y_gap = y[panel],
        .lcd_pins = {18, 23, 5, 16, 17, 21}, .key_pins = {25, 26, 27},
    };
}

int battery_adc_channel(int gpio)
{
    static const int gpio_by_channel[] = {36, 37, 38, 39, 32, 33, 34, 35};
    for (int i = 0; i < (int)(sizeof(gpio_by_channel) / sizeof(*gpio_by_channel)); ++i)
        if (gpio_by_channel[i] == gpio) return i;
    return -1;
}

static bool claim_pin(int pin, bool output, uint64_t *pins)
{
    if (pin < 0 || pin > (output ? 33 : 39) || pin == 1 || pin == 3 ||
        (pin >= 6 && pin <= 11) || pin == 20 || pin == 24 || (pin >= 28 && pin <= 31)) return false;
    uint64_t bit = UINT64_C(1) << pin;
    if (*pins & bit) return false;
    *pins |= bit;
    return true;
}

bool config_valid(const DeviceConfig *c)
{
    if (c->version != CONFIG_VERSION || c->panel > 2 || c->flags & ~7u ||
        c->display_flags & ~63u || c->key_flags & ~63u || c->battery_value > 100 ||
        c->spi_mhz < 1 || c->spi_mhz > 40 ||
        (c->battery_pin != -1 && battery_adc_channel(c->battery_pin) < 0)) return false;
    uint64_t pins = 0;
    for (int i = 0; i < LCD_PIN_COUNT; ++i) {
        int pin = c->lcd_pins[i];
        if (pin == -1 && (i == LCD_PIN_CS || i == LCD_PIN_RST || i == LCD_PIN_BL)) continue;
        if (!claim_pin(pin, true, &pins)) return false;
    }
    for (int i = 0; i < 3; ++i) {
        int pin = c->key_pins[i];
        if (pin == -1) continue;
        // Two bits per button: active-high and external bias.
        if (pin >= 34 && !(c->key_flags & (2u << (2 * i)))) return false;
        if (!claim_pin(pin, false, &pins)) return false;
    }
    return !(c->flags & CFG_BATTERY) || (c->flags & CFG_BATTERY_FIXED) ||
           (battery_adc_channel(c->battery_pin) >= 0 && claim_pin(c->battery_pin, false, &pins));
}

esp_err_t config_load(nvs_handle_t flash, DeviceConfig *config)
{
    DeviceConfig stored;
    size_t size = sizeof(stored);
    esp_err_t error = nvs_get_blob(flash, "device_cfg", &stored, &size);
    if (error != ESP_OK) return error;
    if (size != sizeof(stored) || !config_valid(&stored)) return ESP_ERR_INVALID_STATE;
    *config = stored;
    return ESP_OK;
}

esp_err_t config_save(nvs_handle_t flash, const DeviceConfig *config)
{
    if (!config_valid(config)) return ESP_ERR_INVALID_ARG;
    esp_err_t error = nvs_set_blob(flash, "device_cfg", config, sizeof(*config));
    return error == ESP_OK ? nvs_commit(flash) : error;
}

static bool network_valid(const SavedNetwork *entry)
{
    size_t ssid = strnlen(entry->ssid, sizeof(entry->ssid));
    size_t password = strnlen(entry->password, sizeof(entry->password));
    return ssid > 0 && ssid <= 32 && password <= 63 && (password == 0 || password >= 8);
}

esp_err_t networks_load(nvs_handle_t flash, SavedNetworks *list)
{
    uint8_t bytes[NETWORK_BYTES];
    size_t size = sizeof(bytes);
    esp_err_t error = nvs_get_blob(flash, "wifi_list", bytes, &size);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        wifi_config_t legacy;
        size_t legacy_size = sizeof(legacy);
        error = nvs_get_blob(flash, "wifi_sta", &legacy, &legacy_size);
        if (error == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;
        if (error != ESP_OK) return error;
        if (legacy_size != sizeof(legacy)) return ESP_ERR_INVALID_STATE;
        SavedNetworks migrated = {.count = 1};
        memcpy(migrated.entries[0].ssid, legacy.sta.ssid, sizeof(legacy.sta.ssid));
        memcpy(migrated.entries[0].password, legacy.sta.password, sizeof(legacy.sta.password));
        if (!network_valid(&migrated.entries[0])) return ESP_ERR_INVALID_STATE;
        *list = migrated;
        return networks_save(flash, list);
    }
    if (error != ESP_OK) return error;
    if (size < 2 || bytes[0] != NETWORK_VERSION || bytes[1] > WIFI_SETTINGS_MAX) return ESP_ERR_INVALID_STATE;
    SavedNetworks next = {.count = bytes[1]};
    size_t cursor = 2;
    for (int i = 0; i < next.count; ++i) {
        if (size - cursor < 2) return ESP_ERR_INVALID_STATE;
        size_t ssid = bytes[cursor++], password = bytes[cursor++];
        if (ssid > 32 || password > 63 || size - cursor < ssid + password ||
            memchr(bytes + cursor, 0, ssid + password)) return ESP_ERR_INVALID_STATE;
        memcpy(next.entries[i].ssid, bytes + cursor, ssid);
        cursor += ssid;
        memcpy(next.entries[i].password, bytes + cursor, password);
        cursor += password;
        if (!network_valid(&next.entries[i])) return ESP_ERR_INVALID_STATE;
    }
    if (cursor != size) return ESP_ERR_INVALID_STATE;
    *list = next;
    return ESP_OK;
}

esp_err_t networks_save(nvs_handle_t flash, const SavedNetworks *list)
{
    if (list->count > WIFI_SETTINGS_MAX) return ESP_ERR_INVALID_ARG;
    uint8_t bytes[NETWORK_BYTES] = {NETWORK_VERSION, list->count};
    size_t size = 2;
    for (int i = 0; i < list->count; ++i) {
        const SavedNetwork *entry = &list->entries[i];
        if (!network_valid(entry)) return ESP_ERR_INVALID_ARG;
        size_t ssid = strlen(entry->ssid), password = strlen(entry->password);
        bytes[size++] = ssid;
        bytes[size++] = password;
        memcpy(bytes + size, entry->ssid, ssid);
        size += ssid;
        memcpy(bytes + size, entry->password, password);
        size += password;
    }
    esp_err_t error = nvs_set_blob(flash, "wifi_list", bytes, size);
    return error == ESP_OK ? nvs_commit(flash) : error;
}
