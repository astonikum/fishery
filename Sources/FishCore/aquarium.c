#include "aquarium.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FishUI fish_ui_init(FishLanguage language)
{
    return (FishUI){.language = language == FISH_RU ? FISH_RU : FISH_EN,
                    .update = FISH_UPDATE_UNAVAILABLE, .flash_used = -1, .flash_free = -1, .networks = -1, .last_battery = -1};
}

void fish_ui_device(FishUI *ui, const char *uuid, int used_bytes, int free_bytes)
{
    snprintf(ui->uuid, sizeof(ui->uuid), "%s", uuid);
    ui->flash_used = used_bytes;
    ui->flash_free = free_bytes;
}

bool fish_ui_parse_key(const char *text, FishKey *key)
{
    static const char *const names[] = {"LEFT", "OK", "RIGHT", "HOLD"};
    for (int i = 0; i < (int)(sizeof(names) / sizeof(*names)); ++i) {
        if (strcmp(text, names[i]) == 0) { *key = i; return true; }
    }
    return false;
}

const char *fish_ui_screen_name(FishScreen screen)
{
    static const char *const names[] = {"AQUARIUM", "HOME", "COLLECTION", "ACTIONS", "SETTINGS", "DEVICE", "DECOR", "PLACE", "SERIAL", "FLASH", "FISHING"};
    return names[screen];
}

static const FishScreen regular_menu[] = {FISH_FISHING, FISH_COLLECTION, FISH_DECOR, FISH_SETTINGS, FISH_DEVICE};
static const FishScreen dev_menu[] = {FISH_SERIAL, FISH_FLASH, FISH_DEVICE, FISH_SETTINGS, FISH_COLLECTION, FISH_DECOR, FISH_FISHING};

static int menu_size(const FishUI *ui)
{
    return ui->readers ? sizeof(dev_menu) / sizeof(*dev_menu) : sizeof(regular_menu) / sizeof(*regular_menu);
}

static FishScreen menu_item(const FishUI *ui, int tab)
{
    return (ui->readers ? dev_menu : regular_menu)[tab];
}

enum { SETTINGS_LINES = 22, DEVICE_LINES = 16, RAW_COLS = 18 };

static int line_count(const FishUI *ui)
{
    switch (ui->screen) {
        case FISH_SETTINGS: return ui->config_ready ? SETTINGS_LINES : 4;
        case FISH_DEVICE: return DEVICE_LINES;
        case FISH_SERIAL: return ui->readers->count;
        case FISH_FLASH:
            if (!ui->readers->raw[0]) return 0;
            if (ui->alternate) return ((int)strlen(ui->readers->raw) + RAW_COLS - 1) / RAW_COLS;
            return 1 + ui->readers->snapshot.count + DECOR_KINDS;
        default: return 0;
    }
}

void fish_ui_log(FishUI *ui, bool received, const char *line)
{
    FishReaders *r = ui->readers;
    if (!r || (ui->screen == FISH_SERIAL && ui->alternate)) return;
    // Do not put credentials, pairing keys or button navigation into history.
    if (!strncmp(line, "KEY ", 4) || !strncmp(line, "OK KEY ", 7) ||
        !strncmp(line, "HOST_NETWORK ", 13) || !strcmp(line, "OK HOST_NETWORK")) return;
    if (!strncmp(line, "WIFI ", 5) && (strchr(line, '|') || !strncmp(line, "WIFI SAVED ", 11)))
        line = "WIFI HIDDEN";
    if (!strncmp(line, "RADIO_LINK ", 11)) line = "RADIO LINK HIDDEN";
    bool follow = ui->screen == FISH_SERIAL && ui->cursor >= r->count - 1;
    while (*line) {
        char *row = r->log[r->head];
        row[0] = received ? '<' : '>';
        row[1] = ' ';
        int n = 2;
        while (*line && n < FISH_LOG_COLS) {
            unsigned char ch = *line++;
            row[n++] = ch >= 32 && ch <= 126 ? ch : '?';
        }
        row[n] = 0;
        r->head = (r->head + 1) % FISH_LOG_ROWS;
        if (r->count < FISH_LOG_ROWS) ++r->count;
        else if (ui->screen == FISH_SERIAL && ui->cursor) --ui->cursor;
    }
    if (follow && r->count) ui->cursor = r->count - 1;
}

static void enter(FishUI *ui, FishScreen screen, double now)
{
    ui->screen = screen;
    ui->cursor = screen == FISH_SETTINGS ? (int)ui->language : 0;
    ui->alternate = false;
    if (screen == FISH_SERIAL && ui->readers->count) ui->cursor = ui->readers->count - 1;
    ui->entered_at = now;
    ui->direction = 0;
    ui->protected_until = 0;
    ui->transport_failed_until = 0;
}

static void move(FishUI *ui, int *selection, int count, int direction, double now)
{
    if (count < 2) return;
    ui->previous = *selection;
    *selection = (*selection + direction + count) % count;
    ui->direction = direction;
    ui->scrolled_at = now;
}

#include "fishing.inc"

FishUIChange fish_ui_key(FishUI *ui, Tank *tank, FishKey key, double now)
{
    if (ui->fish >= tank->count) ui->fish = 0;
    if (ui->screen == FISH_FISHING) {
        CastPhase before = ui->fishing.phase;
        fish_ui_tick(ui, now);
        if (before == CAST_LANDED && key == FISH_OK && ui->cursor == 0)
            return land(ui, tank, now);
        if (before == ui->fishing.phase || ui->fishing.phase == CAST_BITE)
            fishing_key(ui, key, now);
        return FISH_UI_NAVIGATION;
    }
    if (key == FISH_HOLD) {
        static const FishScreen back[] = {FISH_HOME, FISH_AQUARIUM, FISH_AQUARIUM,
                                         FISH_COLLECTION, FISH_HOME, FISH_HOME, FISH_HOME, FISH_DECOR, FISH_HOME, FISH_HOME};
        enter(ui, back[ui->screen], now);
        return FISH_UI_NAVIGATION;
    }

    int step = key == FISH_LEFT ? -1 : 1;
    switch (ui->screen) {
        case FISH_FISHING: break;
        case FISH_AQUARIUM:
            if (key == FISH_OK) enter(ui, FISH_COLLECTION, now);
            break;
        case FISH_HOME:
            if (key == FISH_OK) {
                enter(ui, menu_item(ui, ui->tab), now);
                if (ui->screen == FISH_FISHING) aim(&ui->fishing, now);
            } else move(ui, &ui->tab, menu_size(ui), step, now);
            break;
        case FISH_COLLECTION:
            if (key == FISH_OK) {
                if (tank->count) {
                    ui->action = 1;
                    enter(ui, FISH_ACTIONS, now);
                }
            } else move(ui, &ui->fish, tank->count, step, now);
            break;
        case FISH_ACTIONS:
            if (!tank->count) {
                enter(ui, FISH_COLLECTION, now);
            } else if (key != FISH_OK) {
                move(ui, &ui->action, 3, step, now);
                ui->protected_until = 0;
                ui->transport_failed_until = 0;
            } else {
                Fish *fish = &tank->items[ui->fish];
                if (ui->action == 2) return FISH_UI_TRANSPORT;
                if (ui->action == 1) {
                    fish->favorite = !fish->favorite;
                    ui->protected_until = 0;
                    return FISH_UI_SAVE_TANK;
                }
                if (fish->favorite) {
                    ui->protected_until = now + 1.5;
                    break;
                }
                memmove(fish, fish + 1, (size_t)(tank->count - ui->fish - 1) * sizeof(*fish));
                --tank->count;
                if (ui->fish >= tank->count) ui->fish = 0;
                enter(ui, FISH_COLLECTION, now);
                return FISH_UI_SAVE_TANK;
            }
            break;
        case FISH_DECOR:
            if (key != FISH_OK) move(ui, &ui->decor, DECOR_KINDS, step, now);
            else if (tank->owned[ui->decor]) {
                bool empty = decor_placed(tank, ui->decor) == tank->owned[ui->decor];
                for (int i = 0; i < DECOR_SLOTS; ++i) {
                    int slot = (ui->slot + i) % DECOR_SLOTS;
                    if (tank->slots[slot] == (empty ? ui->decor + 1 : 0)) {
                        ui->slot = slot;
                        break;
                    }
                }
                enter(ui, FISH_PLACE, now);
            }
            break;
        case FISH_PLACE:
            if (key != FISH_OK) move(ui, &ui->slot, DECOR_SLOTS, step, now);
            else {
                if (tank->slots[ui->slot] == ui->decor + 1) tank->slots[ui->slot] = 0;
                else if (decor_placed(tank, ui->decor) < tank->owned[ui->decor])
                    tank->slots[ui->slot] = ui->decor + 1;
                else break;
                enter(ui, FISH_DECOR, now);
                return FISH_UI_SAVE_TANK;
            }
            break;
        case FISH_SETTINGS:
        case FISH_DEVICE:
        case FISH_SERIAL:
        case FISH_FLASH:
            if (key != FISH_OK) {
                int next = ui->cursor + step;
                if (next >= 0 && next < line_count(ui)) ui->cursor = next;
            } else if (ui->screen == FISH_SETTINGS && ui->cursor < 2 && ui->cursor != (int)ui->language) {
                ui->language = (FishLanguage)ui->cursor;
                return FISH_UI_SAVE_LANGUAGE;
            } else if (ui->screen == FISH_DEVICE && !ui->cursor && ui->update != FISH_UPDATE_CHECKING &&
                       ui->update != FISH_UPDATE_INSTALLING && ui->update != FISH_UPDATE_UNAVAILABLE) {
                return FISH_UI_UPDATE;
            } else if (ui->screen == FISH_FLASH || ui->screen == FISH_SERIAL) {
                ui->alternate = !ui->alternate;
                if (ui->screen == FISH_FLASH) ui->cursor = 0;
                else if (!ui->alternate && ui->readers->count) ui->cursor = ui->readers->count - 1;
            }
            break;
    }
    return FISH_UI_NAVIGATION;
}

typedef struct {
    int width, top, bottom;
    uint16_t *pixels;
} MenuSurface;

// Neutral RGB565 surfaces keep the sprites in focus.
enum {
    INK = 0x0841, PANEL = 0x1082, STRIPE = 0x18c3, FOCUS = 0x3186,
    BORDER = 0x4208, DETAIL = 0x630c, WHITE = 0xef7d, MUTED = 0xad55,
    SAGE = 0x9db2, SAND = 0xd630, RED = 0xe36c
};

static int min_int(int a, int b) { return a < b ? a : b; }
static int max_int(int a, int b) { return a > b ? a : b; }

static void rect(MenuSurface s, int x, int y, int w, int h, uint16_t color)
{
    int left = max_int(x, 0), right = min_int(x + w, s.width);
    for (int row = max_int(y, s.top); row < min_int(y + h, s.bottom); ++row) {
        uint16_t *pixels = s.pixels + (row - s.top) * s.width;
        for (int col = left; col < right; ++col) pixels[col] = color;
    }
}

void fish_draw_portal(int width, int height, int first_row, int rows, int side, int top,
                      int bottom, double seconds, uint16_t *pixels)
{
    MenuSurface s = {width, first_row, first_row + rows, pixels};
    top = max_int(top, 0);
    bottom = min_int(bottom, height - fish_sand_height(height));
    int span = bottom - top;
    if (span < 2) return;

    int count = min_int(20, 1 + (span - 1) / 6);
    for (int i = 0; i < count; ++i) {
        double phase = seconds * (1.1 + 0.1 * (i % 5)) + 0.23 * i;
        double age = phase - floor(phase);
        if (age >= 0.64) continue;
        int depth = (int)(age * 8);
        int row = top + (count > 1 ? i * (span - 1) / (count - 1) : span / 2);
        int drift = (int)(age * (i % 2 ? 3 : -3));
        int y = max_int(top, min_int(bottom - 1, row + drift));
        if (y < s.top || y >= s.bottom) continue;
        int x = side < 0 ? depth : width - 2 - depth;
        unsigned alpha = (unsigned)(35 - 25 * age);
        uint16_t *pixel = s.pixels + (y - s.top) * width;
        int right = min_int(x + 2, width);
        for (int col = max_int(x, 0); col < right; ++col) {
            unsigned red = pixel[col] >> 11;
            unsigned green = (pixel[col] >> 5) & 63;
            unsigned blue = pixel[col] & 31;
            red += ((31 - red) * alpha + 50) / 100;
            green += ((63 - green) * alpha + 50) / 100;
            blue += ((31 - blue) * alpha + 50) / 100;
            pixel[col] = (uint16_t)((red << 11) | (green << 5) | blue);
        }
    }
}

static void frame(MenuSurface s, int x, int y, int w, int h, uint16_t color)
{
    rect(s, x + 1, y, w - 2, 1, color);
    rect(s, x + 1, y + h - 1, w - 2, 1, color);
    rect(s, x, y + 1, 1, h - 2, color);
    rect(s, x + w - 1, y + 1, 1, h - 2, color);
}

// Five pixels per row. Cyrillic letters with identical outlines reuse Latin glyphs.
typedef struct { unsigned code; uint8_t rows[7]; } Glyph;
static const Glyph glyphs[] = {
    {'0',{14,17,19,21,25,17,14}}, {'1',{4,12,4,4,4,4,14}},
    {'2',{14,17,1,2,4,8,31}}, {'3',{30,1,1,14,1,1,30}},
    {'4',{2,6,10,18,31,2,2}}, {'5',{31,16,16,30,1,1,30}},
    {'6',{14,16,16,30,17,17,14}}, {'7',{31,1,2,4,8,8,8}},
    {'8',{14,17,17,14,17,17,14}}, {'9',{14,17,17,15,1,1,14}},
    {'A',{14,17,17,31,17,17,17}}, {'B',{30,17,17,30,17,17,30}},
    {'C',{14,17,16,16,16,17,14}}, {'D',{30,17,17,17,17,17,30}},
    {'E',{31,16,16,30,16,16,31}}, {'F',{31,16,16,30,16,16,16}},
    {'G',{14,17,16,23,17,17,15}}, {'H',{17,17,17,31,17,17,17}},
    {'I',{14,4,4,4,4,4,14}}, {'J',{7,2,2,2,2,18,12}},
    {'K',{17,18,20,24,20,18,17}}, {'L',{16,16,16,16,16,16,31}},
    {'M',{17,27,21,21,17,17,17}}, {'N',{17,25,21,19,17,17,17}},
    {'O',{14,17,17,17,17,17,14}}, {'P',{30,17,17,30,16,16,16}},
    {'Q',{14,17,17,17,21,18,13}}, {'R',{30,17,17,30,20,18,17}},
    {'S',{15,16,16,14,1,1,30}}, {'T',{31,4,4,4,4,4,4}},
    {'U',{17,17,17,17,17,17,14}}, {'V',{17,17,17,17,17,10,4}},
    {'W',{17,17,17,21,21,21,10}}, {'X',{17,17,10,4,10,17,17}},
    {'Y',{17,17,10,4,4,4,4}}, {'Z',{31,1,2,4,8,16,31}},
    {'-',{0,0,0,31,0,0,0}}, {'.',{0,0,0,0,0,0,4}},
    {'/',{1,1,2,4,8,16,16}}, {'%',{25,25,2,4,8,19,19}},
    {'=',{0,0,31,0,31,0,0}}, {',',{0,0,0,0,0,4,8}}, {'+',{0,4,4,31,4,4,0}},
    {'[',{14,8,8,8,8,8,14}}, {']',{14,2,2,2,2,2,14}}, {'|',{4,4,4,4,4,4,4}},
    {'<',{0,2,4,8,4,2,0}}, {'>',{0,8,4,2,4,8,0}}, {'!',{4,4,4,4,4,0,4}},
    {'*',{0,21,14,31,14,21,0}}, {':',{0,4,4,0,4,4,0}}, {'_',{0,0,0,0,0,0,31}},
    {'?',{14,17,1,2,4,0,4}}, {' ',{0}},
    {0x411,{31,16,16,30,17,17,30}}, {0x413,{31,16,16,16,16,16,16}},
    {0x414,{14,10,10,10,18,31,17}}, {0x416,{21,21,14,4,14,21,21}},
    {0x417,{14,17,1,6,1,17,14}}, {0x418,{17,17,19,21,25,17,17}},
    {0x419,{10,4,17,19,21,25,17}}, {0x41b,{7,9,9,9,9,9,17}},
    {0x41f,{31,17,17,17,17,17,17}}, {0x423,{17,17,17,15,1,1,30}},
    {0x424,{4,14,21,21,21,14,4}}, {0x426,{18,18,18,18,18,31,1}},
    {0x427,{17,17,17,15,1,1,1}}, {0x428,{21,21,21,21,21,21,31}},
    {0x429,{21,21,21,21,21,31,1}}, {0x42b,{17,17,17,29,21,21,29}},
    {0x42c,{16,16,16,30,17,17,30}}, {0x42d,{14,17,1,7,1,17,14}},
    {0x42e,{18,21,21,29,21,21,18}}, {0x42f,{15,17,17,15,5,9,17}},
};

static unsigned next_code(const char **text)
{
    unsigned a = (uint8_t)*(*text)++;
    if (a == 0xd0 || a == 0xd1) {
        unsigned b = (uint8_t)*(*text)++;
        return ((a & 31) << 6) | (b & 63);
    }
    return a;
}

static const uint8_t *glyph(unsigned code)
{
    if (code >= 'a' && code <= 'z') code -= 'a' - 'A';
    switch (code) {
        case 0x410: code = 'A'; break; case 0x412: code = 'B'; break;
        case 0x415: code = 'E'; break; case 0x41a: code = 'K'; break;
        case 0x41c: code = 'M'; break; case 0x41d: code = 'H'; break;
        case 0x41e: code = 'O'; break; case 0x420: code = 'P'; break;
        case 0x421: code = 'C'; break; case 0x422: code = 'T'; break;
        case 0x425: code = 'X'; break;
    }
    for (unsigned i = 0; i < sizeof(glyphs) / sizeof(*glyphs); ++i)
        if (glyphs[i].code == code) return glyphs[i].rows;
    static const uint8_t missing[] = {14,17,1,2,4,0,4};
    return missing;
}

static int text_width(const char *text, int scale)
{
    int count = 0;
    while (*text) { next_code(&text); ++count; }
    return count ? (count * 6 - 1) * scale : 0;
}

static void text_at(MenuSurface s, int x, int y, const char *text, int scale, uint16_t color)
{
    if (y + 7 * scale <= s.top || y >= s.bottom) return;
    while (*text) {
        const uint8_t *rows = glyph(next_code(&text));
        for (int row = 0; row < 7; ++row)
            for (int col = 0; col < 5; ++col)
                if (rows[row] & (16 >> col))
                    rect(s, x + col * scale, y + row * scale, scale, scale, color);
        x += 6 * scale;
    }
}

static void centered(MenuSurface s, int x, int y, const char *text, int scale, uint16_t color)
{
    text_at(s, x - text_width(text, scale) / 2, y, text, scale, color);
}

static const char *word(const FishUI *ui, const char *english, const char *russian)
{
    return ui->language == FISH_RU ? russian : english;
}

#include "menu_icons.inc"

static void menu_button(MenuSurface s, int width, int height, const char art[][width + 1],
                        int cx, int cy, bool selected, bool disabled)
{
    int left = cx - width / 2, top = cy - height / 2;
    for (int y = max_int(s.top, top); y < min_int(s.bottom, top + height); ++y) {
        const char *row = art[y - top];
        for (int x = max_int(0, left); x < min_int(s.width, left + width); ++x) {
            unsigned char ink = row[x - left];
            if (ink == '.') continue;
            uint16_t color = menu_ink[ink];
            if (disabled) color = (color & 0xf7de) >> 1;
            s.pixels[(y - s.top) * s.width + x] = color;
        }
    }
    if (selected) {
        frame(s, left, top, width, height, INK);
        frame(s, left - 1, top - 1, width + 2, height + 2, SAND);
        rect(s, cx - 4, top + height + 2, 8, 1, SAND);
    }
}

static int menu_art(FishScreen screen)
{
    static const int art[] = {[FISH_COLLECTION] = 0, [FISH_SETTINGS] = 1, [FISH_DEVICE] = 2,
                              [FISH_DECOR] = 3, [FISH_SERIAL] = 4, [FISH_FLASH] = 5, [FISH_FISHING] = 6};
    return screen >= FISH_HOME && screen <= FISH_FISHING ? art[screen] : 0;
}

static double progress(double elapsed, double duration)
{
    if (elapsed <= 0) return 0;
    if (elapsed >= duration) return 1;
    double t = elapsed / duration;
    return t * t * (3 - 2 * t);
}

// Keep each motif in absolute coordinates so split DMA bands join seamlessly.
static void reef(MenuSurface s, int bottom)
{
    rect(s, 0, 12, s.width, bottom - 12, PANEL);
    if (bottom < 60) return;
    if (bottom >= 180) {
        // Broken glints on the surface, in two staggered rows.
        for (int x = 1; x < s.width; x += 16) {
            int y = 16 + (x / 16 % 2) * 2;
            rect(s, x, y, 8, 2, BORDER);
            rect(s, x + 8, 34 - y, 8, 2, BORDER);
            rect(s, x + 4, y + 6, 4, 1, DETAIL);
        }
    }
    int unit = bottom > 175 ? 2 : 1;
    for (int side = 0; side < 2; ++side) {
        int edge = side ? s.width - 1 : 0, dir = side ? -1 : 1;
        for (int i = 0; i < 6; ++i) {
            int x = edge + dir * (4 + ((i * 13 + side * 5) % 17) * unit);
            int y = 16 + (bottom - 20) * (i * 2 + side) / 13;
            if (i % 3) rect(s, x, y, unit, unit, DETAIL);
            else {
                frame(s, x, y, 3 * unit, 3 * unit, BORDER);
                rect(s, x, y, unit, unit, DETAIL);
            }
        }
        // Branching coral and a rock shelf at each edge.
        for (int i = 0; i < 3; ++i) {
            int x = edge + dir * (4 + 8 * i) * unit;
            int y = bottom - (11 + (i * 7 + side * 9) % 17) * unit;
            uint16_t color = i == 1 ? 0x39a6 : 0x2985;
            rect(s, x - unit, y, 3 * unit, bottom - y, color);
            rect(s, x - unit, y, 3 * unit, unit, i == 1 ? 0x7b6c : DETAIL);
            for (int j = -1; j <= 1; j += 2) {
                int yy = y + (6 + j * 2) * unit;
                rect(s, x + min_int(0, j * 4) * unit, yy, 5 * unit, 2 * unit, color);
                rect(s, x + (j * 4 - 1) * unit, yy - 3 * unit, 2 * unit, 5 * unit, color);
            }
        }
        for (int i = 0; i < 7; ++i) {
            int h = (2 + (5 * i + side) % 6) * unit;
            int x = side ? s.width - (i + 1) * 5 * unit : i * 5 * unit;
            rect(s, x, bottom - h, 5 * unit, h, INK);
            rect(s, x, bottom - h, 5 * unit, unit, BORDER);
        }
    }
}

static void header(MenuSurface s, const char *title, int size, int scale)
{
    rect(s, 0, 0, s.width, size, INK);
    int gap = (s.width - text_width(title, scale)) / 2;
    for (int side = 0; side < 2; ++side) {
        int x = side ? s.width - gap + 5 : gap - 8;
        rect(s, side ? x + 5 : 3, size / 2, gap - 13, 1, BORDER);
        rect(s, x, size / 2 - 1, 3, 3, DETAIL);
        rect(s, x + 1, size / 2 - 2, 1, 5, DETAIL);
    }
    centered(s, s.width / 2, (size - 7 * scale) / 2, title, scale, WHITE);
    rect(s, 0, size - 1, s.width, 1, BORDER);
    rect(s, gap - 2, size - 1, s.width - 2 * gap + 4, 1, DETAIL);
}

static void chevron(MenuSurface s, int x, int y, int direction, int size)
{
    rect(s, x - 5, y - 7, 11, 15, INK);
    for (int j = -size; j <= size; ++j)
        rect(s, x - 1 + direction * (abs(j) - 1), y + j, 2, 1, SAND);
}

static void badge_rect(MenuSurface s, int x, int y, int w, int h, uint16_t color)
{
    enum { scale = 2 };
    rect(s, x * scale, y * scale, w * scale, h * scale, color);
}

static void status_badge(MenuSurface s, int percent, bool online)
{
    if (online) {
        // Nine pixels across, with a one-pixel gap between the arcs.
        static const uint16_t wifi[] = {0x07c, 0x183, 0x038, 0x044, 0x010, 0x010};
        int left = percent < 0 ? 0 : 19;
        badge_rect(s, left, 0, 13, 9, INK);
        badge_rect(s, left + 12, 0, 1, 9, BORDER);
        badge_rect(s, left, 8, 13, 1, SAGE);
        for (int y = 0; y < 6; ++y)
            for (int x = 0; x < 9; ++x)
                if (wifi[y] & (1 << x)) badge_rect(s, left + 2 + x, y + 1, 1, 1, WHITE);
    }
    if (percent < 0) return;
    percent = min_int(percent, 100);
    static const uint8_t digits[][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
        {7,4,7,1,7}, {7,4,7,5,7}, {7,1,2,2,2}, {7,5,7,5,7}, {7,5,7,1,7},
        {5,1,2,4,5}, // %
    };
    enum { width = 19, height = 9 };
    uint16_t color = percent <= 20 ? RED : WHITE;
    char label[5];
    snprintf(label, sizeof(label), "%d%%", percent);
    badge_rect(s, 0, 0, width, height, INK);
    badge_rect(s, width - 1, 0, 1, height, BORDER);
    badge_rect(s, 0, height - 1, width, 1, BORDER);
    badge_rect(s, 0, height - 1, (width - 1) * percent / 100, 1, percent <= 20 ? RED : SAGE);
    for (int i = 0; label[i]; ++i) {
        const uint8_t *rows = digits[label[i] == '%' ? 10 : label[i] - '0'];
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 3; ++x)
                if (rows[y] & (4 >> x)) badge_rect(s, 2 + i * 4 + x, 2 + y, 1, 1, color);
    }
}

static void scrollbar(MenuSurface s, int height, bool vertical, int first, int count, int visible)
{
    if (count <= visible) return;
    int length = vertical ? height - 16 : s.width - 8;
    int thumb = max_int(4, length * visible / count);
    int offset = (length - thumb) * first / (count - visible);
    if (vertical) {
        rect(s, s.width - 3, 14, 2, length, BORDER);
        rect(s, s.width - 3, 14 + offset, 2, thumb, SAGE);
    } else {
        rect(s, 4, height - 2, length, 2, BORDER);
        rect(s, 4 + offset, height - 2, thumb, 2, SAGE);
    }
}

static void collection(MenuSurface s, const FishUI *ui, const Tank *tank, int height,
                       int top, int scale, double now)
{
    if (!tank->count) {
        reef(s, height);
        menu_button(s, 40, 30, home_art[0], s.width / 2, height / 2 - 5, false, false);
        centered(s, s.width / 2, height / 2 + 15, word(ui, "NO FISH", "НЕТ РЫБ"), scale, WHITE);
        return;
    }
    int index = min_int(ui->fish, tank->count - 1);
    const Fish *fish = &tank->items[index];
    int actions_y = height - 20;
    int action_y = actions_y - 10;
    int name_y = ui->screen == FISH_ACTIONS ? action_y - 9 * scale : height - 19 * scale;
    if (height >= 180) name_y -= 12;
    reef(s, name_y - 3);
    rect(s, 0, name_y - 3, s.width, 1, BORDER);
    int fish_y = (top + name_y) / 2;
    int varied_scale = min_int(s.width * 100 / 93, max_int(35, (name_y - top - 4) * 100 / 56));
    double slide = ui->screen == FISH_COLLECTION && ui->direction && ui->previous < tank->count
        ? 1 - progress(now - ui->scrolled_at, 0.22) : 0;
    int shift = (int)lround(slide * s.width * ui->direction);
    int sprite_top = max_int(s.top, top), sprite_bottom = min_int(s.bottom, name_y - 1);
    if (sprite_bottom > sprite_top) {
        uint16_t *pixels = s.pixels + (sprite_top - s.top) * s.width;
        if (shift)
            fish_draw_sprite(&tank->items[ui->previous], s.width, sprite_top, sprite_bottom - sprite_top,
                             s.width / 2 + shift - s.width * ui->direction, fish_y, varied_scale, now, pixels);
        fish_draw_sprite(fish, s.width, sprite_top, sprite_bottom - sprite_top, s.width / 2 + shift,
                         fish_y, varied_scale, now, pixels);
    }

    centered(s, s.width / 2, name_y, fish_name(fish), height >= 180 && text_width(fish_name(fish), 2) <= s.width - 4 ? 2 : scale, WHITE);
    if (fish->favorite)
        menu_button(s, 16, 16, action_art[1], s.width - 11, top + 10, false, false);

    if (ui->screen == FISH_COLLECTION) {
        char position[10];
        snprintf(position, sizeof(position), "%u/%u", (unsigned)(index + 1), (unsigned)tank->count);
        centered(s, s.width / 2, height - 11 * scale, position, scale, SAGE);
        scrollbar(s, height, false, index, tank->count, 1);
        if (tank->count > 1) {
            chevron(s, 7 * scale, fish_y, 1, 3 * scale);
            chevron(s, s.width - 7 * scale, fish_y, -1, 3 * scale);
        }
        return;
    }

    for (int i = 0; i < 3; ++i) {
        int cx = s.width / 2 + (i - 1) * 26;
        menu_button(s, 16, 16, action_art[i], cx, actions_y + 8, i == ui->action,
                    i == 0 && fish->favorite);
    }
    bool protected = ui->protected_until > now || (ui->action == 0 && fish->favorite);
    bool failed = ui->action == 2 && ui->transport_failed_until > now;
    const char *label = failed ? word(ui, "NO PASSAGE", "НЕТ ПРОХОДА")
        : ui->action == 2 ? word(ui, "TRANSPORT", "ПЕРЕНОС")
        : protected ? word(ui, "UNFAVORITE FIRST", "СНИМИТЕ ИЗБР.")
        : ui->action == 0 ? word(ui, "DELETE", "УДАЛИТЬ")
        : fish->favorite ? word(ui, "UNFAVORITE", "УБРАТЬ ИЗ ИЗБР.")
                         : word(ui, "FAVORITE", "В ИЗБРАННОЕ");
    centered(s, s.width / 2, action_y, label, 1, protected || failed ? SAND : SAGE);
}

static void home(MenuSurface s, const FishUI *ui, int height, int top, int scale, double now)
{
    const char *labels[] = {word(ui, "COLLECTION", "КОЛЛЕКЦИЯ"), word(ui, "SETTINGS", "НАСТРОЙКИ"),
                            word(ui, "FIRMWARE", "ПРОШИВКА"), word(ui, "DECOR", "ДЕКОР"),
                            "SERIAL", "FLASH", word(ui, "FISHING", "РЫБАЛКА")};
    int count = menu_size(ui);
    bool compact = height < 98;
    int columns = compact ? 3 : 2;
    int total_rows = (count + 1) / 2;
    int rows = compact ? 1 : min_int(total_rows, (height - top - 10) / (height >= 180 ? 48 : 40));
    int first = compact ? 0 : max_int(0, ui->tab / 2 - rows + 1);
    int cell_w = min_int(52, s.width / columns);
    int cell_h = compact ? 36 : height >= 180 ? 48 : 40;
    int label_scale = !compact && s.width >= 130 && height >= 180 ? 2 : scale;
    int grid_h = rows * cell_h;
    int footer = height - 10 * label_scale - (compact ? 3 : 1);
    reef(s, footer);
    rect(s, 0, footer, s.width, 1, BORDER);
    int y = top + (height - top - grid_h - 10 * label_scale) / 2;
    for (int i = 0; i < columns * rows; ++i) {
        int tab = compact ? (ui->tab + i + count - 1) % count : first * columns + i;
        if (tab >= count) break;
        int cx = (s.width - columns * cell_w) / 2 + (i % columns) * cell_w + cell_w / 2;
        if (!compact && tab == count - 1 && (count & 1)) cx = s.width / 2;
        int cy = y + (i / columns) * cell_h + cell_h / 2;
        bool selected = tab == ui->tab;
        if (selected && ui->direction && now - ui->scrolled_at < 0.12) --cy;
        menu_button(s, 40, 30, home_art[menu_art(menu_item(ui, tab))], cx, cy, selected, false);
    }
    centered(s, s.width / 2, footer + 2 * label_scale, labels[menu_art(menu_item(ui, ui->tab))], label_scale, WHITE);
    if (compact) scrollbar(s, height, false, ui->tab, count, 1);
    else scrollbar(s, height, true, first, total_rows, rows);
}

static const char *update_label(const FishUI *ui)
{
    const char *actions[] = {word(ui, "CHECK UPDATE", "ПРОВЕРИТЬ"), word(ui, "UPDATE VIA USB", "ОБНОВЛ. ПО USB"),
                            word(ui, "CHECKING", "ПРОВЕРКА"), word(ui, "UP TO DATE", "АКТУАЛЬНО"),
                            word(ui, "INSTALL UPDATE", "ОБНОВИТЬ"), word(ui, "INSTALLING", "ОБНОВЛЕНИЕ"),
                            word(ui, "NO WI-FI", "НЕТ WI-FI"), word(ui, "RETRY UPDATE", "ПОВТОРИТЬ")};
    const char *action = actions[ui->update];
    if (ui->virtual_device) {
        if (ui->update == FISH_UPDATE_UNAVAILABLE) action = word(ui, "UPDATE IN APP", "ОБНОВЛ. В MAC");
        if (ui->update == FISH_UPDATE_IDLE) action = word(ui, "CHECK GITHUB", "ПРОВЕРИТЬ GITHUB");
        if (ui->update == FISH_UPDATE_AVAILABLE) action = word(ui, "OPEN RELEASE", "ОТКРЫТЬ РЕЛИЗ");
    }
    return action;
}

#include "reader_views.inc"
#include "fishing_view.inc"

static void render_scene(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                    double now, double swim_time, int battery_percent, const char *version,
                    const FishPassage *passages, int count, const FishArrival *arrivals, uint16_t *pixels)
{
    MenuSurface s = {width, first_row, first_row + rows, pixels};
    bool solo = count == 1 && passages[0].solo;
    if (ui->screen == FISH_AQUARIUM || ui->screen == FISH_PLACE || solo) {
        fish_render_crossings(tank, width, height, first_row, rows, swim_time, passages, count, arrivals, pixels);
        if (!solo && ui->screen == FISH_PLACE) {
            int x, w, h, bottom = height - fish_sand_height(height);
            decor_bounds(ui->decor, ui->slot, width, height, &x, &w, &h);
            int id = tank->slots[ui->slot];
            bool remove = id == ui->decor + 1;
            bool available = decor_placed(tank, ui->decor) < tank->owned[ui->decor];
            const char *hint = remove ? word(ui, "REMOVE", "УБРАТЬ") :
                !available ? word(ui, "NONE LEFT", "НЕТ В ЗАПАСЕ") :
                id ? word(ui, "REPLACE", "ЗАМЕНИТЬ") : word(ui, "PLACE", "ПОСТАВИТЬ");
            if (!remove && available)
                decor_draw(ui->decor, width, first_row, rows, x, bottom, w, h, swim_time, pixels);
            uint16_t color = remove || !available ? RED : SAND;
            frame(s, x - 1, bottom - h - 1, w + 2, h + 4, color);
            header(s, hint, 12, 1);
            for (int i = 0; i < DECOR_SLOTS; ++i)
                rect(s, width / 2 + (i - DECOR_SLOTS / 2) * 6 - 2, height - 4,
                     4, 2, i == ui->slot ? SAND : tank->slots[i] ? WHITE : INK);
        } else if (!solo) status_badge(s, battery_percent, ui->online);
        return;
    }
    rect(s, 0, first_row, width, rows, INK);
    const int scale = 1;
    const int top = 12;
    const char *title = "";
    switch (ui->screen) {
        case FISH_AQUARIUM:
        case FISH_PLACE: break;
        case FISH_FISHING: fishing_view(s, ui, height, now); return;
        case FISH_DECOR: {
            title = word(ui, "DECOR", "ДЕКОР");
            int total = (DECOR_KINDS + 2) / 3;
            int rows = min_int(total, max_int(1, (height - top) / 32));
            int first = max_int(0, ui->decor / 3 - rows + 1);
            int cw = (width - (rows < total ? 4 : 0)) / 3, ch = (height - top) / rows;
            int size = min_int(cw - 10, 48), icon_h = min_int(ch - 8, 64);
            for (int i = first * 3; i < (first + rows) * 3 && i < DECOR_KINDS; ++i) {
                int x = i % 3 * cw, y = top + (i / 3 - first) * ch;
                int icon_w = i == DECOR_TALL_KELP ? min_int(size, 10) : size;
                int h = i == DECOR_TALL_KELP ? icon_h : min_int(size, icon_h);
                int left = tank->owned[i] - decor_placed(tank, i);
                char amount[12];
                snprintf(amount, sizeof(amount), "%d", left);
                bool selected = i == ui->decor;
                uint16_t rim = selected ? SAND : BORDER;
                rect(s, x + 2, y + 2, cw - 5, ch - 5, selected ? FOCUS : PANEL);
                frame(s, x + 1, y + 1, cw - 3, ch - 3, rim);
                if (selected) frame(s, x + 2, y + 2, cw - 5, ch - 5, SAND);
                int floor = y + ch - 5 - max_int(0, (ch - icon_h - 12) / 2);
                rect(s, x + 3, floor, cw - 7, 2, selected ? DETAIL : BORDER);
                if (ch > 25) {
                    frame(s, x + 5, y + 7, 3, 3, DETAIL);
                    rect(s, x + 9, y + 5, 1, 1, DETAIL);
                }
                decor_draw(i, width, first_row, s.bottom - s.top, x + (cw - icon_w - 3) / 2,
                           floor, icon_w, h, now, pixels);
                int badge = left < 10 ? 8 : 14;
                rect(s, x + cw - badge - 4, y + 3, badge, 9, selected ? SAND : INK);
                text_at(s, x + cw - badge - 2, y + 4, amount, 1, selected ? INK : left ? WHITE : MUTED);
            }
            scrollbar(s, height, true, first, total, rows);
            break;
        }
        case FISH_HOME:
            title = word(ui, "MENU", "МЕНЮ");
            home(s, ui, height, top, scale, now);
            break;
        case FISH_COLLECTION:
        case FISH_ACTIONS:
            title = word(ui, "COLLECTION", "КОЛЛЕКЦИЯ");
            collection(s, ui, tank, height, top, scale, now);
            break;
        case FISH_SETTINGS:
        case FISH_DEVICE:
        case FISH_SERIAL:
        case FISH_FLASH:
            title = ui->screen == FISH_SETTINGS ? word(ui, "SETTINGS", "НАСТРОЙКИ") :
                    ui->screen == FISH_DEVICE ? word(ui, "FIRMWARE", "ПРОШИВКА") :
                    ui->screen == FISH_SERIAL ? "SERIAL READER" : "FLASH READER";
            reader(s, ui, height, version, now);
            break;
    }
    header(s, title, top, scale);
    double fade = progress(now - ui->entered_at, 0.17);
    if (fade < 1) {
        unsigned brightness = 17 + (unsigned)(15 * fade);
        for (int i = 0; i < width * rows; ++i) {
            unsigned pixel = pixels[i];
            pixels[i] = ((((pixel >> 11) * brightness) >> 5) << 11)
                        | (((((pixel >> 5) & 63) * brightness) >> 5) << 5)
                        | (((pixel & 31) * brightness) >> 5);
        }
    }
}

void fish_ui_render_crossings(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                            double now, double swim_time, int battery_percent, const char *version,
                            const FishPassage *passages, int count, const FishArrival *arrivals, uint16_t *pixels)
{
    if (ui->screen == FISH_AQUARIUM || ui->screen == FISH_PLACE || (count == 1 && passages[0].solo) || width < 220 || height < 128) {
        render_scene(ui, tank, width, height, first_row, rows, now, swim_time, battery_percent, version,
                     passages, count, arrivals, pixels);
        return;
    }

    // Render text, icons, frames and sprites in the same logical grid, then expand the band.
    int logical_width = width / 2;
    int logical_top = first_row / 2;
    int logical_rows = (first_row + rows + 1) / 2 - logical_top;
    render_scene(ui, tank, logical_width, (height + 1) / 2, logical_top, logical_rows,
                 now, swim_time, battery_percent, version, NULL, 0, NULL, pixels);
    // Expand backwards so the source band can share the DMA buffer, including odd band offsets.
    for (int row = rows - 1; row >= 0; --row) {
        int source = ((first_row + row) / 2 - logical_top) * logical_width;
        int target = row * width;
        if (width & 1) pixels[target + width - 1] = 0;
        for (int x = logical_width - 1; x >= 0; --x) {
            uint16_t color = pixels[source + x];
            pixels[target + 2 * x + 1] = color;
            pixels[target + 2 * x] = color;
        }
    }
}

void fish_ui_render_routes(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                           double now, double swim_time, int battery_percent, const char *version,
                           const FishPassage *passage, const FishArrival *arrivals, uint16_t *pixels)
{
    fish_ui_render_crossings(ui, tank, width, height, first_row, rows, now, swim_time, battery_percent,
                             version, passage, passage ? 1 : 0, arrivals, pixels);
}

void fish_ui_render_passage(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                            double now, double swim_time, int battery_percent, const char *version,
                            const FishPassage *passage, uint16_t *pixels)
{
    fish_ui_render_routes(ui, tank, width, height, first_row, rows, now, swim_time, battery_percent,
                          version, passage, NULL, pixels);
}

void fish_ui_render(const FishUI *ui, const Tank *tank, int width, int height, int first_row, int rows,
                    double now, double swim_time, int battery_percent, const char *version, uint16_t *pixels)
{
    fish_ui_render_passage(ui, tank, width, height, first_row, rows, now, swim_time, battery_percent, version,
                           NULL, pixels);
}
