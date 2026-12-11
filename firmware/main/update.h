#ifndef FISHERY_UPDATE_H
#define FISHERY_UPDATE_H

#include "aquarium.h"
#include "nvs.h"

bool update_prepare_network(void);
FishUpdate update_status(void);
void update_request(nvs_handle_t flash);
bool update_wifi_config(nvs_handle_t flash, const char *input);
void update_confirm_boot(void);

#endif
