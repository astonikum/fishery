#ifndef FISHERY_RADIO_H
#define FISHERY_RADIO_H

#include <stdbool.h>
#include <stdint.h>

enum { RADIO_MAC = 6, RADIO_KEY = 16, RADIO_TX = 8, RADIO_RECORD = 25 };

typedef struct {
    uint8_t kind, id[RADIO_TX], solo;
    char record[RADIO_RECORD];
} RadioPacket;

bool radio_address(uint8_t *mac);
bool radio_open(const uint8_t *mac, const uint8_t *key);
void radio_close(void);
bool radio_send(const RadioPacket *packet);
bool radio_add(const uint8_t *mac, const uint8_t *key);
bool radio_send_to(const RadioPacket *packet, bool second);
bool radio_receive(RadioPacket *packet, bool *second);

#ifdef FISH_QEMU
bool radio_inject(const RadioPacket *packet, bool second);
#endif

#endif
