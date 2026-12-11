#ifndef AQUARIUM_H
#define AQUARIUM_H

#include "fish.h"

enum { FISH_VIRTUAL_BATTERY_PERCENT = 100 };

typedef enum { FISH_AQUARIUM, FISH_HOME, FISH_COLLECTION, FISH_ACTIONS, FISH_SETTINGS, FISH_DEVICE, FISH_DECOR, FISH_PLACE } FishScreen;
typedef enum { FISH_LEFT, FISH_OK, FISH_RIGHT, FISH_HOLD } FishKey;
typedef enum { FISH_EN, FISH_RU } FishLanguage;
typedef enum { FISH_UI_NAVIGATION, FISH_UI_SAVE_TANK, FISH_UI_SAVE_LANGUAGE, FISH_UI_TRANSPORT, FISH_UI_UPDATE } FishUIChange;

typedef enum {
    FISH_UPDATE_IDLE, FISH_UPDATE_UNAVAILABLE, FISH_UPDATE_CHECKING, FISH_UPDATE_CURRENT,
    FISH_UPDATE_AVAILABLE, FISH_UPDATE_INSTALLING, FISH_UPDATE_NO_WIFI, FISH_UPDATE_FAILED
} FishUpdate;

typedef struct {
    FishScreen screen;
    FishLanguage language;
    int tab, fish, action, language_choice, decor, slot;
    int previous, direction;
    double entered_at, scrolled_at, protected_until;
    double transport_failed_until;
    FishUpdate update;
    bool virtual_device, online;
    char uuid[37];
    int flash_used, flash_free;
} FishUI;

FishUI fish_ui_init(FishLanguage language);
void fish_ui_device(FishUI *ui, const char *uuid, int used_bytes, int free_bytes);
bool fish_ui_parse_key(const char *text, FishKey *key);
const char *fish_ui_screen_name(FishScreen screen);
FishUIChange fish_ui_key(FishUI *ui, Tank *tank, FishKey key, double now);
void fish_ui_render(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                    double now, double swim_time, int battery_percent, const char *version,
                    uint16_t *pixels);
void fish_ui_render_passage(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                            double now, double swim_time, int battery_percent, const char *version,
                            const FishPassage *passage, uint16_t *pixels);
void fish_ui_render_routes(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                           double now, double swim_time, int battery_percent, const char *version,
                           const FishPassage *passage, const FishArrival *arrivals, uint16_t *pixels);
void fish_ui_render_crossings(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                              double now, double swim_time, int battery_percent, const char *version,
                              const FishPassage *passages, int count, const FishArrival *arrivals, uint16_t *pixels);
void fish_draw_portal(int width, int height, int first_row, int rows, int side, int top,
                      int bottom, double seconds, uint16_t *pixels);

#endif
