#include "update.h"

#ifdef FISH_QEMU
bool update_prepare_network(void) { return false; }
FishUpdate update_status(void) { return FISH_UPDATE_UNAVAILABLE; }
void update_request(nvs_handle_t flash) { (void)flash; }
bool update_wifi_config(nvs_handle_t flash, const char *input) { (void)flash; (void)input; return false; }
void update_confirm_boot(void) {}
#else
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_https_ota.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#ifndef FISH_PANEL
#define FISH_PANEL 0
#endif
#if FISH_PANEL == 0
#define PANEL_ASSET "240"
#elif FISH_PANEL == 1
#define PANEL_ASSET "135"
#elif FISH_PANEL == 2
#define PANEL_ASSET "172"
#endif
#if FISH_BATTERY
#define BATTERY_ASSET "-battery"
#else
#define BATTERY_ASSET ""
#endif

#define UPDATE_URL "https://github.com/Astonikum/fishery/releases/latest/download/fishery-" PANEL_ASSET BATTERY_ASSET ".bin"
static const char *tag = "fishery-update";
static atomic_int status = FISH_UPDATE_IDLE;
static wifi_config_t connection;
static EventGroupHandle_t network;
enum { GOT_IP = BIT0, DISCONNECTED = BIT1 };
static bool network_initialized;

FishUpdate update_status(void)
{
    return atomic_load(&status);
}

bool update_wifi_config(nvs_handle_t flash, const char *input)
{
    FishUpdate state = update_status();
    if (state == FISH_UPDATE_CHECKING || state == FISH_UPDATE_INSTALLING) return false;
    const char *separator = strchr(input, '|');
    if (!separator) return false;
    size_t ssid = separator - input, password = strlen(separator + 1);
    wifi_config_t config = {0};
    if (!ssid || ssid > sizeof(config.sta.ssid) ||
        (password && password < 8) || password >= sizeof(config.sta.password)) return false;
    memcpy(config.sta.ssid, input, ssid);
    memcpy(config.sta.password, separator + 1, password);
    config.sta.threshold.authmode = password ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    if (nvs_set_blob(flash, "wifi_sta", &config, sizeof(config)) != ESP_OK || nvs_commit(flash) != ESP_OK)
        return false;
    atomic_store(&status, FISH_UPDATE_IDLE);
    return true;
}

static void network_event(void *arg, esp_event_base_t base, int32_t event, void *data)
{
    (void)arg;
    (void)data;
    if (base == IP_EVENT && event == IP_EVENT_STA_GOT_IP)
        xEventGroupSetBits(network, GOT_IP);
    else if (base == WIFI_EVENT && event == WIFI_EVENT_STA_DISCONNECTED)
        xEventGroupSetBits(network, DISCONNECTED);
}

static esp_err_t init_network(void)
{
    if (network_initialized) return ESP_OK;
    network = xEventGroupCreate();
    if (!network) return ESP_ERR_NO_MEM;
    esp_err_t err = esp_netif_init();
    if (err == ESP_OK) err = esp_event_loop_create_default();
    if (err == ESP_OK && !esp_netif_create_default_wifi_sta()) err = ESP_FAIL;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    init.nvs_enable = 0;
    if (err == ESP_OK) err = esp_wifi_init(&init);
    if (err == ESP_OK) err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, network_event, NULL);
    if (err == ESP_OK) err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, network_event, NULL);
    network_initialized = err == ESP_OK;
    return err;
}

bool update_prepare_network(void)
{
    FishUpdate state = update_status();
    return state != FISH_UPDATE_CHECKING && state != FISH_UPDATE_INSTALLING && init_network() == ESP_OK;
}

static bool newer(const char *candidate, const char *current)
{
    unsigned a[3], b[3];
    char extra;
    if (sscanf(candidate, "%u.%u.%u%c", &a[0], &a[1], &a[2], &extra) != 3 ||
        sscanf(current, "%u.%u.%u%c", &b[0], &b[1], &b[2], &extra) != 3)
        return false;
    for (int i = 0; i < 3; ++i)
        if (a[i] != b[i]) return a[i] > b[i];
    return false;
}

static FishUpdate download(bool install)
{
    const esp_http_client_config_t http = {
        .url = UPDATE_URL, .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 12000, .keep_alive_enable = true,
    };
    const esp_https_ota_config_t config = {.http_config = &http};
    esp_https_ota_handle_t ota;
    esp_err_t error = esp_https_ota_begin(&config, &ota);
    if (error != ESP_OK) {
        ESP_LOGW(tag, "Open release: %s", esp_err_to_name(error));
        return FISH_UPDATE_FAILED;
    }

    esp_app_desc_t candidate;
    const esp_app_desc_t *running = esp_app_get_description();
    error = esp_https_ota_get_img_desc(ota, &candidate);
    if (error != ESP_OK ||
        !memchr(candidate.version, 0, sizeof(candidate.version)) ||
        strncmp(candidate.project_name, running->project_name, sizeof(candidate.project_name)) != 0) {
        esp_https_ota_abort(ota);
        return FISH_UPDATE_FAILED;
    }
    bool available = newer(candidate.version, running->version);
    if (!available || !install) {
        esp_https_ota_abort(ota);
        return available ? FISH_UPDATE_AVAILABLE : FISH_UPDATE_CURRENT;
    }
    do {
        error = esp_https_ota_perform(ota);
    } while (error == ESP_ERR_HTTPS_OTA_IN_PROGRESS);
    if (error != ESP_OK || !esp_https_ota_is_complete_data_received(ota)) {
        esp_https_ota_abort(ota);
        return FISH_UPDATE_FAILED;
    }
    if (esp_https_ota_finish(ota) == ESP_OK) esp_restart();
    return FISH_UPDATE_FAILED;
}

static void run_update(void *argument)
{
    bool install = argument != NULL;
    FishUpdate result = FISH_UPDATE_FAILED;
    if (init_network() == ESP_OK && esp_wifi_set_config(WIFI_IF_STA, &connection) == ESP_OK) {
        xEventGroupClearBits(network, GOT_IP | DISCONNECTED);
        if (esp_wifi_start() == ESP_OK) {
            EventBits_t bits = esp_wifi_connect() == ESP_OK ?
                xEventGroupWaitBits(network, GOT_IP | DISCONNECTED, pdFALSE, pdFALSE, pdMS_TO_TICKS(15000)) : 0;
            result = FISH_UPDATE_NO_WIFI;
            if (bits & GOT_IP) {
                esp_sntp_config_t time = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
                if (esp_netif_sntp_init(&time) == ESP_OK) {
                    result = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(12000)) == ESP_OK ?
                        download(install) : FISH_UPDATE_FAILED;
                    esp_netif_sntp_deinit();
                } else result = FISH_UPDATE_FAILED;
            }
            esp_wifi_stop();
        }
    }
    atomic_store(&status, result);
    vTaskDelete(NULL);
}

void update_request(nvs_handle_t flash)
{
    FishUpdate state = update_status();
    if (state == FISH_UPDATE_UNAVAILABLE || state == FISH_UPDATE_CHECKING || state == FISH_UPDATE_INSTALLING) return;
    if (!esp_ota_get_next_update_partition(NULL)) {
        atomic_store(&status, FISH_UPDATE_UNAVAILABLE);
        return;
    }
    size_t size = sizeof(connection);
    if (nvs_get_blob(flash, "wifi_sta", &connection, &size) != ESP_OK || size != sizeof(connection)) {
        atomic_store(&status, FISH_UPDATE_NO_WIFI);
        return;
    }
    bool install = state == FISH_UPDATE_AVAILABLE;
    atomic_store(&status, install ? FISH_UPDATE_INSTALLING : FISH_UPDATE_CHECKING);
    if (xTaskCreate(run_update, "fishery_update", 8192, install ? &connection : NULL, 3, NULL) != pdPASS)
        atomic_store(&status, FISH_UPDATE_FAILED);
}

void update_confirm_boot(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
        state == ESP_OTA_IMG_PENDING_VERIFY)
        esp_ota_mark_app_valid_cancel_rollback();
}
#endif
