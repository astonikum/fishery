#include "update.h"

#ifdef FISH_QEMU
bool update_prepare_network(void) { return false; }
FishUpdate update_status(void) { return FISH_UPDATE_UNAVAILABLE; }
bool update_busy(void) { return false; }
void update_request(int panel) { (void)panel; }
void update_set_networks(const SavedNetworks *saved) { (void)saved; }
void update_poll(int64_t now) { (void)now; }
void update_release_network(void) {}
void update_confirm_boot(void) {}
#else
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_https_ota.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include <time.h>
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#ifdef FISH_DEV
#define BIN_SUFFIX "-dev.bin"
#else
#define BIN_SUFFIX ".bin"
#endif
static const char *const urls[] = {
    "https://github.com/Astonikum/fishery/releases/latest/download/fishery-240" BIN_SUFFIX,
    "https://github.com/Astonikum/fishery/releases/latest/download/fishery-135" BIN_SUFFIX,
    "https://github.com/Astonikum/fishery/releases/latest/download/fishery-172" BIN_SUFFIX,
};
static const char *tag = "fishery-update";
static atomic_int status = FISH_UPDATE_IDLE;
static SavedNetworks wifi_list;
static atomic_uint disconnect_count;
static atomic_bool checking_internet, online;
static int64_t next_check;
static bool radio_owns_wifi, station_started, connecting;
static int network_index;
static int64_t network_deadline, retry_at;
static EventGroupHandle_t network;
enum { GOT_IP = BIT0, DISCONNECTED = BIT1 };
static bool network_initialized;
static esp_err_t network_init_error;

FishUpdate update_status(void)
{
    return atomic_load(&status);
}

bool update_busy(void)
{
    FishUpdate state = update_status();
    return state == FISH_UPDATE_CHECKING || state == FISH_UPDATE_INSTALLING;
}

static void stop_station(void)
{
    atomic_fetch_add(&disconnect_count, 1);
    atomic_store(&online, false);
    next_check = 0;
    if (station_started) esp_wifi_stop();
    station_started = connecting = false;
    if (network) xEventGroupClearBits(network, GOT_IP | DISCONNECTED);
}

void update_set_networks(const SavedNetworks *saved)
{
    stop_station();
    wifi_list = *saved;
    network_index = 0;
    retry_at = 0;
}

static void network_event(void *arg, esp_event_base_t base, int32_t event, void *data)
{
    (void)arg;
    (void)data;
    if (base == IP_EVENT && event == IP_EVENT_STA_GOT_IP) {
        xEventGroupClearBits(network, DISCONNECTED);
        xEventGroupSetBits(network, GOT_IP);
    } else if (base == WIFI_EVENT && event == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(network, GOT_IP);
        xEventGroupSetBits(network, DISCONNECTED);
        atomic_fetch_add(&disconnect_count, 1);
        atomic_store(&online, false);
    }
}

static esp_err_t init_network(void)
{
    if (network_initialized) return ESP_OK;
    if (network_init_error != ESP_OK) return network_init_error;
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
    network_init_error = err;
    if (err != ESP_OK) ESP_LOGW(tag, "Wi-Fi initialization: %s", esp_err_to_name(err));
    return err;
}

bool update_lan_available(void)
{
    return station_started && (xEventGroupGetBits(network) & GOT_IP);
}

bool update_internet_available(void)
{
    return update_lan_available() && atomic_load(&online);
}

// DNS and HTTP can block for seconds. Never run either in the display loop.
static void probe_internet(void *arg)
{
    unsigned generation = (uintptr_t)arg;
    const esp_http_client_config_t config = {
        .url = "http://connectivitycheck.gstatic.com/generate_204",
        .timeout_ms = 4000, .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    bool ok = client && esp_http_client_perform(client) == ESP_OK &&
              esp_http_client_get_status_code(client) == 204;
    if (client) esp_http_client_cleanup(client);
    if (generation == atomic_load(&disconnect_count)) atomic_store(&online, ok);
    atomic_store(&checking_internet, false);
    vTaskDelete(NULL);
}

void update_poll(int64_t now)
{
    if (radio_owns_wifi || !wifi_list.count || now < retry_at) return;
    if (!station_started) {
        if (init_network() != ESP_OK || esp_wifi_start() != ESP_OK) {
            retry_at = now + 5000000;
            return;
        }
        station_started = true;
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    }

    EventBits_t bits = xEventGroupGetBits(network);
    if (bits & GOT_IP) {
        static bool started;
        if (!started) {
            esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
            started = esp_netif_sntp_init(&config) == ESP_OK;
        }
        if (now >= next_check && !update_busy() && !atomic_load(&checking_internet)) {
            next_check = now + 30000000;
            atomic_store(&checking_internet, true);
            void *generation = (void *)(uintptr_t)atomic_load(&disconnect_count);
            if (xTaskCreate(probe_internet, "internet", 4096, generation, 2, NULL) != pdPASS)
                atomic_store(&checking_internet, false);
        }
        return;
    }
    next_check = 0;
    if (connecting) {
        if (!(bits & DISCONNECTED) && now < network_deadline) return;
        if (!(bits & DISCONNECTED)) esp_wifi_disconnect();
        connecting = false;
        network_index = (network_index + 1) % wifi_list.count;
        retry_at = now + (network_index == 0 ? 3000000 : 500000);
        return;
    }

    const SavedNetwork *saved = &wifi_list.entries[network_index];
    wifi_config_t config = {0};
    memcpy(config.sta.ssid, saved->ssid, strlen(saved->ssid));
    memcpy(config.sta.password, saved->password, strlen(saved->password));
    config.sta.threshold.authmode = saved->password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    xEventGroupClearBits(network, GOT_IP | DISCONNECTED);
    connecting = true;
    network_deadline = now + 12000000;
    if (esp_wifi_set_config(WIFI_IF_STA, &config) != ESP_OK || esp_wifi_connect() != ESP_OK)
        xEventGroupSetBits(network, DISCONNECTED);
}

bool update_prepare_network(void)
{
    if (radio_owns_wifi || update_busy() || init_network() != ESP_OK) return false;
    stop_station();
    radio_owns_wifi = true;
    return true;
}

void update_release_network(void)
{
    radio_owns_wifi = false;
    retry_at = 0;
}

static bool parse_version(const char *version, unsigned parts[3])
{
    int end = 0;
    if (sscanf(version, "%u.%u.%u%n", &parts[0], &parts[1], &parts[2], &end) != 3 || !end) return false;
#ifdef FISH_DEV
    return !strcmp(version + end, "-dev");
#else
    return !version[end];
#endif
}

static bool newer(const char *candidate, const char *current)
{
    unsigned a[3], b[3];
    if (!parse_version(candidate, a) || !parse_version(current, b)) return false;
    for (int i = 0; i < 3; ++i)
        if (a[i] != b[i]) return a[i] > b[i];
    return false;
}

static FishUpdate download(bool install, int panel)
{
    const esp_http_client_config_t http = {
        .url = urls[panel], .crt_bundle_attach = esp_crt_bundle_attach,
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



static FishUpdate update_online(bool install, int panel)
{
    EventBits_t bits = xEventGroupWaitBits(network, GOT_IP, pdFALSE, pdFALSE, pdMS_TO_TICKS(60000));
    if (!(bits & GOT_IP)) return FISH_UPDATE_NO_WIFI;
    // The IP event can wake this task before update_poll starts SNTP.
    for (int i=0; i<120 && time(NULL)<1700000000; ++i) vTaskDelay(pdMS_TO_TICKS(100));
    if (time(NULL)<1700000000) return FISH_UPDATE_FAILED;
    return download(install, panel);
}

static void run_update(void *argument)
{
    uintptr_t job = (uintptr_t)argument;
    bool install = (job & 1) != 0;
    int panel = job >> 1;
    unsigned disconnected = atomic_load(&disconnect_count);
    FishUpdate result = update_online(install, panel);
    if (result == FISH_UPDATE_FAILED && disconnected != atomic_load(&disconnect_count))
        result = update_online(install, panel);
    atomic_store(&status, result);
    vTaskDelete(NULL);
}

void update_request(int panel)
{
    FishUpdate state = update_status();
    if (state == FISH_UPDATE_UNAVAILABLE || update_busy() || radio_owns_wifi) return;
    if (!esp_ota_get_next_update_partition(NULL)) {
        atomic_store(&status, FISH_UPDATE_UNAVAILABLE);
        return;
    }
    if (!wifi_list.count || !network_initialized) {
        atomic_store(&status, FISH_UPDATE_NO_WIFI);
        return;
    }
    bool install = state == FISH_UPDATE_AVAILABLE;
    uintptr_t job = ((uintptr_t)panel << 1) | install;
    atomic_store(&status, install ? FISH_UPDATE_INSTALLING : FISH_UPDATE_CHECKING);
    if (xTaskCreate(run_update, "fishery_update", 8192, (void *)job, 3, NULL) != pdPASS)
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
