#include "aquarium.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

FishUI fish_ui_init(FishLanguage language)
{
    return (FishUI){.language = language == FISH_RU ? FISH_RU : FISH_EN,
                    .update = FISH_UPDATE_UNAVAILABLE, .flash_used = -1, .flash_free = -1};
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
    static const char *const names[] = {"AQUARIUM", "HOME", "COLLECTION", "ACTIONS", "SETTINGS", "DEVICE", "DECOR", "PLACE"};
    return names[screen];
}

static void enter(FishUI *ui, FishScreen screen, double now)
{
    ui->screen = screen;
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

FishUIChange fish_ui_key(FishUI *ui, Tank *tank, FishKey key, double now)
{
    if (ui->fish >= tank->count) ui->fish = 0;
    if (key == FISH_HOLD) {
        static const FishScreen back[] = {FISH_HOME, FISH_AQUARIUM, FISH_AQUARIUM,
                                         FISH_COLLECTION, FISH_HOME, FISH_HOME, FISH_HOME, FISH_DECOR};
        enter(ui, back[ui->screen], now);
        return FISH_UI_NAVIGATION;
    }

    int step = key == FISH_LEFT ? -1 : 1;
    switch (ui->screen) {
        case FISH_AQUARIUM:
            if (key == FISH_OK) enter(ui, FISH_COLLECTION, now);
            break;
        case FISH_HOME:
            if (key == FISH_OK) {
                static const FishScreen screens[] = {FISH_COLLECTION, FISH_SETTINGS, FISH_DEVICE, FISH_DECOR};
                ui->language_choice = ui->language;
                enter(ui, screens[ui->tab], now);
            } else move(ui, &ui->tab, 4, step, now);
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
            if (key != FISH_OK) {
                move(ui, &ui->language_choice, 2, step, now);
            } else if ((int)ui->language != ui->language_choice) {
                ui->language = ui->language_choice;
                return FISH_UI_SAVE_LANGUAGE;
            }
            break;
        case FISH_DEVICE:
            if (key == FISH_OK && ui->update != FISH_UPDATE_CHECKING &&
                ui->update != FISH_UPDATE_INSTALLING && ui->update != FISH_UPDATE_UNAVAILABLE)
                return FISH_UI_UPDATE;
            break;
    }
    return FISH_UI_NAVIGATION;
}

typedef struct {
    int width, top, bottom;
    uint16_t *pixels;
} MenuSurface;

enum { WHITE = 0xef7d, MUTED = 0xad55, ACCENT = 0xdedb, BORDER = 0x4208,
       GOLD = 0xfe08, RED = 0xfb6e };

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

static void segment(MenuSurface s, int x, int y, int to_x, int to_y, uint16_t color)
{
    int dx = abs(to_x - x), dy = -abs(to_y - y), error = dx + dy;
    int sx = x < to_x ? 1 : -1, sy = y < to_y ? 1 : -1;
    for (;;) {
        rect(s, x, y, 1, 1, color);
        if (x == to_x && y == to_y) break;
        int twice = 2 * error;
        if (twice >= dy) { error += dy; x += sx; }
        if (twice <= dx) { error += dx; y += sy; }
    }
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
    return glyphs[sizeof(glyphs) / sizeof(*glyphs) - 1].rows;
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

typedef enum { ICON_FISH, ICON_SETTINGS, ICON_CHIP, ICON_DELETE, ICON_STAR, ICON_TRANSPORT } Icon;

static void icon(MenuSurface s, Icon type, int x, int y, int scale, uint16_t color)
{
#define STROKE(a,b,c,d) segment(s, x + (a)*scale, y + (b)*scale, x + (c)*scale, y + (d)*scale, color)
#define BAR(a,b,w,h) rect(s, x + (a)*scale, y + (b)*scale, (w)*scale, (h)*scale, color)
    switch (type) {
        case ICON_TRANSPORT:
            BAR(2,8,12,1); STROKE(10,4,14,8); STROKE(14,8,10,12);
            break;
        case ICON_FISH:
            STROKE(5,8,9,4); STROKE(9,4,12,4); STROKE(12,4,15,8);
            STROKE(15,8,12,12); STROKE(12,12,9,12); STROKE(9,12,5,8);
            STROKE(5,8,1,5); STROKE(1,5,1,11); STROKE(1,11,5,8); BAR(11,7,1,1);
            break;
        case ICON_SETTINGS:
            for (int i = 3; i <= 13; i += 5) { BAR(2,i,12,1); }
            BAR(5,2,2,3); BAR(10,7,2,3); BAR(7,12,2,3);
            break;
        case ICON_CHIP:
            frame(s, x + 3*scale, y + 3*scale, 10*scale, 10*scale, color);
            frame(s, x + 6*scale, y + 6*scale, 4*scale, 4*scale, color);
            for (int i = 5; i <= 11; i += 3) { BAR(i,1,1,2); BAR(i,13,1,2); BAR(1,i,2,1); BAR(13,i,2,1); }
            break;
        case ICON_DELETE:
            BAR(2,4,12,1); BAR(6,2,4,1);
            STROKE(4,5,5,14); STROKE(5,14,11,14); STROKE(11,14,12,5);
            BAR(7,7,1,5); BAR(9,7,1,5);
            break;
        case ICON_STAR: {
            static const uint8_t star[][2] = {{8,1},{10,6},{15,6},{11,9},{12,14},{8,11},
                                              {4,14},{5,9},{1,6},{6,6},{8,1}};
            for (unsigned i = 1; i < sizeof(star) / sizeof(*star); ++i)
                STROKE(star[i-1][0],star[i-1][1],star[i][0],star[i][1]);
            break;
        }
    }
#undef STROKE
#undef BAR
}

static double progress(double elapsed, double duration)
{
    if (elapsed <= 0) return 0;
    if (elapsed >= duration) return 1;
    double t = elapsed / duration;
    return t * t * (3 - 2 * t);
}

static int selected_x(const FishUI *ui, int selection, const int *centers, double now)
{
    if (!ui->direction) return centers[selection];
    double t = progress(now - ui->scrolled_at, 0.19);
    return (int)lround(centers[ui->previous] * (1 - t) + centers[selection] * t);
}

static void header(MenuSurface s, const char *title, int size, int scale)
{
    centered(s, s.width / 2, (size - 7 * scale) / 2, title, scale, WHITE);
    rect(s, 4, size - 1, s.width - 8, 1, BORDER);
    rect(s, s.width / 2 - 9 * scale, size - 1, 18 * scale, 1, ACCENT);
}

static void chevron(MenuSurface s, int x, int y, int direction, int size)
{
    segment(s, x, y, x + direction * size, y - size, MUTED);
    segment(s, x, y, x + direction * size, y + size, MUTED);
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
        badge_rect(s, left, 0, 13, 9, 0);
        badge_rect(s, left + 12, 0, 1, 9, BORDER);
        badge_rect(s, left, 8, 13, 1, BORDER);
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
    badge_rect(s, 0, 0, width, height, 0);
    badge_rect(s, width - 1, 0, 1, height, BORDER);
    badge_rect(s, 0, height - 1, width, 1, BORDER);
    for (int i = 0; label[i]; ++i) {
        const uint8_t *rows = digits[label[i] == '%' ? 10 : label[i] - '0'];
        for (int y = 0; y < 5; ++y)
            for (int x = 0; x < 3; ++x)
                if (rows[y] & (4 >> x)) badge_rect(s, 2 + i * 4 + x, 2 + y, 1, 1, color);
    }
}

static void collection(MenuSurface s, const FishUI *ui, const Tank *tank, int height,
                       int top, int scale, double now)
{
    if (!tank->count) {
        centered(s, s.width / 2, height / 2, word(ui, "NO FISH", "НЕТ РЫБ"), scale, MUTED);
        return;
    }
    int index = min_int(ui->fish, tank->count - 1);
    const Fish *fish = &tank->items[index];
    int actions_y = height - (scale == 1 ? 20 : 37);
    int action_y = actions_y - 10;
    int name_y = ui->screen == FISH_ACTIONS ? action_y - 9 * scale : height - 19 * scale;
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

    centered(s, s.width / 2, name_y, fish_name(fish), scale, WHITE);
    if (fish->favorite)
        icon(s, ICON_STAR, s.width - 20, top + 2, 1, GOLD);

    if (ui->screen == FISH_COLLECTION) {
        char position[10];
        snprintf(position, sizeof(position), "%u/%u", (unsigned)(index + 1), (unsigned)tank->count);
        centered(s, s.width / 2, height - 9 * scale, position, scale, MUTED);
        if (tank->count > 1) {
            chevron(s, 7 * scale, fish_y, 1, 3 * scale);
            chevron(s, s.width - 7 * scale, fish_y, -1, 3 * scale);
        }
        return;
    }

    int size = 17 * scale;
    int centers[] = {s.width / 2 - 26 * scale, s.width / 2, s.width / 2 + 26 * scale};
    int marker = selected_x(ui, ui->action, centers, now);
    frame(s, marker - size / 2 - 1, actions_y - 1, size + 2, size + 2, ACCENT);
    uint16_t delete_color = fish->favorite ? BORDER : RED;
    icon(s, ICON_DELETE, centers[0] - 8 * scale, actions_y, scale, delete_color);
    icon(s, ICON_STAR, centers[1] - 8 * scale, actions_y, scale, fish->favorite ? GOLD : WHITE);
    icon(s, ICON_TRANSPORT, centers[2] - 8 * scale, actions_y, scale, WHITE);
    bool protected = ui->protected_until > now || (ui->action == 0 && fish->favorite);
    bool failed = ui->action == 2 && ui->transport_failed_until > now;
    const char *label = failed ? word(ui, "NO PASSAGE", "НЕТ ПРОХОДА")
        : ui->action == 2 ? word(ui, "TRANSPORT", "ПЕРЕНОС")
        : protected ? word(ui, "UNFAVORITE FIRST", "СНИМИТЕ ИЗБР.")
        : ui->action == 0 ? word(ui, "DELETE", "УДАЛИТЬ")
        : fish->favorite ? word(ui, "UNFAVORITE", "УБРАТЬ ИЗ ИЗБР.")
                         : word(ui, "FAVORITE", "В ИЗБРАННОЕ");
    centered(s, s.width / 2, action_y, label, 1, protected || failed ? GOLD : MUTED);
}

static uint16_t blend565(uint16_t from, uint16_t to, double phase)
{
    unsigned t = (unsigned)lround(phase * 32), inv = 32 - t;
    unsigned r = ((from >> 11) * inv + (to >> 11) * t) / 32;
    unsigned g = (((from >> 5) & 63) * inv + ((to >> 5) & 63) * t) / 32;
    unsigned b = ((from & 31) * inv + (to & 31) * t) / 32;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void home(MenuSurface s, const FishUI *ui, int height, int top, int scale, double now)
{
    const char *labels[] = {word(ui, "COLLECTION", "КОЛЛЕКЦИЯ"), word(ui, "SETTINGS", "НАСТРОЙКИ"),
                            word(ui, "DEVICE", "УСТРОЙСТВО"), word(ui, "DECOR", "ДЕКОР")};
    const int centers[] = {s.width / 8, 3 * s.width / 8, 5 * s.width / 8, 7 * s.width / 8};
    int card_w = s.width / 4 - 5, size = 16 * scale;
    int card_h = min_int(card_w, size + 12);
    int y = top + (height - top - card_h - 9 * scale) / 2;
    static const uint16_t cards[] = {0xda88, 0x90d5, 0x3cba, 0x134e};
    double t = ui->direction ? progress(now - ui->scrolled_at, 0.19) : 1;
    for (int i = 0; i < 4; ++i) {
        double active = i == ui->tab ? t : ui->direction && i == ui->previous ? 1 - t : 0;
        int left = centers[i] - card_w / 2;
        rect(s, left, y, card_w, card_h, blend565(cards[i], WHITE, active * 0.24));
        frame(s, left, y, card_w, card_h, blend565(cards[i], WHITE, 0.25 + active * 0.38));
        if (i == 3) decor_draw(1, s.width, s.top, s.bottom - s.top, centers[i] - 8,
                               y + card_h / 2 + 7, 16, 16, now, s.pixels);
        else icon(s, i, centers[i] - size / 2, y + (card_h - size) / 2, scale, WHITE);
    }
    centered(s, s.width / 2, y + card_h + 3, labels[ui->tab], scale, WHITE);
    rect(s, selected_x(ui, ui->tab, centers, now) - 5, y - 3, 10, 1, ACCENT);
}

static void settings(MenuSurface s, const FishUI *ui, int height, int top, int scale, double now)
{
    const char *language[] = {"ENGLISH", "РУССКИЙ"};
    int center = s.width / 2, row = (height + top) / 2;
    centered(s, center, row - 16 * scale, word(ui, "LANGUAGE", "ЯЗЫК"), scale, WHITE);
    int label_scale = s.width >= 200 ? scale : 1;
    int centers[] = {s.width / 4, s.width - s.width / 4};
    for (int i = 0; i < 2; ++i)
        centered(s, centers[i], row, language[i], label_scale, i == ui->language_choice ? WHITE : MUTED);
    int marker = selected_x(ui, ui->language_choice, centers, now);
    int width = min_int(s.width / 2 - 4, 50 * label_scale);
    frame(s, marker - width / 2, row - 4, width, 7 * label_scale + 8, ACCENT);
}

static void device(MenuSurface s, const FishUI *ui, int height, const char *version)
{
    int center = s.width / 2, gap = (height - 13) / 5;
    char info[40];
    snprintf(info, sizeof(info), "FW %s", version);
    centered(s, center, 13, info, 1, WHITE);

    if (ui->virtual_device && ui->flash_used >= 0 && ui->flash_free >= 0) {
        snprintf(info, sizeof(info), "FLASH %d/%d B", ui->flash_used, ui->flash_free);
    } else if (ui->flash_used >= 0 && ui->flash_free >= 0) {
        int used = ui->flash_used * 10 / 1024, free = ui->flash_free * 10 / 1024;
        snprintf(info, sizeof(info), "FLASH %d.%d/%d.%dK", used / 10, used % 10, free / 10, free % 10);
    } else snprintf(info, sizeof(info), "FLASH -/-");
    centered(s, center, 13 + gap, info, 1, MUTED);
    if (*ui->uuid) {
        centered(s, center, 13 + 3 * gap, ui->uuid + 18, 1, MUTED);
        snprintf(info, sizeof(info), "%.18s", ui->uuid);
        centered(s, center, 13 + 2 * gap, info, 1, MUTED);
    } else centered(s, center, 13 + 2 * gap, "UUID -", 1, MUTED);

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
    int action_w = min_int(s.width, text_width(action, 1) + 10);
    int y = height - 11;
    if (ui->update != FISH_UPDATE_UNAVAILABLE)
        frame(s, center - action_w / 2, y - 1, action_w, 11, ACCENT);
    centered(s, center, y + 1, action, 1, ui->update == FISH_UPDATE_UNAVAILABLE ? MUTED : WHITE);
}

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
            uint16_t color = remove || !available ? RED : GOLD;
            frame(s, x - 1, bottom - h - 1, w + 2, h + 4, color);
            header(s, hint, 12, 1);
        } else if (!solo) status_badge(s, battery_percent, ui->online);
        return;
    }
    memset(pixels, 0, (size_t)width * rows * sizeof(*pixels));
    const int scale = 1;
    const int top = 12;
    const char *title = "";
    switch (ui->screen) {
        case FISH_AQUARIUM:
        case FISH_PLACE: break;
        case FISH_DECOR: {
            title = word(ui, "DECOR", "ДЕКОР");
            int cw = width / 3, ch = (height - top) / 3;
            int size = min_int(cw - 12, 24), icon_h = min_int(ch - 4, 28);
            for (int i = 0; i < DECOR_KINDS; ++i) {
                int x = (width - cw * 3) / 2 + i % 3 * cw, y = top + i / 3 * ch;
                int icon_w = i == DECOR_TALL_KELP ? min_int(size, 10) : size;
                int h = i == DECOR_TALL_KELP ? icon_h : min_int(size, icon_h);
                int left = tank->owned[i] - decor_placed(tank, i);
                char amount[] = {(char)('0' + left), 0};
                frame(s, x, y, cw - 1, ch - 1, i == ui->decor ? GOLD : BORDER);
                decor_draw(i, width, first_row, rows, x + (cw - icon_w - 7) / 2,
                           y + (ch + h) / 2 - 1, icon_w, h, now, pixels);
                text_at(s, x + cw - 8, y + ch - 10, amount, 1, left ? WHITE : MUTED);
            }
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
            title = word(ui, "SETTINGS", "НАСТРОЙКИ");
            settings(s, ui, height, top, scale, now);
            break;
        case FISH_DEVICE:
            title = word(ui, "DEVICE", "УСТРОЙСТВО");
            device(s, ui, height, version);
            break;
    }
    rect(s, 0, 0, width, top, 0);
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
