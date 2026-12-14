#ifndef FISHERY_UPDATE_H
#define FISHERY_UPDATE_H

#include "aquarium.h"
#include "settings.h"

bool update_prepare_network(void);
FishUpdate update_status(void);
bool update_busy(void);
#ifndef FISH_QEMU
bool update_lan_available(void);
bool update_internet_available(void);
#endif
void update_request(int panel);
void update_set_networks(const SavedNetworks *saved);
void update_poll(int64_t now);
void update_release_network(void);
void update_confirm_boot(void);

#endif
