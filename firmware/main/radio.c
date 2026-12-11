#include "radio.h"
#include <string.h>

#ifdef FISH_QEMU
#include <stdio.h>
static RadioPacket incoming;
static bool waiting, opened;
bool radio_address(uint8_t *mac)
{
    memcpy(mac, (uint8_t[]){2, 0, 0, 0, 0, 1}, RADIO_MAC);
    return true;
}
bool radio_open(const uint8_t *mac, const uint8_t *key)
{
    (void)mac;
    (void)key;
    waiting = false;
    return opened = true;
}
void radio_close(void) { opened = waiting = false; }
bool radio_send(const RadioPacket *packet)
{
    if (!opened) return false;
    printf("AIR TX ");
    const uint8_t *bytes = (const uint8_t *)packet;
    for (unsigned i = 0; i < sizeof(*packet); ++i) printf("%02x", bytes[i]);
    puts("");
    return true;
}
bool radio_receive(RadioPacket *packet)
{
    if (!waiting) return false;
    *packet = incoming;
    waiting = false;
    return true;
}
bool radio_inject(const RadioPacket *packet)
{
    if (!opened || waiting) return false;
    incoming = *packet;
    return waiting = true;
}
#else
#include "update.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static QueueHandle_t received;
static uint8_t peer[RADIO_MAC];
static bool opened;

static void receive(const esp_now_recv_info_t *info, const uint8_t *data, int length)
{
    if (length != (int)sizeof(RadioPacket) || memcmp(info->src_addr, peer, RADIO_MAC)) return;
    if (info->des_addr[0] & 1) return;
    xQueueSend(received, data, 0);
}

bool radio_address(uint8_t *mac)
{
    return esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK;
}

bool radio_open(const uint8_t *mac, const uint8_t *key)
{
    if (opened || !update_prepare_network()) return false;
    if (!received) received = xQueueCreate(8, sizeof(RadioPacket));
    if (!received || esp_wifi_start() != ESP_OK) {
        update_release_network();
        return false;
    }
    if (esp_wifi_set_ps(WIFI_PS_NONE) != ESP_OK ||
        esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE) != ESP_OK || esp_now_init() != ESP_OK) {
        esp_wifi_stop();
        update_release_network();
        return false;
    }
    memcpy(peer, mac, RADIO_MAC);
    xQueueReset(received);
    esp_now_peer_info_t station = {.channel = 1, .ifidx = WIFI_IF_STA, .encrypt = true};
    memcpy(station.peer_addr, mac, RADIO_MAC);
    memcpy(station.lmk, key, RADIO_KEY);
    if (esp_now_set_pmk(key) != ESP_OK || esp_now_add_peer(&station) != ESP_OK ||
        esp_now_register_recv_cb(receive) != ESP_OK) {
        esp_now_deinit();
        esp_wifi_stop();
        update_release_network();
        return false;
    }
    return opened = true;
}

void radio_close(void)
{
    if (!opened) return;
    esp_now_deinit();
    esp_wifi_stop();
    update_release_network();
    opened = false;
}

bool radio_send(const RadioPacket *packet)
{
    return opened && esp_now_send(peer, (const uint8_t *)packet, sizeof(*packet)) == ESP_OK;
}

bool radio_receive(RadioPacket *packet)
{
    return opened && xQueueReceive(received, packet, 0) == pdTRUE;
}
#endif
