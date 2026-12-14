#ifndef FISH_H
#define FISH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FISH_MAX 32
#define FISH_GENOME 12
enum { FISH_SPECIES = 24, FISH_LEGEND = 22, FISH_VARIANT_COUNT = 64, FISH_STANDARD_COLORWAYS = 8, FISH_COLORWAY_COUNT = 15 };
enum { DECOR_TALL_KELP = 8, DECOR_CRYSTAL = 9, DECOR_AMBER, DECOR_FOSSIL, DECOR_KINDS, DECOR_LIMIT = 99, DECOR_SLOTS = 11 };
enum { FISH_SNAPSHOT_CAP = 5 + FISH_MAX * (2 * FISH_GENOME + 1) + 3 + 2 * DECOR_KINDS + 2 * DECOR_SLOTS + 1 };

typedef struct {
    uint8_t genome[FISH_GENOME];
    uint8_t favorite;
} Fish;

typedef struct {
    int count;
    Fish items[FISH_MAX];
    uint8_t owned[DECOR_KINDS], slots[DECOR_SLOTS]; // 0 is empty, otherwise kind + 1.
} Tank;

int decor_placed(const Tank *tank, int kind);
int decor_total(const Tank *tank, int kind);
bool decor_set_total(Tank *tank, int kind, int total);
void decor_clear(Tank *tank, int kind);
void decor_draw(int kind, int width, int first, int rows, int x, int bottom, int w, int h, double seconds, uint16_t *pixels);
void decor_bounds(int kind, int slot, int width, int height, int *x, int *w, int *h);

typedef struct {
    int width, height, x_gap, y_gap;
    bool swap_xy, mirror_x, mirror_y;
} FishPanel;

int fish_panel_count(void);
FishPanel fish_panel(int index);
const char *fish_name(const Fish *fish);
void fish_generate_design(Fish *fish, uint32_t seed, unsigned design);
void fish_generate(Fish *fish, uint32_t seed);
void fish_avatar(Fish *fish, uint32_t seed);
void fish_demo(Tank *tank);
bool fish_valid(const Fish *fish);
bool fish_decode(const char *text, Tank *tank);
// Exactly one fixed-width wire record, without a trailing NUL.
void fish_encode_record(const Fish *fish, char out[2 * FISH_GENOME + 1]);
void fish_encode(const Tank *tank, char out[FISH_SNAPSHOT_CAP]);
int fish_design_count(int version);
const char *fish_design_name(int version, int design);
uint16_t fish_palette_color(int index);
const char *fish_colorway_name(int colorway);
uint16_t fish_colorway_color(int design, int colorway, int channel);
void fish_thumbnail(const Tank *tank, int width, int height, uint16_t *pixels);
void fish_thumbnail_frame(const Tank *tank, int width, int height, double seconds, uint16_t *pixels);
void fish_draw_portrait(const Fish *fish, int width, int first_row, int rows, int y,
                        int box_height, double seconds, uint16_t *pixels);
void fish_draw_sprite(const Fish *fish, int width, int first_row, int rows, int x, int y,
                      int scale, double seconds, uint16_t *pixels);
void fish_render(const Tank *tank, int width, int height, int first_row, int rows,
                 double seconds, uint16_t *pixels);

typedef struct {
    int index, side; // Zero-based fish index, and -1 for left or +1 for right.
    bool incoming;
    double center, row; // Swim time at the seam, and row as a fraction of panel height.
    bool solo;
    double start; // Time when the departure leaves its normal route.
    int start_y; // Rendered depth at departure, or -1 to use the usual route.
    double bounce_at; // If the seam closes, reverse on this frame and swim back in.
} FishPassage;

typedef struct {
    double center, row;
    int side; // Entry side, or zero to keep the fish's original route.
    int left, width; // Stable horizontal bounds when the resident layout has already been assigned.
} FishArrival;

static inline int fish_sand_height(int height) { return height < 100 ? 6 : 10; }

#define FISH_SWIM_SPEED 16.0 // Display pixels per second.
int fish_passage_margin(const Fish *fish);
double fish_passage_clearance(const Fish *fish);
void fish_assign_routes(const Tank *tank, int width, int height, FishArrival *routes);
double fish_passage_wait(const Tank *tank, int index, int width, int height, int side, double seconds,
                         const FishArrival *arrivals, bool approaching_only, int *y);
void fish_render_routes(const Tank *tank, int width, int height, int first_row, int rows,
                        double seconds, const FishPassage *passage, const FishArrival *arrivals, uint16_t *pixels);
typedef struct { uint32_t hour; bool night; } FishClock;
int fish_growth(const Fish *fish, uint32_t hour);
bool fish_sleeping(const Fish *fish, FishClock clock);
// Optional per-display cache. Pass NULL for independent renders. When supplied,
// stream consecutive bands of an immutable frame from row zero. Release with free().
typedef struct FishFrame FishFrame;
FishFrame *fish_frame_create(void);
void fish_render_world(const Tank *tank, int width, int height, int first_row, int rows, double seconds,
                       const FishPassage *passages, int count, const FishArrival *arrivals, uint16_t *pixels, FishClock clock, FishFrame *frame);
void fish_render_crossings(const Tank *tank, int width, int height, int first_row, int rows, double seconds,
                           const FishPassage *passages, int count, const FishArrival *arrivals, uint16_t *pixels);
void fish_render_aquarium(const Tank *tank, int width, int height, int first_row, int rows,
                          double seconds, uint16_t *pixels);
void fish_render_passage(const Tank *tank, int width, int height, int first_row, int rows,
                         double seconds, const FishPassage *passage, uint16_t *pixels);

#endif
