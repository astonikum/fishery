#ifndef AQUARIUM_H
#define AQUARIUM_H

#include "fish.h"
#include "board.h"

enum { FISH_VIRTUAL_BATTERY_PERCENT = 100 };

typedef enum { FISH_AQUARIUM, FISH_HOME, FISH_COLLECTION, FISH_ACTIONS, FISH_SETTINGS, FISH_DEVICE, FISH_DECOR, FISH_PLACE, FISH_SERIAL, FISH_FLASH, FISH_FISHING, FISH_SOCIAL, FISH_BOOK, FISH_BREED } FishScreen;
typedef enum { FISH_LEFT, FISH_OK, FISH_RIGHT, FISH_HOLD } FishKey;
typedef enum { FISH_EN, FISH_RU } FishLanguage;
typedef enum { FISH_UI_NAVIGATION, FISH_UI_SAVE_TANK, FISH_UI_SAVE_LANGUAGE, FISH_UI_TRANSPORT, FISH_UI_UPDATE,
    FISH_UI_CREATE, FISH_UI_JOIN, FISH_UI_INVITE, FISH_UI_ACCEPT, FISH_UI_DECLINE, FISH_UI_CANCEL, FISH_UI_RENAME, FISH_UI_SEARCH, FISH_UI_SELECT_PEER, FISH_UI_CONFIRM_PEER, FISH_UI_END_SEARCH } FishUIChange;

typedef enum {
    FISH_UPDATE_IDLE, FISH_UPDATE_UNAVAILABLE, FISH_UPDATE_CHECKING, FISH_UPDATE_CURRENT,
    FISH_UPDATE_AVAILABLE, FISH_UPDATE_INSTALLING, FISH_UPDATE_NO_WIFI, FISH_UPDATE_FAILED
} FishUpdate;

// Only developer builds allocate the history and the read-only snapshot.
enum { FISH_LOG_ROWS = 64, FISH_LOG_COLS = 18 };
typedef struct {
    char log[FISH_LOG_ROWS][FISH_LOG_COLS + 1];
    int head, count;
    char raw[FISH_SNAPSHOT_CAP];
    Tank snapshot;
} FishReaders;

typedef enum {
    CAST_AIM, CAST_WAIT, CAST_BITE, CAST_REEL, CAST_RETRACT, CAST_LANDED,
    CAST_MISSED, CAST_BROKEN, CAST_RELEASED, CAST_FULL, CAST_SAVE_ERROR
} CastPhase;

typedef struct {
    CastPhase phase;
    bool night, record;
    int weather;
    uint32_t rng, odds;
    Fish fish;
    int decor, direction;
    double since, bite, last, turn, window, duration;
    double pull_until, run_start;
    float x, depth, difficulty, speed;
} Fishing;

typedef struct {
    uint16_t colors[FISH_SPECIES], grams[FISH_SPECIES];
} FishBook;
void fish_discover(FishBook *book, const Fish *fish, bool caught);
void fish_book_merge(FishBook *book, const FishBook *other);
int fish_mass(const Fish *fish);
enum { SOCIAL_FRIENDS = 6, SOCIAL_DEVICES = 10, NICK_LIMIT = 12, NICK_BYTES = 2*NICK_LIMIT+1 };
typedef struct {
    bool active, russian;
    int owner, row, column;
    char text[NICK_BYTES];
} NameEditor;
bool fish_nick_valid(const char name[NICK_BYTES]);
typedef struct {
    uint8_t owner, count; // 0 is self, friends start at 1
    Fish fish[FISH_MAX];
} FishCatalog;

typedef struct {
    bool active, review, confirmed, available;
    int count, index, code;
    Fish avatar[SOCIAL_FRIENDS];
    char nick[SOCIAL_FRIENDS][NICK_BYTES];
} FishSearch;

typedef struct {
    FishSearch search;
    bool active, waiting, prompt, invite, yes;
    int friends;
    Fish avatar[SOCIAL_FRIENDS + 1], visitor;
    char nick[SOCIAL_FRIENDS + 1][NICK_BYTES], alias[SOCIAL_FRIENDS + 1][NICK_BYTES];
    bool nearby[SOCIAL_FRIENDS + 1];
    FishCatalog catalogs[SOCIAL_DEVICES];
    enum { SOCIAL_READY, SOCIAL_DENIED, SOCIAL_ERROR, SOCIAL_FULL, SOCIAL_TIMEOUT, SOCIAL_ADDED } status;
} FishSocial;

typedef struct {
    FishSocial *social;
    FishFrame *frame;
    FishClock clock;
    FishBook book;
    int partner;
    int social_owner, social_index;
    NameEditor editor;
    FishScreen screen;
    Fishing fishing;
    FishReaders *readers;
    int cursor;
    bool alternate;
    DeviceConfig config;
    bool config_ready, pending_restart;
    int networks, last_battery, baud, active_panel;
    unsigned app_address, app_capacity;
    const char *sdk, *build_date, *build_time, *partition;

    FishLanguage language;
    int tab, fish, action, decor, slot;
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
void fish_ui_log(FishUI *ui, bool received, const char *line);
bool fish_ui_parse_key(const char *text, FishKey *key);
const char *fish_ui_screen_name(FishScreen screen);
void fish_ui_tick(FishUI *ui, double now);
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
