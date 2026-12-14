#pragma once
#include "aquarium.h"
#include "radio.h"
#include "nvs.h"

FishSocial *social_init(nvs_handle_t flash, FishBook *book);
void social_drop_cache(void);
#ifdef FISH_QEMU
void social_lan_receive(const uint8_t *bytes, size_t size);
#endif
void social_link(const uint8_t *key);
bool social_rename(const NameEditor *editor);
void social_action(FishUIChange action);
void social_receive(const RadioPacket *packet, bool can_prompt);
void social_poll(int64_t now, const Tank *tank);
