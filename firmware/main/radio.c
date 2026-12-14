#include "radio.h"
#include <string.h>

typedef struct { RadioPacket data; bool second; } Envelope;

bool radio_send(const RadioPacket *packet) { return radio_send_to(packet, false); }

#ifdef FISH_QEMU
#include <stdio.h>
// Several serial packets can arrive in one frame (portal and account sync).
enum { RADIO_QUEUE = 8 };
static Envelope incoming[RADIO_QUEUE];
static unsigned head, waiting;
static bool opened;
bool radio_address(uint8_t *mac)
{
    memcpy(mac, (uint8_t[]){2, 0, 0, 0, 0, 1}, RADIO_MAC);
    return true;
}
bool radio_open(const uint8_t *mac, const uint8_t *key)
{
    (void)mac;
    (void)key;
    head = waiting = 0;
    return opened = true;
}
bool radio_add(const uint8_t *mac, const uint8_t *key)
{
    (void)mac;
    (void)key;
    return opened;
}
void radio_close(void) { opened = false; waiting = 0; }
bool radio_send_to(const RadioPacket *packet, bool second)
{
    if (!opened) return false;
    printf("%s",second ? "AIR T2 " : "AIR TX ");
    const uint8_t *bytes = (const uint8_t *)packet;
    for (unsigned i = 0; i < sizeof(*packet); ++i) printf("%02x", bytes[i]);
    puts("");
    return true;
}
bool radio_receive(RadioPacket *packet, bool *second)
{
    if (!waiting) return false;
    *packet = incoming[head].data;
    *second = incoming[head].second;
    head = (head + 1) % RADIO_QUEUE;
    --waiting;
    return true;
}
bool radio_inject(const RadioPacket *packet, bool second)
{
    if (!opened || waiting == RADIO_QUEUE) return false;
    incoming[(head + waiting) % RADIO_QUEUE] = (Envelope){*packet,second};
    ++waiting;
    return true;
}
#else
#include "update.h"
#include "esp_mac.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static QueueHandle_t received;
static uint8_t peer[2][RADIO_MAC];
static bool opened;

static void receive(const esp_now_recv_info_t *info, const uint8_t *data, int length)
{
    if (length != (int)sizeof(RadioPacket)) return;
    Envelope envelope = {.second = memcmp(info->src_addr,peer[0],RADIO_MAC) != 0};
    if (envelope.second && memcmp(info->src_addr,peer[1],RADIO_MAC)) return;
    memcpy(&envelope.data,data,sizeof(envelope.data));
    if (info->des_addr[0] & 1) return;
    xQueueSend(received, &envelope, 0);
}

bool radio_address(uint8_t *mac)
{
    return esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK;
}

bool radio_open(const uint8_t *mac, const uint8_t *key)
{
    if (opened || !update_prepare_network()) return false;
    if (!received) received = xQueueCreate(8, sizeof(Envelope));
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
    memset(peer[1],0,RADIO_MAC);
    memcpy(peer[0], mac, RADIO_MAC);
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

bool radio_add(const uint8_t *mac, const uint8_t *key)
{
    esp_now_peer_info_t station = {.channel = 1, .ifidx = WIFI_IF_STA, .encrypt = true};
    memcpy(station.peer_addr,mac,RADIO_MAC);
    memcpy(station.lmk,key,RADIO_KEY);
    if (!opened || esp_now_add_peer(&station) != ESP_OK) return false;
    memcpy(peer[1],mac,RADIO_MAC);
    return true;
}

void radio_close(void)
{
    if (!opened) return;
    esp_now_deinit();
    esp_wifi_stop();
    update_release_network();
    opened = false;
}

bool radio_send_to(const RadioPacket *packet, bool second)
{
    return opened && esp_now_send(peer[second], (const uint8_t *)packet, sizeof(*packet)) == ESP_OK;
}

bool radio_receive(RadioPacket *packet, bool *second)
{
    Envelope received_packet;
    if (!opened || xQueueReceive(received, &received_packet, 0) != pdTRUE) return false;
    *packet = received_packet.data;
    *second = received_packet.second;
    return true;
}
#endif
