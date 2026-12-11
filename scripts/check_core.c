#include "aquarium.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t full[240 * 320], stripes[240 * 320];

static bool chromatic(uint16_t pixel)
{
    int r = (pixel >> 11) * 2, g = (pixel >> 5) & 63, b = (pixel & 31) * 2;
    return abs(r - g) > 5 || abs(g - b) > 5 || abs(r - b) > 5;
}

static void check_swim_spacing(void)
{
    Tank pair;
    fish_demo(&pair);
    pair.count = 2;
    pair.items[0].genome[2] = 38;
    pair.items[0].genome[3] = 20;
    pair.items[1] = pair.items[0];

    // Identical routes would normally draw both fish on top of each other.
    const int width = 128;
    Tank single = pair;
    single.count = 1;
    for (int height = 64; height <= 128; height += 64) {
        bool stacked = height == 128;
        for (int frame = 0; frame < 120; ++frame) {
            double time = frame / 10.0;
            fish_render(&pair, width, height, 0, height, time, full);
            if (stacked) {
                fish_render(&single, width, height, 0, height, time, stripes);
                int pair_pixels = 0, single_pixels = 0;
                for (int i = 0; i < width * height; ++i) {
                    pair_pixels += full[i] != 0;
                    single_pixels += stripes[i] != 0;
                }
                assert(single_pixels > 20 && pair_pixels == 2 * single_pixels);
                continue;
            }
            int visible[2] = {0};
            for (int y = 0; y < height; ++y) {
                for (int x = 0; x < width; ++x) {
                    if (!full[y * width + x]) continue;
                    assert(x < width / 2 - 1 || x > width / 2);
                    ++visible[x > width / 2];
                }
            }
            assert(visible[0] > 20 && visible[1] > 20);
        }
    }
}

static void check_passage(void)
{
    Tank fish;
    fish_demo(&fish);
    fish.count = 1;
    const Tank empty = {0};
    enum { W = 128, H = 128 };
    const double center = 3;
    fish_render_aquarium(&empty, W, H, 0, H, center, stripes);
    for (int incoming = 0; incoming < 2; ++incoming) {
        FishPassage passage = {0, incoming ? -1 : 1, incoming, center, 0.43, false, 0, -1, 0};
        fish_render_passage(&fish, W, H, 0, H, center, &passage, full);
        int visible = 0;
        int boundary = incoming ? 0 : W - 1;
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (full[y * W + x] == stripes[y * W + x]) continue;
                assert(abs(y - 55) <= fish_passage_margin(&fish.items[0]));
                assert(abs(x - boundary) <= fish.items[0].genome[2] / 2 + 8);
                ++visible;
            }
        }
        assert(visible > 20);
        for (int y = 0; y < H; y += 16)
            fish_render_passage(&fish, W, H, y, 16, center, &passage, stripes + y * W);
        assert(memcmp(full, stripes, W * H * sizeof(*full)) == 0);
        fish_render_aquarium(&empty, W, H, 0, H, center, stripes);
    }

    fish_demo(&fish);
    FishPassage solo = {0, 1, false, center, 0.43, true, 0, -1, 0};
    FishUI ui = fish_ui_init(FISH_EN);
    ui.screen = FISH_ACTIONS;
    fish_ui_render_passage(&ui, &fish, W, H, 0, H, center, center, 100, "0.2.0", &solo, full);
    fish_render_passage(&fish, W, H, 0, H, center, &solo, stripes);
    assert(memcmp(full, stripes, W * H * sizeof(*full)) == 0);
    fish.count = 1;
    fish_render_passage(&fish, W, H, 0, H, center, &solo, stripes);
    assert(memcmp(full, stripes, W * H * sizeof(*full)) == 0);
}

static void check_portal(void)
{
    enum { W = 128, H = 64 };
    memset(full, 0, W * H * sizeof(*full));
    memset(stripes, 0, W * H * sizeof(*stripes));
    fish_draw_portal(W, H, 0, H, -1, 0, H - 3, 0, full);
    for (int row = 0; row < H; row += 8)
        fish_draw_portal(W, H, row, 8, 1, 0, H - 3, 0, stripes + row * W);
    int lit = 0, first = H, last = -1;
    for (int y = 0; y < H; ++y) {
        int count = 0;
        for (int x = 0; x < W; ++x) {
            assert(full[y * W + x] == stripes[y * W + W - 1 - x]);
            if (full[y * W + x]) {
                assert(x < 9 && y < H - 3);
                unsigned pixel = full[y * W + x];
                int red = pixel >> 11, green = (pixel >> 5) & 63, blue = pixel & 31;
                assert(red == blue && abs(2 * red - green) <= 2 && red <= 11);
                if (y < first) first = y;
                last = y;
                ++count;
            }
        }
        assert(count == 0 || count == 2);
        lit += count;
    }
    assert(lit >= 8 && lit <= 18 && first < 8 && last >= H - 11);
    memset(stripes, 0, W * H * sizeof(*stripes));
    fish_draw_portal(W, H, 0, H, -1, 16, 40, 0.3, stripes);
    assert(memcmp(full, stripes, W * H * sizeof(*full)) != 0);
    for (int y = 0; y < H; ++y)
        if (y < 16 || y >= 40)
            for (int x = 0; x < W; ++x) assert(stripes[y * W + x] == 0);
    stripes[0] = 0xf800;
    fish_draw_portal(W, H, 0, H, -1, 0, H - 3, 0, stripes);
    assert((stripes[0] >> 11) == 31 && (stripes[0] & 31) > 0);
}

static void check_hue_finishes(Tank tank)
{
    uint8_t *g = tank.items[0].genome;
    g[1] = 0;
    g[11] = 0;
    g[4] = FISH_COLORWAY_COUNT - 2;
    uint16_t colors[6];
    for (int step = 0; step < 6; ++step) {
        fish_thumbnail_frame(&tank, 80, 56, step * 8.0 / 6, full);
        colors[step] = 0;
        for (int i = 0; i < 80 * 56; ++i) {
            if (!chromatic(full[i])) continue;
            if (colors[step] == 0) colors[step] = full[i];
            assert(full[i] == colors[step]);
        }
        assert(colors[step]);
        for (int i = 0; i < step; ++i) assert(colors[step] != colors[i]);
    }

    g[4] = FISH_COLORWAY_COUNT - 1;
    fish_thumbnail_frame(&tank, 80, 56, 1, full);
    uint16_t first = 0;
    int varied = 0;
    for (int i = 0; i < 80 * 56; ++i) {
        if (!chromatic(full[i])) continue;
        if (!first) first = full[i];
        if (full[i] != first) ++varied;
    }
    assert(varied > 50);
}

static void check_menu(void)
{
    Tank tank;
    fish_demo(&tank);
    FishUI ui = fish_ui_init(FISH_EN);
    double time = 3;
    int count = tank.count;
    assert(fish_ui_key(&ui, &tank, FISH_OK, time) == FISH_UI_NAVIGATION);
    assert(ui.screen == FISH_COLLECTION);
    fish_ui_key(&ui, &tank, FISH_LEFT, time);
    assert(ui.fish == count - 1);
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    assert(ui.fish == 0);
    fish_ui_key(&ui, &tank, FISH_OK, time);
    assert(ui.screen == FISH_ACTIONS && ui.action == 1);
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    assert(ui.action == 2 && fish_ui_key(&ui, &tank, FISH_OK, time) == FISH_UI_TRANSPORT);
    assert(tank.count == count && ui.screen == FISH_ACTIONS);
    fish_ui_key(&ui, &tank, FISH_LEFT, time);
    assert(fish_ui_key(&ui, &tank, FISH_OK, time) == FISH_UI_SAVE_TANK);
    assert(tank.items[0].favorite);
    fish_ui_key(&ui, &tank, FISH_LEFT, time);
    assert(fish_ui_key(&ui, &tank, FISH_OK, time) == FISH_UI_NAVIGATION);
    assert(ui.protected_until > time && tank.count == count);
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    assert(fish_ui_key(&ui, &tank, FISH_OK, time) == FISH_UI_SAVE_TANK);
    fish_ui_key(&ui, &tank, FISH_LEFT, time);
    assert(fish_ui_key(&ui, &tank, FISH_OK, time) == FISH_UI_SAVE_TANK);
    assert(tank.count == count - 1 && ui.screen == FISH_COLLECTION);
    fish_ui_key(&ui, &tank, FISH_OK, time);
    fish_ui_key(&ui, &tank, FISH_HOLD, time);
    assert(ui.screen == FISH_COLLECTION);
    fish_ui_key(&ui, &tank, FISH_HOLD, time);
    assert(ui.screen == FISH_AQUARIUM);

    enum { W = 128, H = 64 };
    fish_ui_render(&ui, &tank, W, H, 0, H, time, time, -1, "0.2.0", full);
    fish_ui_render(&ui, &tank, W, H, 0, H, time, time, FISH_VIRTUAL_BATTERY_PERCENT, "0.2.0", stripes);
    assert(memcmp(full, stripes, W * H * sizeof(*full)) != 0);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            int i = y * W + x;
            if (x >= 38 || y >= 18) assert(full[i] == stripes[i]);
            else if (x >= 36 || y >= 16) assert(stripes[i] == stripes[36] && stripes[i] != 0);
            else if (x < 2 || y < 2 || x >= 34 || y >= 14) assert(stripes[i] == 0);
        }
    }

    ui.online = true;
    fish_ui_render(&ui, &tank, W, H, 0, H, time, time, 100, "0.5.0", full);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            if (x < 38 || x >= 64 || y >= 18) assert(full[y * W + x] == stripes[y * W + x]);
            if (x < 64 && y < 18) assert(full[y * W + x] == full[(y & ~1) * W + (x & ~1)]);
        }
    assert(full[2 * W + 50] == 0xef7d && full[12 * W + 50] == 0xef7d);
    fish_ui_render(&ui, &tank, W, H, 0, H, time, time, -1, "0.5.0", stripes);
    for (int y = 0; y < 18; ++y)
        assert(!memcmp(full + y * W + 38, stripes + y * W, 26 * sizeof(*full)));
    assert(fish_sand_height(64) == 6 && fish_sand_height(240) == 10);
    ui.online = false;

    fish_ui_key(&ui, &tank, FISH_HOLD, time);
    assert(ui.screen == FISH_HOME);
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    fish_ui_key(&ui, &tank, FISH_OK, time);
    assert(ui.screen == FISH_SETTINGS);
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    assert(fish_ui_key(&ui, &tank, FISH_OK, time) == FISH_UI_SAVE_LANGUAGE);
    assert(ui.language == FISH_RU);
    fish_ui_key(&ui, &tank, FISH_HOLD, time);
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    fish_ui_key(&ui, &tank, FISH_OK, time);
    assert(ui.screen == FISH_DEVICE);

    for (int screen = FISH_HOME; screen <= FISH_PLACE; ++screen) {
        ui.screen = (FishScreen)screen;
        fish_ui_render(&ui, &tank, W, H, 0, H, time + 1, time, -1, "0.2.0", full);
        for (int row = 0; row < H; row += 8)
            fish_ui_render(&ui, &tank, W, H, row, 8, time + 1, time, -1, "0.2.0", stripes + row * W);
        assert(memcmp(full, stripes, W * H * sizeof(*full)) == 0);
        int visible = 0;
        for (int i = 0; i < W * H; ++i) visible += full[i] != 0;
        assert(visible >= 100);
    }
    // A scaled menu uses one grid even when rendered in odd-height bands.
    enum { BIG_W = 241, BIG_H = 240 };
    for (int screen = FISH_HOME; screen <= FISH_PLACE; ++screen) {
        ui.screen = (FishScreen)screen;
        fish_ui_render(&ui, &tank, BIG_W, BIG_H, 0, BIG_H, time + 1, time, -1, "0.2.0", full);
        for (int y = 0; y < BIG_H; y += 7) {
            int rows = BIG_H - y < 7 ? BIG_H - y : 7;
            fish_ui_render(&ui, &tank, BIG_W, BIG_H, y, rows, time + 1, time, -1,
                           "0.2.0", stripes + y * BIG_W);
        }
        assert(memcmp(full, stripes, BIG_W * BIG_H * sizeof(*full)) == 0);
        if (screen == FISH_PLACE) continue;
        for (int y = 0; y < BIG_H; y += 2) {
            for (int x = 0; x < BIG_W - 1; x += 2) {
                int i = y * BIG_W + x;
                assert(full[i] == full[i + 1]);
                assert(full[i] == full[i + BIG_W] && full[i] == full[i + BIG_W + 1]);
            }
        }
    }
    tank.count = 0;
    ui.screen = FISH_COLLECTION;
    fish_ui_key(&ui, &tank, FISH_LEFT, time);
    fish_ui_key(&ui, &tank, FISH_OK, time);
    assert(ui.screen == FISH_COLLECTION);
    fish_ui_render(&ui, &tank, W, H, 0, H, time + 1, time, -1, "0.2.0", full);
}

int main(void)
{
    Tank tank, loaded;
    char snapshot[FISH_SNAPSHOT_CAP], copied[FISH_SNAPSHOT_CAP];
    fish_demo(&tank);
    tank.items[0].favorite = 1;
    fish_encode(&tank, snapshot);
    assert(fish_decode(snapshot, &loaded));
    fish_encode(&loaded, copied);
    assert(strcmp(snapshot, copied) == 0);
    assert(!fish_decode("FISH2", &loaded));
    assert(!fish_decode("FISH101", &loaded));
    assert(!fish_decode("FISH10103201002030000fedcba981", &loaded));
    assert(loaded.items[0].favorite == 1);
    assert(fish_decode("FISH1", &loaded));
    assert(loaded.count == 0);
    assert(decor_total(&loaded, 0) == 3 && decor_placed(&loaded, 0) == 0);
    loaded.slots[DECOR_SLOTS - 1] = 8;
    assert(!decor_set_total(&loaded, 7, 0) && decor_set_total(&loaded, 7, 5));
    fish_encode(&loaded, copied);
    assert(fish_decode(copied, &loaded));
    assert(decor_total(&loaded, 7) == 5 && decor_placed(&loaded, 7) == 1);
    assert(!fish_decode("FISH1:d100000000000000000000000000004a", &loaded));
    decor_clear(&loaded, 7);
    assert(decor_total(&loaded, 7) == 5 && decor_placed(&loaded, 7) == 0);
    assert(decor_total(&loaded, DECOR_TALL_KELP) == 3);
    loaded.slots[0] = DECOR_TALL_KELP + 1;
    fish_encode(&loaded, copied);
    assert(strncmp(copied, "FISH1:d2", 8) == 0);
    assert(fish_decode(copied, &loaded) && decor_placed(&loaded, DECOR_TALL_KELP) == 1);

    // Check that the outline moves while its attachment point stays fixed.
    enum { DW = 26, DH = 64 };
    uint16_t still[DW * DH] = {0}, moving[DW * DH] = {0}, bands[DW * DH] = {0};
    decor_draw(DECOR_TALL_KELP, DW, 0, DH, 2, DH - 1, 23, DH, 0, still);
    decor_draw(DECOR_TALL_KELP, DW, 0, DH, 2, DH - 1, 23, DH, 1, moving);
    for (int y = 0; y < DH; y += 8)
        decor_draw(DECOR_TALL_KELP, DW, y, 8, 2, DH - 1, 23, DH, 1, bands + y * DW);
    assert(memcmp(moving, bands, sizeof(moving)) == 0);
    assert(memcmp(still, moving, sizeof(still)) != 0);
    assert(still[(DH - 1) * DW + 13] && memcmp(still + (DH - 1) * DW, moving + (DH - 1) * DW,
                                              DW * sizeof(*still)) == 0);



    for (int i = 0; i < fish_panel_count(); ++i) {
        FishPanel p = fish_panel(i);
        fish_render(&tank, p.width, p.height, 0, p.height, 10.5, full);
        for (int row = 0; row < p.height; row += 16) {
            int rows = p.height - row < 16 ? p.height - row : 16;
            fish_render(&tank, p.width, p.height, row, rows, 10.5, stripes + p.width * row);
        }
        assert(memcmp(full, stripes, p.width * p.height * sizeof(*full)) == 0);
        int visible = 0;
        for (int j = 0; j < p.width * p.height; ++j) visible += full[j] != 0;
        assert(visible > 100 && visible < p.width * p.height / 4);
    }
    const char *legacy = "FISH101001e110001019e000000071";
    assert(fish_decode(legacy, &loaded) && loaded.items[0].favorite == 1);
    fish_encode(&loaded, copied);
    assert(strcmp(legacy, copied) == 0);

    // Check geometry and markings independently of both dimensions and the colorways.
    uint64_t fingerprints[640] = {0};
    int distinct = 0;
    Tank lone = {.count = 1, .items = {tank.items[0]}};
    uint8_t *g = lone.items[0].genome;
    g[0] = 2;
    g[2] = 52;
    g[3] = 24;
    g[4] = 0;
    g[1] = 2;  // The anglerfish has an unmarked body center.
    g[5] = 0;
    fish_thumbnail(&lone, 80, 48, full);
    assert(full[24 * 80 + 40] == 0);
    for (int species = 0; species < fish_design_count(2); ++species) {
        g[1] = species;
        for (int variant = 0; variant < FISH_VARIANT_COUNT; ++variant) {
            g[5] = variant;
            fish_thumbnail(&lone, 80, 48, full);
            uint64_t hash = UINT64_C(0xcbf29ce484222325);
            for (int i = 0; i < 80 * 48; ++i) {
                unsigned value = full[i] ? 4 : 0;
                for (int channel = 0; channel < 3; ++channel) {
                    if (full[i] == fish_colorway_color(species, 0, channel)) value = channel + 1;
                }
                hash = (hash ^ value) * UINT64_C(0x100000001b3);
            }
            int i = 0;
            while (i < distinct && fingerprints[i] != hash) ++i;
            if (i == distinct) fingerprints[distinct++] = hash;
        }
        for (int a = 0; a < FISH_COLORWAY_COUNT; ++a) {
            uint16_t outline = fish_colorway_color(species, a, 0);
            uint16_t shade = fish_colorway_color(species, a, 1);
            uint16_t markings = fish_colorway_color(species, a, 2);
            assert(outline != shade && shade != markings && markings != outline);
            for (int b = 0; b < a; ++b) {
                assert(outline != fish_colorway_color(species, b, 0) ||
                       shade != fish_colorway_color(species, b, 1) ||
                       markings != fish_colorway_color(species, b, 2));
            }
        }
    }
    // The last finish animates even at a fixed origin while the empty tank still has sand and bubbles.
    g[4] = FISH_COLORWAY_COUNT - 1;
    g[5] = 0;
    check_hue_finishes(lone);
    fish_encode(&lone, copied);
    assert(fish_decode(copied, &loaded));
    fish_thumbnail_frame(&lone, 80, 56, 1, full);
    fish_thumbnail_frame(&lone, 80, 56, 1.31, stripes);
    assert(memcmp(full, stripes, 80 * 56 * sizeof(*full)) != 0);

    const Tank empty = {0};
    fish_render_aquarium(&empty, 128, 64, 0, 64, 2.7, full);
    assert(full[63 * 128] != 0);
    int bubbles = 0;
    for (int i = 0; i < 61 * 128; ++i) bubbles += full[i] != 0;
    assert(bubbles > 0);
    fish_render_aquarium(&lone, 128, 64, 0, 64, 9.0, full);
    for (int y = 0; y < 64; y += 8)
        fish_render_aquarium(&lone, 128, 64, y, 8, 9.0, stripes + y * 128);
    assert(memcmp(full, stripes, 128 * 64 * sizeof(*full)) == 0);

    assert(distinct >= 400);

    for (uint32_t seed = 0; seed < 2048; ++seed) {
        fish_generate(&lone.items[0], seed);
        fish_encode(&lone, copied);
        assert(fish_decode(copied, &loaded));
        fish_generate(&loaded.items[0], seed);
        fish_encode(&loaded, snapshot);
        assert(strcmp(snapshot, copied) == 0);
    }
    g[5] = FISH_VARIANT_COUNT;
    fish_encode(&lone, copied);
    assert(!fish_decode(copied, &loaded));
    g[5] = 0;
    g[4] = FISH_COLORWAY_COUNT;
    fish_encode(&lone, copied);
    assert(!fish_decode(copied, &loaded));
    g[4] = 0;

    // Largest allowed fish, smallest supported screen, including tails and lure.
    g[2] = 64;
    g[3] = 28;
    enum { width = 128, height = 64 };
    for (int version = 1; version <= 2; ++version) {
        g[0] = version;
        for (int design = 0; design < fish_design_count(version); ++design) {
            g[1] = design;
            // A stationary preview must animate even when the fish is not moving along a route.
            enum { preview_width = 80, preview_height = 56 };
            int changing = 0;
            fish_thumbnail_frame(&lone, preview_width, preview_height, 0, stripes);
            for (int frame = 1; frame <= 48; ++frame) {
                size_t size = preview_width * preview_height * sizeof(*full);
                fish_thumbnail_frame(&lone, preview_width, preview_height, frame / 24.0, full);
                if (memcmp(full, stripes, size) != 0) ++changing;
                memcpy(stripes, full, size);
            }
            assert(changing >= 20);

            int broadest = 0;
            for (int frame = 0; frame < 240; ++frame) {
                g[5] = frame % (version == 1 ? 12 : FISH_VARIANT_COUNT);
                fish_render(&lone, width, height, 0, height, frame / 10.0, full);
                int visible = 0;
                for (int y = 0; y < height; ++y) {
                    for (int x = 0; x < width; ++x) {
                        if (full[y * width + x]) {
                            assert(x > 0 && x < width - 1 && y > 0 && y < height - 1);
                            ++visible;
                        }
                    }
                }
                assert(visible >= 24);
                if (visible > broadest) broadest = visible;
            }
            assert(broadest >= 100);
        }
    }
    check_swim_spacing();
    check_passage();
    check_portal();
    check_menu();
    printf("%d distinct fish designs, palette, genome, swim animation, and menu checks passed\n", distinct);
}
