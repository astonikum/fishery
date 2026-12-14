#include "fish.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const char *const names[] = {
#include "names.inc"
};

static const uint16_t palette[] = {
    0x7dff, 0xfcb0, 0xe59a, 0xb47f, 0xfdcb, 0xf39a,
    0x64ff, 0x7dff, 0xff32, 0xfbad, 0xcf3f, 0xffdd
};

static const FishPanel panels[] = {
    {240, 240, 0, 0, false, false, false},
    {135, 240, 52, 40, false, false, false},
    {172, 320, 34, 0, false, false, false},
};

int fish_panel_count(void) { return sizeof(panels) / sizeof(panels[0]); }
FishPanel fish_panel(int index) { return panels[index]; }

static unsigned name_index(const uint8_t *g) { return g[6] * 256u + g[7]; }
const char *fish_name(const Fish *fish) { return names[name_index(fish->genome)]; }

static uint32_t mix(uint32_t x)
{
    x ^= x >> 16;
    x *= UINT32_C(0x7feb352d);
    x ^= x >> 15;
    x *= UINT32_C(0x846ca68b);
    return x ^ (x >> 16);
}

typedef struct { int8_t x, y; } DesignPoint;
typedef struct { uint8_t count; DesignPoint points[12]; } Path;
typedef enum { TAIL_NONE, TAIL_SQUARE, TAIL_FORK, TAIL_PADDLE, TAIL_FAN, TAIL_SICKLE, TAIL_VEIL } Tail;
typedef enum { MARK_SPECKLE, MARK_STRIPE, MARK_BAND, MARK_PHOTOPHORE, MARK_SCALE, MARK_LINE, MARK_PATCH, MARK_RIB, MARK_RING, MARK_DIAMOND, MARK_WAVE, MARK_CHECK } Mark;
typedef enum { DETAIL_NONE, DETAIL_COD, DETAIL_EYE_SPOT, DETAIL_LURE, DETAIL_SPINES, DETAIL_FINLETS,
               DETAIL_WHISKER, DETAIL_PUFFER, DETAIL_CURL } Detail;
typedef struct { uint16_t outline, shade, mark; } Ink;
typedef struct {
    const char *name;
    Path body, fins[2];
    Tail tail;
    Mark pattern;
    Detail detail;
    uint8_t colorways[FISH_STANDARD_COLORWAYS];
    uint8_t length, height;
    uint8_t stroke_rate, flex;
} FishDesign;

#include "designs.inc"
_Static_assert(sizeof(designs)/sizeof(*designs) == FISH_SPECIES, "Update the field guide");

static const char *const classic_names[] = {"Classic", "Diamond", "Arrow"};

int fish_design_count(int version)
{
    if (version == 1) return sizeof(classic_names) / sizeof(classic_names[0]);
    if (version == 2) return sizeof(designs) / sizeof(designs[0]);
    return 0;
}

const char *fish_design_name(int version, int design)
{
    if (design < 0 || design >= fish_design_count(version)) return "";
    return version == 1 ? classic_names[design] : designs[design].name;
}

// Special finishes use five discrete inks. Only the palette index moves.
enum { EDGE, BASE, LIGHT, GLINT, SHADOW, TONES };
typedef enum { METAL, GEM, HUE_CYCLE, HUE_GRADIENT } FinishMode;
typedef struct { const char *name; uint16_t stops[TONES]; FinishMode mode; } Finish;

static const Finish finishes[] = {
    {"Gold",     {0x7203, 0xfe05, 0xff4a, 0xfffa, 0xcae2}, METAL},
    {"Platinum", {0x39ca, 0xb61a, 0xe73d, 0xffff, 0x7392}, METAL},
    {"Ruby",     {0x5008, 0xf12a, 0xfb93, 0xff59, 0xa82b}, GEM},
    {"Sapphire", {0x1810, 0x22ff, 0x367f, 0xdfff, 0x295a}, GEM},
    {"Amethyst", {0x380d, 0xb25e, 0xed1f, 0xff7f, 0x7036}, GEM},
    {"RGB Hue Cycle", {0xfcac, 0, 0x7fe3, 0, 0x5dff}, HUE_CYCLE},
    {"RGB Gradient", {0xf90c, 0, 0x2fed, 0, 0x8bff}, HUE_GRADIENT},
};

static const uint16_t spectrum[8][TONES] = {
    {0x5806, 0xf9a8, 0xfc50, 0xff7a, 0xb086},
    {0x6922, 0xfc22, 0xfe87, 0xffb5, 0xc242},
    {0x59e0, 0xff06, 0xffd0, 0xfffc, 0xc442},
    {0x0a27, 0x5f46, 0xbfcf, 0xeffa, 0x1548},
    {0x01cc, 0x07ba, 0x87ff, 0xdfff, 0x0435},
    {0x1010, 0x239f, 0x663f, 0xdfff, 0x1938},
    {0x300f, 0xa23f, 0xd4ff, 0xf75f, 0x6017},
    {0x580b, 0xf953, 0xfcbb, 0xff7f, 0xa810},
};

const char *fish_colorway_name(int colorway)
{
    if (colorway < FISH_STANDARD_COLORWAYS || colorway >= FISH_COLORWAY_COUNT) return "";
    return finishes[colorway - FISH_STANDARD_COLORWAYS].name;
}

static Ink standard_ink(const FishDesign *design, int colorway)
{
    return inks[design->colorways[colorway]];
}

uint16_t fish_colorway_color(int design, int colorway, int channel)
{
    if (design < 0 || design >= fish_design_count(2) || colorway < 0 || colorway >= FISH_COLORWAY_COUNT)
        return 0;
    if (colorway >= FISH_STANDARD_COLORWAYS)
        return finishes[colorway - FISH_STANDARD_COLORWAYS].stops[channel == 0 ? 0 : channel == 1 ? 2 : 4];
    Ink ink = standard_ink(&designs[design], colorway);
    if (channel == 0) return ink.outline;
    if (channel == 1) return ink.shade;
    return ink.mark;
}

void fish_generate_design(Fish *fish, uint32_t seed, unsigned design)
{
    if (design >= sizeof(designs) / sizeof(*designs)) design = 0;
    uint32_t traits = mix(seed);
    unsigned name = mix(traits + 1u) % 1000;
    const FishDesign *style = &designs[design];
    *fish = (Fish){{2, design, style->length - 4 + (traits >> 5) % (style->length > 60 ? 7 : 9),
        style->height - 2 + (traits >> 9) % 5,
        (traits >> 14) % FISH_STANDARD_COLORWAYS, (traits >> 20) % FISH_VARIANT_COUNT,
        name >> 8, name & 255,
        seed >> 24, (seed >> 16) & 255, (seed >> 8) & 255, seed & 255}, 0};
}

void fish_generate(Fish *fish, uint32_t seed)
{
    fish_generate_design(fish, seed, mix(seed) % (unsigned)fish_design_count(2));
}

// Account portraits keep the original mapping when the catalog expands.
void fish_avatar(Fish *fish, uint32_t seed)
{
    fish_generate_design(fish, seed, mix(seed) % 16);
    fish->genome[5] &= 31;
}

void fish_demo(Tank *tank)
{
    const uint8_t sample[] = {0, 1, 2, 4, 5, 6};
    const uint32_t seeds[] = {203, 409, 874, 1398, 2439, 31421};
    *tank = (Tank){0};
    memset(tank->owned, 3, DECOR_CRYSTAL);
    for (unsigned i = 0; i < sizeof(sample); ++i)
        fish_generate_design(&tank->items[tank->count++], seeds[i], sample[i]);
}

static int nibble(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    return -1;
}

// Truncated hashes of the original kind IDs. Keep these keys stable if the catalog changes.
enum { DECOR_LEGACY_KINDS = 8 };
static const uint8_t decor_keys[DECOR_KINDS + 1] = {
    0x00, 0x0f, 0x1f, 0x38, 0x71, 0xf4, 0xcd, 0x3a, 0x4a, 0xbf, 0xc3, 0x9d, 0x58
};

bool fish_valid(const Fish *fish)
{
    const uint8_t *g = fish->genome;
    if (g[1] >= fish_design_count(g[0]) || g[2] < 18 || g[2] > 64 ||
            g[3] < 6 || g[3] > 28 || name_index(g) >= 1000) return false;
    if (g[0] == 1 && (g[4] >= 12 || g[5] >= 12)) return false;
    if (g[0] == 2 && (g[4] >= FISH_COLORWAY_COUNT || (g[5] & 127) >= FISH_VARIANT_COUNT)) return false;
    return fish->favorite <= 1;
}

bool fish_decode(const char *text, Tank *tank)
{
    enum { record = 2 * FISH_GENOME + 1 };
    if (strncmp(text, "FISH1", 5) != 0) return false;
    size_t size = strcspn(text + 5, ":");
    if (size % record || size > record * FISH_MAX) return false;

    Tank next = {0};
    const char *read = text + 5;
    while (next.count < (int)(size / record)) {
        Fish *fish = &next.items[next.count];
        uint8_t *g = fish->genome;
        for (int i = 0; i < FISH_GENOME; ++i) {
            int high = nibble(*read++), low = nibble(*read++);
            if (high < 0 || low < 0) return false;
            g[i] = high * 16 + low;
        }
        if (*read != '0' && *read != '1') return false;
        fish->favorite = *read++ - '0';
        if (!fish_valid(fish)) return false;
        for (int i = 0; i < next.count; ++i)
            if (memcmp(next.items[i].genome, g, FISH_GENOME) == 0) return false;
        ++next.count;
    }
    // A snapshot without a suffix historically granted three of the first nine items.
    memset(next.owned, 3, DECOR_CRYSTAL);
    if (*read) {
        int kinds = !strncmp(read, ":d1", 3) ? DECOR_LEGACY_KINDS :
                    !strncmp(read, ":d2", 3) ? DECOR_CRYSTAL :
                    !strncmp(read, ":d3", 3) ? DECOR_KINDS : 0;
        bool wide = kinds == DECOR_KINDS;
        if (!kinds || strlen(read + 3) != (size_t)(kinds * (wide ? 2 : 1) + 2 * DECOR_SLOTS)) return false;
        read += 3;
        for (int i = 0; i < kinds; ++i) {
            int total = nibble(*read++);
            if (total < 0 || total > 9) return false;
            if (wide) {
                int units = nibble(*read++);
                if (units < 0 || units > 9) return false;
                total = total * 10 + units;
            }
            next.owned[i] = total;
        }
        for (int i = 0; i < DECOR_SLOTS; ++i) {
            int high = nibble(*read++), low = nibble(*read++);
            if (high < 0 || low < 0) return false;
            uint8_t key = (high << 4) | low;
            const uint8_t *id = memchr(decor_keys, key, (size_t)kinds + 1);
            if (!id) return false;
            next.slots[i] = id - decor_keys;
        }
        for (int i = 0; i < DECOR_KINDS; ++i)
            if (decor_placed(&next, i) > next.owned[i]) return false;
    }
    *tank = next;
    return true;
}

void fish_encode_record(const Fish *fish, char out[2 * FISH_GENOME + 1])
{
    static const char hex[] = "0123456789abcdef";
    for (int j = 0; j < FISH_GENOME; ++j) {
        *out++ = hex[fish->genome[j] >> 4];
        *out++ = hex[fish->genome[j] & 15];
    }
    *out = fish->favorite ? '1' : '0';
}

void fish_encode(const Tank *tank, char out[FISH_SNAPSHOT_CAP])
{
    static const char hex[] = "0123456789abcdef";
    memcpy(out, "FISH1", 5);
    out += 5;
    for (int i = 0; i < tank->count; ++i) {
        fish_encode_record(&tank->items[i],out);
        out += 2 * FISH_GENOME + 1;
    }
    bool custom = false, tall_kelp = tank->owned[DECOR_TALL_KELP] != 3;
    bool wide = false;
    for (int i = 0; i < DECOR_KINDS; ++i) {
        wide |= tank->owned[i] > 9 || (i >= DECOR_CRYSTAL && tank->owned[i]);
        custom |= tank->owned[i] != (i < DECOR_CRYSTAL ? 3 : 0);
    }
    for (int i = 0; i < DECOR_SLOTS; ++i) {
        custom |= tank->slots[i] != 0;
        tall_kelp |= tank->slots[i] == DECOR_TALL_KELP + 1;
    }
    if (custom) {
        int kinds = wide ? DECOR_KINDS : tall_kelp ? DECOR_CRYSTAL : DECOR_LEGACY_KINDS;
        memcpy(out, wide ? ":d3" : tall_kelp ? ":d2" : ":d1", 3);
        out += 3;
        for (int i = 0; i < kinds; ++i) {
            if (wide) *out++ = '0' + tank->owned[i] / 10;
            *out++ = '0' + tank->owned[i] % 10;
        }
        for (int i = 0; i < DECOR_SLOTS; ++i) {
            uint8_t key = decor_keys[tank->slots[i]];
            *out++ = hex[key >> 4];
            *out++ = hex[key & 15];
        }
    }
    *out = 0;
}

typedef struct { int x, y; } Point;
typedef struct {
    Point origin;
    int direction, length, phase;
    const Finish *finish;
} FinishPaint;
typedef struct { int width, first, last; uint16_t *pixels; const FinishPaint *paint; int height; } Surface;

// The sprite's own axes keep the bands attached through turns and DMA splits.
// Eyes, teeth and sparks are literal colors, outside the tone index range.
static uint16_t ink_at(Surface s, int x, int y, uint16_t tone)
{
    const FinishPaint *p = s.paint;
    if (!p || tone >= TONES) return tone;
    const uint16_t *palette = p->finish->stops;
    if (p->finish->mode == HUE_CYCLE) {
        palette = spectrum[p->phase / 8];
    } else if (p->finish->mode == HUE_GRADIENT) {
        int dx = (x - p->origin.x) * p->direction;
        int diagonal = dx + (y - p->origin.y) / 2;
        unsigned band = (unsigned)(diagonal * 64 / p->length + 32 + p->phase) & 63;
        palette = spectrum[band / 8];
    }
    return palette[tone];
}

static void line(Surface s, Point a, Point b, uint16_t color)
{
    if ((a.y < s.first && b.y < s.first) || (a.y >= s.last && b.y >= s.last)) return;
    int dx = abs(b.x - a.x), dy = -abs(b.y - a.y);
    int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1, error = dx + dy;
    for (;;) {
        if (a.x >= 0 && a.x < s.width && a.y >= s.first && a.y < s.last)
            s.pixels[(a.y - s.first) * s.width + a.x] = ink_at(s, a.x, a.y, color);
        if (a.x == b.x && a.y == b.y) return;
        int twice = 2 * error;
        if (twice >= dy) { error += dy; a.x += sx; }
        if (twice <= dx) { error += dx; a.y += sy; }
    }
}

static void polygon(Surface s, const Point *points, int count, uint16_t color)
{
    for (int i = 0; i < count; ++i)
        line(s, points[i], points[(i + 1) % count], color);
}

static Point at(Point o, int dx, int dy, int direction)
{
    return (Point){o.x + dx * direction, o.y + dy};
}

typedef struct {
    int pitch, middle, bend;
    int tail, fins[2], flick;
} SwimPose;

enum { SWIM_LIFT = 5, FIN_LIMIT = 24 };
static const double cycle = 6.283185307179586;
static const double swim_rate = 0.60;
static const float swim_amplitude = 0.66f;

typedef struct {
    Surface surface;
    Point origin;
    int direction, length, height;
    SwimPose pose;
} FishCanvas;

static int clamp(int value, int lower, int upper)
{
    if (value < lower) return lower;
    if (value > upper) return upper;
    return value;
}

static int body_lift(FishCanvas c, int design_x)
{
    int rear = clamp(-design_x, 0, 36);
    int middle = rear < 18 ? rear : 36 - rear;
    int lift = c.pose.pitch * design_x / 32
             + c.pose.middle * middle / 18 + c.pose.bend * rear / 36;
    return clamp(lift, -SWIM_LIFT, SWIM_LIFT);
}

static Point classic_point(FishCanvas c, int x, int y)
{
    return at(c.origin, x, y + body_lift(c, x * 64 / c.length), c.direction);
}

static Point project(FishCanvas c, int x, int y)
{
    return at(c.origin, x * c.length / 64, y * c.height / 32 + body_lift(c, x), c.direction);
}

static bool marking(Mark pattern, int x, int y, int variant)
{
    const int shift = (variant * 5) % 17;
    switch (pattern) {
        case MARK_SPECKLE:
            return ((x + 39 + shift) % (7 + (variant & 1)) < 2) &&
                   ((y + 28 + x / 3 + variant) % 6 < (variant % 3 == 0 ? 2 : 1));
        case MARK_STRIPE: return (x + 45 + y / 2 + shift) % (7 + variant % 3) < 2;
        case MARK_BAND: return (x + 53 + y / 3 + shift) % (17 + variant % 3) < 4;
        case MARK_PHOTOPHORE: return y > 2 && y < 8 && (x + 41 + variant) % (5 + variant % 3) < 2;
        case MARK_SCALE: return ((x + 42 + shift + (y + 20) / 3 * 2) % 8 < 2) && ((y + 24) % 6 < 3);
        case MARK_LINE: return abs(y - (variant % 5 - 2) - x / 12) < 2 && x > -26 && x < 15;
        case MARK_PATCH:
            return (x + 47 + shift + y * y / 25) % (16 + variant % 3) < 5 && (y + 22 + variant) % 14 < 9;
        case MARK_RING: {
            int u = (x + 48 + shift) % 12 - 6, v = (y + 36) % 12 - 6;
            return u*u + v*v >= 7 && u*u + v*v <= 18;
        }
        case MARK_DIAMOND: return abs((x + 60 + shift) % 12 - 6) + abs((y + 30) % 10 - 5) <= 4;
        case MARK_WAVE: return (y + 40 + abs((x + 64 + shift) % 10 - 5)) % 8 < 2;
        case MARK_CHECK: return ((x + 48 + shift) / 5 + (y + 24) / 4) % 2 == 0;
        case MARK_RIB: return x < 11 && y >= -6 && (y + 24 + x / 3 + variant) % 6 < 2;
    }
    return false;
}

static void project_path(FishCanvas c, const Path *path, Point *points)
{
    for (unsigned i = 0; i < path->count; ++i) {
        DesignPoint p = path->points[i];
        points[i] = project(c, p.x, p.y);
    }
}

// Rasterize in the fish's local coordinates so highlights and markings follow
// the swimming pose. A scanline requires at most twelve edge intersections.
static void paint_shape(FishCanvas c, const Point *points, unsigned vertices, Ink ink,
                        int variant, Mark pattern, bool fin)
{
    if (!vertices) return;
    int top = c.surface.last, bottom = c.surface.first - 1;
    int x0 = c.surface.width, x1 = -1;
    for (unsigned i = 0; i < vertices; ++i) {
        if (points[i].y < top) top = points[i].y;
        if (points[i].y > bottom) bottom = points[i].y;
        if (points[i].x < x0) x0 = points[i].x;
        if (points[i].x > x1) x1 = points[i].x;
    }
    if (bottom < c.surface.first || top >= c.surface.last || x0 >= c.surface.width || x1 < 0) return;
    if (top < c.surface.first) top = c.surface.first;
    if (bottom >= c.surface.last) bottom = c.surface.last - 1;
    if (x0 < 0) x0 = 0;
    if (x1 >= c.surface.width) x1 = c.surface.width - 1;

    // Project once per column. A turn shortens the silhouette but doesn't
    // change the horizontal mapping between rows of the same polygon.
    enum { COLUMNS = 128 };
    struct { int16_t sx, lift; } columns[COLUMNS];
    bool reuse = x1-x0 < COLUMNS && bottom-top >= 3;
    if (reuse) {
        for (int x = x0; x <= x1; ++x) {
            int sx = (x-c.origin.x) * c.direction * 64 / c.length;
            columns[x-x0].sx = sx;
            columns[x-x0].lift = body_lift(c,sx);
        }
    }
    for (int y = top; y <= bottom; ++y) {
        int crossings[12], count = 0;
        for (unsigned i = 0; i < vertices; ++i) {
            Point a = points[i], b = points[i + 1 == vertices ? 0 : i + 1];
            if ((a.y > y) == (b.y > y)) continue;
            int x = a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y);
            int j = count++;
            while (j > 0 && crossings[j - 1] > x) {
                crossings[j] = crossings[j - 1];
                --j;
            }
            crossings[j] = x;
        }
        for (int i = 0; i + 1 < count; i += 2) {
            int left = crossings[i] < 0 ? 0 : crossings[i];
            int right = crossings[i + 1] >= c.surface.width ? c.surface.width - 1 : crossings[i + 1];
            uint16_t *row = c.surface.pixels + (y - c.surface.first) * c.surface.width;
            for (int x = left; x <= right; ++x) {
                int sx = reuse ? columns[x-x0].sx : (x - c.origin.x) * c.direction * 64 / c.length;
                int lift = reuse ? columns[x-x0].lift : body_lift(c,sx);
                int sy = (y - c.origin.y - lift) * 32 / c.height;
                uint16_t color;
                if (fin) {
                    color = (sx + sy / 2 + 96) % 7 < 2 ? ink.shade : ink.mark;
                } else {
                    bool mark = sx < 13 && marking(pattern, sx, sy, variant);
                    color = sy < -5 && pattern != MARK_RIB ? ink.mark : sy > 5 ? 0xffff : ink.outline;
                    if (mark) color = sy < -5 ? ink.outline : sy > 5 ? ink.mark : ink.shade;
                    if (mark && (pattern == MARK_BAND || pattern == MARK_PHOTOPHORE ||
                                 pattern == MARK_LINE || pattern == MARK_SPECKLE)) color = ink.mark;
                    if (!mark && sy >= -4 && sy <= -3 && sx >= -14 && sx < 8 &&
                        ((sx + 16) % 11 < 6)) color = 0xffff;
                }
                const FinishPaint *paint = c.surface.paint;
                if (paint && !fin) {
                    if (color == 0xffff) color = sy > 5 ? LIGHT : GLINT;
                    if (color == BASE) {
                        // Wide, stepped reflections on metal, angular facets on gems.
                        int diagonal = sx + (sy / 3) * 2;
                        if (paint->finish->mode == GEM) {
                            int facet = (diagonal + 96) % 16;
                            if (facet < 3) color = LIGHT;
                            else if (facet > 10 + sy / 2) color = SHADOW;
                        } else if (sy >= 3) color = SHADOW;
                        if (paint->finish->mode == METAL || paint->finish->mode == GEM) {
                            int sweep = (diagonal + 128 - paint->phase * 2) & 63;
                            if (sweep < 3) color = GLINT;
                            else if (sweep < 6 || sweep == 9) color = LIGHT;
                        }
                    }
                }
                row[x] = ink_at(c.surface, x, y, color);
            }
        }
    }
    polygon(c.surface, points, vertices, fin ? ink.outline : ink.shade);
}

static void paint_fin(FishCanvas c, const Path *path, Ink ink)
{
    Point points[12];
    project_path(c, path, points);
    paint_shape(c, points, path->count, ink, 0, MARK_LINE, true);
}

static void draw_eye(FishCanvas c, Point eye)
{
    int radius = c.height > 48 ? 3 : c.height >= 20 ? 2 : 1;
    for (int y = -radius; y <= radius; ++y) {
        int span = abs(y) == radius ? 1 : radius;
        line(c.surface, at(eye, -span, y, 1), at(eye, span, y, 1), 0x0842);
    }
    Point glint = at(eye, -1, -1, c.direction);
    line(c.surface, glint, glint, 0xffff);
    if (radius >= 2) line(c.surface, at(eye, -1, radius, 1), at(eye, 1, radius, 1), 0xffff);
}

static void draw_classic(FishCanvas c, const Fish *fish)
{
    const uint8_t *g = fish->genome;
    int l = c.length, h = c.height;
    int beat = c.pose.tail;
    uint16_t primary = palette[g[4]], accent = palette[g[5]];

    Point nose = classic_point(c, l / 2, 0);
    Point back = classic_point(c, -l / 3, 0);
    Point top = classic_point(c, l / 8, -h / 2);
    Point bottom = classic_point(c, l / 10, h / 2);
    if (g[1] == 1) {
        top = classic_point(c, -l / 8, -h * 3 / 4);
        bottom = classic_point(c, -l / 10, h * 3 / 4);
    }
    if (g[1] == 2) {
        top = classic_point(c, l / 4, -h / 3);
        bottom = classic_point(c, l / 5, h / 3);
    }
    int tip = -l / 2 - 4 + abs(beat) / 2;
    Point body[] = {nose, top, classic_point(c, -l / 5, -h / 3), back,
                    classic_point(c, -l / 6, h / 3), bottom};
    Point tail[] = {back, classic_point(c, tip, -h / 2 + beat / 2),
                    classic_point(c, -l / 2 + 1, beat / 2),
                    classic_point(c, tip, h / 2 + beat / 2)};
    Point fin[] = {top, classic_point(c, -l / 8 + c.pose.fins[0] / 2,
                                      -h / 2 - 3 - c.pose.fins[0] / 2),
                   classic_point(c, -l / 5, -h / 3)};
    Ink ink = {primary, 0x2108, accent};
    paint_shape(c, tail, 4, ink, 0, MARK_LINE, true);
    paint_shape(c, fin, 3, ink, 0, MARK_LINE, true);
    paint_shape(c, body, 6, ink, g[1], MARK_BAND, false);
    draw_eye(c, classic_point(c, l / 4, -1));
}

static void detail_line(FishCanvas c, int x, int y, int next_x, int next_y, uint16_t color)
{
    line(c.surface, project(c, x, y), project(c, next_x, next_y), color);
}

static void draw_tail(FishCanvas c, const FishDesign *style, Ink ink, int shape)
{
    static const Path tails[] = {
        {0, {{0,0}}},
        {5, {{1,-3},{-7,-9},{-12,-8},{-12,9},{1,3}}},
        {5, {{1,-2},{-12,-11},{-6,0},{-12,11},{1,2}}},
        {6, {{1,-2},{-8,-10},{-13,-6},{-13,6},{-8,10},{1,2}}},
        {6, {{1,-2},{-9,-14},{-14,-10},{-14,10},{-9,15},{1,2}}},
        {6, {{2,-2},{-7,-8},{-13,-17},{-9,0},{-13,17},{2,2}}},
        {8, {{2,-2},{-7,-13},{-13,-21},{-16,-10},{-16,10},{-13,21},{-7,13},{2,2}}},
    };
    Path tail = tails[style->tail];
    int root = style->body.points[0].x;
    int fold = abs(c.pose.tail) / 2;
    int spread = 12 + (shape >> 1) * 4 + c.pose.fins[1] / 2;
    for (unsigned i = 0; i < tail.count; ++i) {
        int dx = tail.points[i].x, dy = tail.points[i].y;
        // Keep the attachment fixed while the lobes bend and fold.
        int tip = dx < -4;
        tail.points[i].x = root + dx + tip * ((shape & 1) * 3 + fold);
        tail.points[i].y = clamp(dy * spread / 16 + tip * c.pose.tail, -FIN_LIMIT, FIN_LIMIT);
    }
    paint_fin(c, &tail, ink);
    if (style->tail == TAIL_FAN || style->tail == TAIL_VEIL) {
        int reach = style->tail == TAIL_VEIL ? 13 : 9;
        int width = style->tail == TAIL_VEIL ? 12 : 6;
        for (int ray = -1; ray <= 1; ++ray) {
            detail_line(c, root, 0, root - reach + (shape & 1) * 2 + fold,
                        ray * (width + shape / 2) * spread / 12 + c.pose.tail, ink.outline);
        }
    }
}

static void draw_detail(FishCanvas c, const FishDesign *style, Ink ink, int variant)
{
    switch (style->detail) {
        case DETAIL_NONE: break;
        case DETAIL_COD:
            for (int x = -17; x <= 7; x += 10) {
                int rake = (x < -7 ? c.pose.fins[0] : c.pose.fins[1]) / 2;
                Path fin = {4, {{x,-7},{x+3+rake,-13-(variant&1)-rake},{x+6+rake,-14-rake},{x+9,-8}}};
                paint_fin(c, &fin, ink);
            }
            detail_line(c, 24, 4, 23 + c.pose.flick, 12, ink.mark);
            break;
        case DETAIL_EYE_SPOT:
            detail_line(c, -14, -5, -12, -9, ink.mark);
            detail_line(c, -12, -9, -9, -5, ink.mark);
            detail_line(c, -9, -5, -12, -1, ink.mark);
            detail_line(c, -12, -1, -14, -5, ink.mark);
            break;
        case DETAIL_LURE: {
            int height = clamp(-21 - (variant & 3) + c.pose.flick / 2, -FIN_LIMIT, -18);
            int crook = 12 + c.pose.flick / 2;
            int tip = 24 + (variant & 1) * 3 + c.pose.flick;
            detail_line(c, 6, -12, crook, height, ink.outline);
            detail_line(c, crook, height, tip - 3, height + 1, ink.outline);
            detail_line(c, tip - 3, height + 1, tip, height + 6 + c.pose.fins[0] / 2, ink.outline);
            Point light = project(c, tip, height + 6 + c.pose.fins[0] / 2);
            line(c.surface, (Point){light.x - 1, light.y}, (Point){light.x + 1, light.y}, ink.mark);
            line(c.surface, (Point){light.x, light.y - 1}, (Point){light.x, light.y + 1}, ink.mark);
            for (int x = 19; x <= 27; x += 4)
                detail_line(c, x, 1 + (25 - x) / 4, x - 1, 4, 0xffff);
            break;
        }
        case DETAIL_SPINES:
            for (int x = -18; x < 10; x += 4) {
                int dorsal = clamp(-16 - (x + 20 + variant) % 8 + c.pose.fins[0] / 2, -FIN_LIMIT, FIN_LIMIT);
                detail_line(c, x + 3, -7, x - 2 + c.pose.fins[0] / 2, dorsal, ink.mark);
                detail_line(c, 3, 0, x + c.pose.fins[1], 12 + (x + 20 + variant) % 7 + c.pose.fins[1] / 2, ink.mark);
            }
            break;
        case DETAIL_FINLETS:
            for (int x = -21; x < -5; x += 4)
                detail_line(c, x, -5, x + 2 + c.pose.fins[0] / 2,
                            -10 - (x + 24 + variant) % 3 - c.pose.fins[0] / 2, ink.mark);
            break;
        case DETAIL_WHISKER:
            detail_line(c, 25, 2, 29 + c.pose.flick, 8, ink.mark);
            detail_line(c, 23, 4, 23 + c.pose.flick, 11, ink.mark);
            break;
        case DETAIL_PUFFER:
            for (int x = -12; x < 16; x += 5) {
                detail_line(c, x, -11, x - 2, -16 - (x + 15 + variant) % 4, ink.outline);
                detail_line(c, x, 11, x - 1, 17 + (x + 15 + variant) % 4, ink.outline);
            }
            break;
        case DETAIL_CURL: {
            DesignPoint curl[] = {{-3,10},{-7,16},{-3,22},{4,23},{10,19},{8,14},{3,14},{1,18},{4,20}};
            for (int i = 1; i < 9; ++i) {
                curl[i].x += c.pose.tail * i / 8;
                curl[i].y = clamp(curl[i].y + c.pose.flick * i / 8, -FIN_LIMIT, FIN_LIMIT);
                detail_line(c, curl[i-1].x, curl[i-1].y, curl[i].x, curl[i].y, ink.outline);
            }
            break;
        }
    }
}

// A soft, five-armed sea star. Each row is sampled in sprite coordinates so
// the stepped outline, raised plates and finish stay attached through turns.
static void sea_star(FishCanvas c, Ink ink, int variant, double seconds)
{
    static const char art[][26] = {
        ".............##..........",
        "............#os#.........",
        "...........#o+s#.........",
        "...........#+ss#.........",
        "..........#o+ss#.........",
        "..........#+oss#.........",
        ".........#o++ss#.........",
        ".####...#++o++ss#...####.",
        "#o+++###o++++o+++###++os#",
        "#soo+++o+++ss+++o+++o+s#.",
        ".#s++oo++so++s+++oo+ss#..",
        "..##s+++s+o+o+s+++ss##...",
        "....##s+s++o++s+ss##.....",
        "......#++so+os+++s#......",
        "......#+o+sss++o+s#......",
        ".....#o++++s++++ss#......",
        ".....#++oss#s+o++ss#.....",
        "....#+o+ss#.#s++o+s#.....",
        "....#++ss#...#ss++s#.....",
        "...#o+ss#......#so+s#....",
        "...#ss##........#sss#....",
        "....##...........###.....",
    };
    int w = c.length, h = clamp(c.height * 5 / 4, 4, c.height + c.height/2);
    int top = c.origin.y - h/2, left = c.origin.x - w/2;
    float phase = (float)seconds * 2 + variant;
    int sway = (int)(sinf(phase) * 32), flex = (int)(cosf(phase * 1.4f) * 28);
    for (int x = left < 0 ? 0 : left; x < left+w && x < c.surface.width; ++x) {
        int u = (2 * (x-left) + 1) * 25 / (2*w);
        if (c.direction < 0) u = 24-u;
        int lift = ((u-12)*sway + abs(u-12)*flex) / 144;
        int y0 = top + lift;
        for (int y = y0 < c.surface.first ? c.surface.first : y0; y < y0+h && y < c.surface.last; ++y) {
            int v = (2 * (y-y0) + 1) * 22 / (2*h);
            char pixel = art[v][u];
            if (pixel == '.') continue;
            uint16_t color = ink.outline;
            if (pixel == '#') color = ink.shade;
            if (pixel == 's') color = c.surface.paint ? SHADOW :
                ((ink.outline & 0xf7de) >> 1) + ((ink.shade & 0xf7de) >> 1);
            if (pixel == 'o') color = c.surface.paint ? GLINT : ink.mark;
            if (pixel == '+' && (u*3 + v*7 + variant) % 19 == 0) color = ink.mark;
            c.surface.pixels[(y-c.surface.first)*c.surface.width+x] = ink_at(c.surface,x,y,color);
        }
    }
}

static void draw_fish(FishCanvas c, const Fish *fish, double seconds)
{
    const uint8_t *g = fish->genome;
    if (g[0] == 1) {
        draw_classic(c, fish);
        return;
    }
    const FishDesign *style = &designs[g[1]];
    FinishPaint paint;
    Ink ink = {BASE, EDGE, LIGHT};
    if (g[4] >= FISH_STANDARD_COLORWAYS) {
        unsigned phase = (unsigned)(seconds * 8) + g[11];
        paint = (FinishPaint){c.origin, c.direction, c.length, (int)(phase & 63),
                              &finishes[g[4] - FISH_STANDARD_COLORWAYS]};
        c.surface.paint = &paint;
    } else {
        ink = standard_ink(style, g[4]);
    }
    int shape = g[5] & 3, pattern = (g[5] & 63) >> 2;
    Mark mark = pattern < 8 ? style->pattern : (Mark)(MARK_RING + (pattern & 3));
    if (g[1] == 21) {
        sea_star(c, ink, g[5], seconds);
        return;
    }
    if (g[1] == 20) {
        for (int i = -2; i <= 2; ++i) {
            int wave = (int)(4 * sin(seconds * 3 + i));
            Point mid = project(c, i * 7 + wave, 9);
            line(c.surface, project(c, i * 7, 0), mid, ink.mark);
            line(c.surface, mid, project(c, i * 7 - wave, 19 - abs(i) * 2), ink.outline);
        }
        c.height -= (int)((1 + sin(seconds * 3)) * c.height / 9);
        Point shape_points[12];
        project_path(c, &style->body, shape_points);
        paint_shape(c, shape_points, style->body.count, ink, pattern, mark, false);
        for (int i = -1; i <= 1; ++i)
            line(c.surface, project(c, i * 8, -8), project(c, i * 8 + 2, -7), ink.mark);
        return;
    }
    draw_tail(c, style, ink, shape);
    for (unsigned i = 0; i < 2; ++i) {
        Path fin = style->fins[i];
        int flap = c.pose.fins[i];
        for (unsigned p = 1; p + 1 < fin.count; ++p) {
            int y = fin.points[p].y;
            int side = y < 0 ? -1 : 1;
            int reach = (int)(fin.count - p);
            fin.points[p].y = clamp(y * (shape & 1 ? 7 : 8) / 8 + side * flap * reach / fin.count,
                                     -FIN_LIMIT, FIN_LIMIT);
            fin.points[p].x += ((shape & 2) ? 2 : 0) + flap * reach / fin.count;
        }
        paint_fin(c, &fin, ink);
    }
    Point body[12];
    project_path(c, &style->body, body);
    paint_shape(c, body, style->body.count, ink, pattern, mark, false);
    if (style->detail != DETAIL_CURL && c.height >= 14) {
        int beat = c.pose.fins[0] / 2;
        Path flipper = {4, {{8,0}, {2,1}, {-3,6+beat}, {5,5+beat}}};
        paint_fin(c, &flipper, ink);
    }
    draw_detail(c, style, ink, pattern);
    int eye_x = style->detail == DETAIL_CURL ? 12 : 17;
    int eye_y = style->detail == DETAIL_CURL ? -16 : -4;
    draw_eye(c, project(c, eye_x, eye_y));
    if (c.surface.paint) {
        double clock = seconds * 0.85 + g[11] * 0.13;
        unsigned tick = (unsigned)clock;
        double pulse = (clock - tick) / 0.24;
        if (pulse < 1) {
            uint32_t random = mix(tick + g[10] * 257u);
            // Start from a body vertex, then sweep the point of light just off its contour.
            DesignPoint p = style->body.points[random % style->body.count];
            Point anchor = project(c, p.x, p.y);
            int dx = (random & 256) ? 1 : -1;
            anchor.x += (int)(pulse * 3) * dx;
            anchor.y -= (int)(pulse * 3);
            int radius = pulse < 0.18 ? 0 : pulse < 0.50 ? 2 : pulse < 0.77 ? 1 : 0;
            uint16_t peak = pulse < 0.55 ? 0xffff : pulse < 0.83 ? 0xbdf7 : 0x7bef;
            Surface sparkle = c.surface;
            sparkle.paint = NULL;
            line(sparkle, anchor, anchor, peak);
            if (radius) {
                uint16_t rays = pulse < 0.55 ? 0xbdf7 : 0x7bef;
                line(sparkle, (Point){anchor.x - radius, anchor.y}, (Point){anchor.x + radius, anchor.y}, rays);
                line(sparkle, (Point){anchor.x, anchor.y - radius}, (Point){anchor.x, anchor.y + radius}, rays);
                line(sparkle, anchor, anchor, peak);
            }
        }
    }
}

static uint32_t fish_route(const Fish *fish)
{
    const uint8_t *g = fish->genome;
    uint32_t seed = ((uint32_t)g[8] << 24) | ((uint32_t)g[9] << 16) |
                    ((uint32_t)g[10] << 8) | g[11];
    return mix(seed + 174u);
}

static SwimPose swim_pose(const Fish *fish, uint32_t route, double seconds, float glide)
{
    const uint8_t *g = fish->genome;
    int stroke = g[0] == 2 ? designs[g[1]].stroke_rate : 9;
    int flex = g[0] == 2 ? designs[g[1]].flex : 3;
    float phase = (float)fmod(seconds * (stroke + (route & 7) * 0.19) + route % 113, cycle);
    float wave = swim_amplitude * sinf(phase);
    float lag = swim_amplitude * sinf(phase - 1.05f);
    return (SwimPose){
        .pitch = (int)roundf(2 * swim_amplitude * glide),
        .middle = (int)roundf((flex + 1) * wave * 0.6f),
        .bend = (int)roundf((flex + 1) * lag),
        .tail = (int)roundf((4 + flex / 2) * wave),
        .fins = {(int)roundf(5 * swim_amplitude * sinf(phase * 2 + 0.6f)),
                 (int)roundf(5 * swim_amplitude * sinf(phase * 2 + 2.4f))},
        .flick = (int)roundf(4 * lag),
    };
}

static void draw_sprite(const Fish *fish, int width, int first_row, int rows, int x, int y,
                        int length, int height, double seconds, uint16_t *pixels)
{
    Surface surface = {width, first_row, first_row + rows, pixels, NULL, 0};
    seconds *= swim_rate;
    SwimPose pose = swim_pose(fish, fish_route(fish), seconds, 0);
    draw_fish((FishCanvas){surface, {x, y}, 1, length, height, pose}, fish, seconds / swim_rate);
}

void fish_draw_sprite(const Fish *fish, int width, int first_row, int rows, int x, int y,
                      int scale, double seconds, uint16_t *pixels)
{
    int length = clamp(fish->genome[2] * scale / 100, 8, 110);
    int height = clamp(fish->genome[3] * scale / 100, 3, 48);
    draw_sprite(fish, width, first_row, rows, x, y, length, height, seconds, pixels);
}

void fish_draw_portrait(const Fish *fish, int width, int first_row, int rows, int y,
                        int box_height, double seconds, uint16_t *pixels)
{
    // One scale for both axes, including the full fin span and animated lift.
    int w = fish->genome[2], h = fish->genome[3];
    if (!w || !h) return;
    int length = width * 56 / 100;
    int height = (box_height - 2 * SWIM_LIFT - 8) * 16 / FIN_LIMIT;
    if (height <= 0) return;
    if (length * h > height * w) length = height * w / h;
    else height = length * h / w;
    draw_sprite(fish, width, first_row, rows, width / 2, y, length, height, seconds, pixels);
}

typedef struct { int x, y, width, height; } SwimArea;

static int swim_margin_x(const Fish *fish) { return fish->genome[2] / 2 + 8; }
static int swim_margin_y(const Fish *fish) { return fish->genome[3] * FIN_LIMIT / 32 + SWIM_LIFT + 2; }

int fish_passage_margin(const Fish *fish) { return swim_margin_y(fish); }
double fish_passage_clearance(const Fish *fish) { return swim_margin_x(fish) / FISH_SWIM_SPEED; }

static void swim_areas(const Tank *tank, SwimArea water, SwimArea areas[FISH_MAX], const FishArrival *routes)
{
    if (routes) {
        for (int i = 0; i < tank->count; ++i) {
            areas[i] = water;
            if (routes[i].width > 0) {
                areas[i].x = routes[i].left;
                areas[i].width = routes[i].width;
            }
        }
        return;
    }
    int total_height = 0, total_width = 0;
    for (int i = 0; i < tank->count; ++i) {
        total_height += 2 * swim_margin_y(&tank->items[i]) + 1;
        total_width += 2 * swim_margin_x(&tank->items[i]) + 2;
    }

    // On a short display, use horizontal territories if the fish fit side by side.
    bool stack = total_height <= water.height;
    bool across = !stack && tank->count > 1 && total_width <= water.width;
    int remaining = water.width - total_width;
    int offset = 0;
    for (int i = 0; i < tank->count; ++i) {
        areas[i] = water;
        if (across) {
            int share = remaining / (tank->count - i);
            remaining -= share;
            areas[i].x = offset;
            areas[i].width = 2 * swim_margin_x(&tank->items[i]) + 2 + share;
            offset += areas[i].width;
        }
    }
}

void fish_assign_routes(const Tank *tank, int width, int height, FishArrival *routes)
{
    int bed = fish_sand_height(height);
    SwimArea water = {0, 0, width, height - bed}, areas[FISH_MAX];
    swim_areas(tank, water, areas, NULL);
    for (int i = 0; i < tank->count; ++i) {
        routes[i].left = areas[i].x;
        routes[i].width = areas[i].width;
    }
}

static int swim_y(SwimArea area, int margin, uint32_t route, double seconds, int *home)
{
    int drift = clamp((area.height - 1 - 2 * margin) / 4, 0, 6);
    int lanes = clamp(area.height - 2 * (margin + drift), 1, area.height);
    int center = area.y + margin + drift + (int)((route >> 16) % lanes);
    if (home) *home = center;
    float glide = (float)fmod(seconds * swim_rate * 1.45 + (route % 997) * 0.035, cycle);
    return center + (int)roundf(drift * sinf(glide));
}

static double swim_travel(uint32_t route, int span, double seconds, int margin, const FishArrival *arrival)
{
    int period = 2 * span;
    double phase = seconds * FISH_SWIM_SPEED + ((route >> 8) % period);
    if (arrival && arrival->side) {
        phase = fmax(0, (seconds - arrival->center) * FISH_SWIM_SPEED - margin);
        if (arrival->side > 0) phase += span;
    }
    double travel = fmod(phase, period);
    return travel < 0 ? travel + period : travel;
}

static double smooth_step(double t)
{
    t = fmax(0, fmin(1, t));
    return t * t * (3 - 2 * t);
}

static int seam_y(int height, int bed, int margin, double row)
{
    return clamp((int)round(row * (height - 1)), margin, height - bed - 1 - margin);
}

static FishCanvas swim_location(Surface s, const Fish *fish, uint32_t route, SwimArea area,
                                double seconds, int *home, const FishArrival *arrival)
{
    const uint8_t *g = fish->genome;
    int y = swim_y(area, swim_margin_y(fish), route, seconds, home);
    int margin_x = swim_margin_x(fish);
    int span = area.width - 1 - 2 * margin_x, period = 2 * span;
    double travel = swim_travel(route, span, seconds, margin_x, arrival);
    int direction = travel < span ? 1 : -1;
    double along = direction > 0 ? travel : period - travel;
    double edge = fmin(along, span - along);
    double turn = fmin(edge / 18, 1);
    double eased = turn * (2 - turn);
    int length = (int)round(g[2] * (0.27 + 0.73 * eased));
    if (arrival && arrival->side) {
        double after = seconds - arrival->center - fish_passage_clearance(fish);
        if (after * FISH_SWIM_SPEED < 18) length = g[2];
        if (after < 2.5) {
            int entry = seam_y(s.height, s.height - area.height, swim_margin_y(fish), arrival->row);
            y = entry + (int)round((y - entry) * smooth_step(after / 2.5));
        }
    }
    return (FishCanvas){s, {area.x + margin_x + (int)along, y}, direction, length, g[3], {0}};
}

static FishCanvas passage_location(Surface s, const Fish *fish, uint32_t route, SwimArea area,
                                   int height, int bed, double seconds, const FishPassage *passage,
                                   const FishArrival *prior)
{
    double elapsed = seconds - passage->center;
    double clearance = fish_passage_clearance(fish);
    if (passage->incoming && elapsed >= clearance) {
        FishArrival arrival = {.center = passage->center, .row = passage->row, .side = passage->side};
        return swim_location(s, fish, route, (SwimArea){0, 0, s.width, height - bed}, seconds, NULL, &arrival);
    }
    if (!passage->incoming && seconds < passage->start && !passage->solo)
        return swim_location(s, fish, route, area, seconds, NULL, prior);

    int row = seam_y(height, bed, swim_margin_y(fish), passage->row);
    int wall = passage->side < 0 ? 0 : s.width - 1;
    int direction = passage->incoming ? -passage->side : passage->side;
    double clock = passage->incoming ? seconds : fmax(seconds, passage->start);
    int x = (int)floor(wall + direction * (clock - passage->center) * FISH_SWIM_SPEED + 1e-8);
    int length = fish->genome[2];
    double align_at = passage->center - clearance + 4 / FISH_SWIM_SPEED;
    if (!passage->incoming && seconds < align_at) {
        FishCanvas from = swim_location(s, fish, route, area, passage->start, NULL, prior);
        FishCanvas normal = swim_location(s, fish, route, area, seconds, NULL, prior);
        double duration = fmax(0.01, align_at - passage->start);
        double lift = smooth_step((seconds - passage->start) / duration);
        int from_y = passage->start_y >= 0 ? passage->start_y : normal.origin.y;
        row = from_y + (int)round((row - from_y) * lift);
        if (!passage->solo) length = from.length + (int)round((length - from.length) * lift);
    }
    return (FishCanvas){s, {x, row}, direction, length, fish->genome[3], {0}};
}

typedef struct {
    Point origin;
    uint32_t route;
    int home, direction, length, margin_x, margin_y;
    float y, priority, presence;
    bool visible, crossing;
} Swimmer;

static float approach_weight(const Swimmer *a, const Swimmer *b)
{
    enum { LOOK_AHEAD = 38 };
    int gap = abs(a->origin.x - b->origin.x) - a->margin_x - b->margin_x;
    if (gap >= LOOK_AHEAD) return 0;
    float t = (float)clamp(LOOK_AHEAD - gap, 0, LOOK_AHEAD) / LOOK_AHEAD;
    return t * t * (3 - 2 * t) * a->presence * b->presence;
}

static void yield_space(Swimmer *above, Swimmer *below, int height, float weight)
{
    float deficit = above->margin_y + below->margin_y - (below->y - above->y);
    if (deficit <= 0 || weight <= 0) return;
    float up = fmaxf(0, above->y - above->margin_y) * (1 - above->priority);
    float down = fmaxf(0, height - 1 - below->margin_y - below->y) * (1 - below->priority);
    float room = up + down;
    if (room <= 0) return;
    float move = fminf(deficit * weight, room);
    float share = (1 - above->priority) / (2 - above->priority - below->priority);
    float lift = fminf(up, fmaxf(move - down, move * share));
    above->y -= lift;
    below->y += move - lift;
}

static void space_swimmers(const Tank *tank, Swimmer swimmers[FISH_MAX], int height)
{
    // Let neighbors share the vertical clearance before their silhouettes meet.
    int passes = tank->count > 2 ? 2 : 1;
    for (int pass = 0; pass < passes; ++pass) {
        for (int i = 0; i < tank->count; ++i) {
            for (int j = i + 1; j < tank->count; ++j) {
                Swimmer *a = &swimmers[i], *b = &swimmers[j];
                if (!a->visible || !b->visible) continue;
                float weight = approach_weight(a, b);
                if (weight <= 0) continue;
                bool aAbove = a->home <= b->home;
                if (aAbove) yield_space(a, b, height, weight);
                else yield_space(b, a, height, weight);
            }
        }
    }
}

static void layout_swimmers(const Tank *tank, Swimmer swimmers[FISH_MAX], const SwimArea areas[FISH_MAX],
                            Surface surface, int bed, double seconds, const FishPassage *passages, int count,
                            const FishArrival *arrivals)
{
    int height = surface.height;
    SwimArea water = {0, 0, surface.width, height - bed};
    bool solo = count == 1 && passages[0].solo;
    for (int i = 0; i < tank->count; ++i) {
        const Fish *fish = &tank->items[i];
        uint32_t route = fish_route(fish);
        const FishPassage *passage = NULL;
        for (int j = 0; j < count; ++j) {
            if (passages[j].index == i) { passage = &passages[j]; break; }
        }
        FishPassage rebound;
        if (passage && passage->bounce_at > 0 && seconds >= passage->bounce_at) {
            rebound = *passage;
            rebound.incoming = true;
            rebound.center = 2 * rebound.bounce_at - rebound.center;
            passage = &rebound;
        }
        bool crossing = passage != NULL;
        if (solo && !crossing) continue;
        double clearance = fish_passage_clearance(fish);
        if (crossing && (passage->incoming ? passage->center - seconds : seconds - passage->center) > clearance)
            continue;
        const FishArrival *arrival = arrivals ? &arrivals[i] : NULL;
        bool arriving = arrival && arrival->side;
        SwimArea area = arriving ? water : areas[i];
        int margin = swim_margin_y(fish), home;
        FishCanvas canvas = crossing ? passage_location(surface, fish, route, area, height, bed, seconds, passage, arrival)
                                     : swim_location(surface, fish, route, area, seconds, &home, arrival);
        float priority = 0, presence = 1;
        if (crossing) {
            swim_y(area, margin, route, seconds, &home);
            double elapsed = seconds - passage->center;
            double outside = passage->incoming ? -elapsed : elapsed;
            presence = (float)smooth_step(1 - fmax(0, outside) / clearance);
            if (passage->incoming) priority = (float)(1 - smooth_step((elapsed - clearance) / 2.5));
            else priority = (float)smooth_step((seconds - passage->start) /
                                              fmax(0.01, passage->center - clearance + 0.25 - passage->start));
        } else if (arriving) {
            priority = (float)(1 - smooth_step((seconds - arrival->center - clearance) / 2.5));
        }
        swimmers[i] = (Swimmer){canvas.origin, route, home, canvas.direction, canvas.length,
                                swim_margin_x(fish), margin, canvas.origin.y, priority, presence, true,
                                crossing || priority > 0};
    }
    if (!solo) space_swimmers(tank, swimmers, water.height);
}

double fish_passage_wait(const Tank *tank, int index, int width, int height, int side, double seconds,
                         const FishArrival *arrivals, bool approaching_only, int *y)
{
    if (index < 0 || index >= tank->count) return -1;
    int bed = fish_sand_height(height);
    SwimArea water = {0, 0, width, height - bed}, areas[FISH_MAX];
    const Fish *fish = &tank->items[index];
    const FishArrival *arrival = arrivals ? &arrivals[index] : NULL;
    SwimArea area = water;
    if (!arrival) {
        swim_areas(tank, water, areas, NULL);
        area = areas[index];
    } else if (!arrival->side && arrival->width > 0) {
        area.x = arrival->left;
        area.width = arrival->width;
    }
    if ((side < 0 && area.x != 0) || (side > 0 && area.x + area.width != width)) return -1;
    int margin = swim_margin_x(fish);
    int span = area.width - 1 - 2 * margin;
    double travel = swim_travel(fish_route(fish), span, seconds, margin, arrival);
    int direction = travel < span ? 1 : -1;
    if (approaching_only && direction != side) return -1;
    double turn = side > 0 ? (direction > 0 ? span : 3 * span) : 2 * span;
    double wait = (margin + turn - travel) / FISH_SWIM_SPEED;
    if (y && wait <= fish_passage_clearance(fish) + 2.75) {
        if (arrivals) swim_areas(tank,water,areas,arrivals);
        Surface surface = {.width = width, .height = height};
        Swimmer swimmers[FISH_MAX] = {0};
        layout_swimmers(tank, swimmers, areas, surface, bed, seconds, NULL, 0, arrivals);
        *y = (int)roundf(swimmers[index].y);
    }
    return wait;
}

static void bubble(Surface s, int x, int y, int radius, uint16_t color)
{
    if (y + radius < s.first || y - radius >= s.last) return;
    if (radius == 1) { line(s, (Point){x,y}, (Point){x,y}, color); return; }
    int cut = radius / 2;
    Point ring[] = {{x-cut,y-radius},{x+cut,y-radius},{x+radius,y-cut},{x+radius,y+cut},
                    {x+cut,y+radius},{x-cut,y+radius},{x-radius,y+cut},{x-radius,y-cut}};
    polygon(s, ring, 8, color);
    line(s, ring[7], ring[0], 0x86ff);
    line(s, ring[0], ring[0], 0xffff);
    if (radius >= 3) line(s, ring[3], ring[4], 0x24d7);
}

#include "decor.inc"

static void sand_and_bubbles(Surface s, int height, int bed, double seconds)
{
    int floor_y = height - bed;
    for (int y = s.first > floor_y ? s.first : floor_y; y < s.last; ++y) {
        uint16_t *row = s.pixels + (y - s.first) * s.width;
        for (int x = 0; x < s.width; ++x) {
            // Stagger the pixels into small clumps of sand with a sunlit lip.
            int depth = y - floor_y;
            unsigned cell = (unsigned)(x + (depth / 2 % 2) * 3) / 2;
            uint32_t grain = mix(cell + (unsigned)(depth / 2) * 937u);
            if (depth == 0) row[x] = grain % 4 ? 0xff30 : 0xfda8;
            else if (depth < 3) row[x] = grain % 5 ? 0xe4c6 : 0xff30;
            else row[x] = grain % 7 == 0 ? 0xe4c6 : grain % 4 == 0 ? 0x6928 : 0x9a84;
        }
    }

    int lifetime = (height + 17) / 15 + 1;
    int latest = (int)(seconds / 1.45);
    for (int emission = latest; emission > latest - lifetime && emission >= 0; --emission) {
        uint32_t seed = mix(8851u + emission);
        int count = seed % 4 == 0 ? 3 : 1;
        for (int i = 0; i < count; ++i) {
            double age = seconds - emission * 1.45 - i * 0.19;
            if (age < 0) continue;
            uint32_t shape = mix(seed + i);
            int radius = 1 + shape % (s.width < 160 ? 3 : 5);
            int y = floor_y - 1 - (int)(age * (14 + (shape >> 8) % 10));
            if (y < radius || y+radius < s.first || y-radius >= s.last) continue;
            int x = 7 + (int)(seed % (s.width - 14)) + (i - 1) * 4
                + (int)(3 * sin(age * 1.4 + i));
            bubble(s, x, y, radius, 0x42eb);
        }
    }
}

// Sparse stepped shafts and caustics leave open water black.
static void sunlight(Surface s, int floor_y, double seconds)
{
    int tick = (int)(seconds * 5);
    int drift = (int)(6 * sin(seconds * .45));
    for (int y = s.first; y < s.last && y < floor_y; ++y) {
        uint16_t *row = s.pixels + (y-s.first)*s.width;
        for (int i=0; i<5; ++i) {
            int start = (i < 3 ? s.width/3 : 4*s.width/5) + (i%3)*9 + drift - y/3;
            int reach = floor_y * (3 + (i*3)%5) / 9;
            if (y >= reach) continue;
            for (int j=0; j<3+i%3+y/20; ++j) {
                int x = start + j;
                if (x>=0 && x<s.width && ((x+y+tick/3)&3 || y<reach/2))
                    row[x] = y < reach/3 ? 0x10e4 : y < 2*reach/3 ? 0x0883 : 0x0041;
            }
        }
        if (y > floor_y - 20 || y < 16) {
            for (int i=0; i<s.width/14; ++i) {
                int offset = (i*7+tick/2)%16;
                if ((y < 16 ? y : floor_y-y) != 2 + abs(8-offset)) continue;
                int x = (i*37 + tick + (y<16 ? 0 : 17)) % s.width;
                for (int j=0; j<3+i%6 && x+j<s.width; ++j)
                    row[x+j] = j == 2 ? 0x638d : 0x21c7;
            }
        }
    }
}

// A frame owns no pixel pointers. The LCD task streams it in any band size.
typedef struct {
    Point origin, bubbles[2];
    SwimPose pose;
    int direction, length, height;
    bool asleep;
    uint8_t bubble_count;
} PreparedFish;

struct FishFrame {
    PreparedFish fish[FISH_MAX];
    double time;
    const Tank *tank;
    int width, height, next_row;
};

FishFrame *fish_frame_create(void)
{
    return calloc(1,sizeof(FishFrame));
}

static void paint_fish(Surface surface, const PreparedFish *f, const Fish *fish, double seconds)
{
    if (!f->length) return;
    int extent = f->height * FIN_LIMIT / 32 + SWIM_LIFT + 1;
    if (f->origin.y + extent >= surface.first && f->origin.y - extent - 10 < surface.last) {
        if (f->asleep) {
            int x = f->origin.x, y = f->origin.y - f->height/2 - 7 - (int)(seconds*2)%4;
            line(surface,(Point){x,y},(Point){x+3,y},0x9db2);
            line(surface,(Point){x+3,y},(Point){x,y+3},0x9db2);
            line(surface,(Point){x,y+3},(Point){x+3,y+3},0x9db2);
        }
        FishCanvas canvas = {surface, f->origin, f->direction, f->length, f->height, f->pose};
        draw_fish(canvas, fish, seconds);
    }
    if (f->bubble_count) bubble(surface,f->bubbles[0].x,f->bubbles[0].y,2,0x6455);
    if (f->bubble_count == 2) bubble(surface,f->bubbles[1].x,f->bubbles[1].y,1,0x8d79);
}

static void prepare_school(const Tank *tank, Surface surface, double seconds, bool ambient,
                           const FishPassage *passages, int count, const FishArrival *arrivals,
                           const FishClock *clock, FishFrame *frame)
{
    int width = surface.width, height = surface.height;
    int bed = ambient ? fish_sand_height(height) : 0;
    bool solo = count == 1 && passages[0].solo;
    SwimArea water = {0, 0, width, height - bed};
    SwimArea areas[FISH_MAX];
    swim_areas(tank, water, areas, arrivals);
    Swimmer swimmers[FISH_MAX] = {0};
    layout_swimmers(tank, swimmers, areas, surface, bed, seconds, passages, count, arrivals);
    if (clock && !solo) {
        int berths = width / 70;
        if (berths < 1) berths = 1;
        int sleepers = 0;
        bool moved = false;
        for (int i = 0; i < tank->count; ++i) {
            Swimmer *sw = &swimmers[i];
            const Fish *fish = &tank->items[i];
            if (!sw->visible || sw->crossing) continue;
            bool star = fish->genome[0] == 2 && fish->genome[1] == 21;
            if (star) {
                int span = width - 2*sw->margin_x;
                sw->origin.x = sw->margin_x + (int)((span-1)*(.5 + .48*sin(seconds*.045 + sw->route%91)));
                sw->home = water.height - sw->margin_y;
            } else if (fish_sleeping(fish,*clock)) {
                int col = sleepers % berths, row = sleepers / berths;
                ++sleepers;
                sw->origin.x = clamp((2*col+1)*width/(2*berths),sw->margin_x,width-1-sw->margin_x);
                sw->home = clamp(water.height - 34 - 46*row,sw->margin_y,water.height-1-sw->margin_y);
                sw->direction = sw->route&1 ? 1 : -1;
            } else continue;
            sw->origin.y = sw->home;
            sw->y = sw->home;
            sw->priority = .9f;
            moved = true;
        }
        if (moved) space_swimmers(tank,swimmers,water.height);
    }
    for (int i = 0; i < tank->count; ++i) {
        Swimmer fish_position = swimmers[i];
        if (!fish_position.visible) {
            if (frame) frame->fish[i].length = 0;
            continue;
        }
        const Fish *fish = &tank->items[i];
        uint32_t route = fish_position.route;
        bool asleep = clock && !solo && !fish_position.crossing && fish_sleeping(fish,*clock);
        int scale = clock ? fish_growth(fish,clock->hour) : 100;
        PreparedFish f = {
            .origin = {fish_position.origin.x,(int)roundf(fish_position.y)},
            .direction = fish_position.direction, .length = fish_position.length * scale / 100,
            .height = fish->genome[3] * scale / 100, .asleep = asleep
        };
        if (!asleep) {
            float glide = (float)fmod(seconds * swim_rate * 1.45 + (route % 997) * 0.035, cycle);
            f.pose = swim_pose(fish, route, seconds * swim_rate, cosf(glide));
        }
        if (ambient && !asleep && !fish_position.crossing && !(fish->genome[0]==2 && fish->genome[1]==21)) {
            double interval = 3.2 + ((route >> 20) % 35) / 10.0;
            double age = fmod(seconds + (route % 97) / 16.0, interval);
            if (age < 1.85 && seconds >= age) {
                const FishArrival *arrival = arrivals ? &arrivals[i] : NULL;
                SwimArea area = arrival && arrival->side ? water : areas[i];
                FishCanvas source = swim_location(surface, fish, route, area, seconds - age, NULL, arrival);
                int y = source.origin.y + (int)round((fish_position.y - fish_position.origin.y) * (1 - age / 1.85));
                int x = source.origin.x + source.direction * (source.length / 2 + 1);
                f.bubbles[0] = (Point){x + (int)(2.5 * sin(age * 2.7)), y - (int)(age * 15)};
                f.bubble_count = 1;
                if (age > 0.19 && (route & 1)) {
                    f.bubbles[1] = (Point){x - source.direction * 3, y - (int)((age - 0.19) * 12)};
                    f.bubble_count = 2;
                }
            }
        }
        if (frame) frame->fish[i] = f;
        else paint_fish(surface,&f,fish,seconds);
    }
}

static void render_swim(const Tank *tank, int width, int height, int first_row, int rows,
                        double seconds, uint16_t *pixels, bool ambient, const FishPassage *passages, int count,
                        const FishArrival *arrivals, const FishClock *clock, FishFrame *frame)
{
    memset(pixels, 0, (size_t)width * rows * sizeof(*pixels));
    Surface surface = {width, first_row, first_row + rows, pixels, NULL, height};
    int bed = ambient ? fish_sand_height(height) : 0;
    bool solo = count == 1 && passages[0].solo;
    if (ambient && !solo) {
        if (clock && !clock->night) sunlight(surface,height-bed,seconds);
        sand_and_bubbles(surface, height, bed, seconds);
        for (int i = 0; i < DECOR_SLOTS; ++i) {
            int kind = tank->slots[i] - 1;
            if (kind < 0) continue;
            int x, w, h;
            decor_bounds(kind, i, width, height, &x, &w, &h);
            if (surface.last <= height - bed - h - 34) continue;
            decor_draw(kind, width, first_row, rows, x, height - bed, w, h, seconds, pixels);
            if (kind == 3 || kind == 4 || kind == 7 || kind == 6) {
                double age = fmod(seconds + i * 1.7, 7.0);
                if (age < 2.4) {
                    int by = height - bed - h*2/3 - (int)(age*13);
                    bubble(surface,x+w/2+(int)(sin(age*4)*2),by,2,0x6596);
                }
            }
        }
    }
    if (!frame || !first_row || first_row != frame->next_row || frame->time != seconds ||
        frame->tank != tank || frame->width != width || frame->height != height) {
        prepare_school(tank,surface,seconds,ambient,passages,count,arrivals,clock,frame);
        if (!frame) return;
        frame->time = seconds;
        frame->tank = tank;
        frame->width = width;
        frame->height = height;
    }
    frame->next_row = first_row + rows;
    for (int i=0;i<tank->count;++i) paint_fish(surface,&frame->fish[i],&tank->items[i],seconds);
}


void fish_render(const Tank *tank, int width, int height, int first_row, int rows,
                 double seconds, uint16_t *pixels)
{
    render_swim(tank, width, height, first_row, rows, seconds, pixels, false, NULL, 0, NULL, NULL, NULL);
}

void fish_render_aquarium(const Tank *tank, int width, int height, int first_row, int rows,
                          double seconds, uint16_t *pixels)
{
    fish_render_passage(tank, width, height, first_row, rows, seconds, NULL, pixels);
}

void fish_render_passage(const Tank *tank, int width, int height, int first_row, int rows,
                         double seconds, const FishPassage *passage, uint16_t *pixels)
{
    fish_render_routes(tank, width, height, first_row, rows, seconds, passage, NULL, pixels);
}

void fish_render_routes(const Tank *tank, int width, int height, int first_row, int rows,
                        double seconds, const FishPassage *passage, const FishArrival *arrivals, uint16_t *pixels)
{
    fish_render_crossings(tank, width, height, first_row, rows, seconds, passage, passage ? 1 : 0, arrivals, pixels);
}

void fish_render_crossings(const Tank *tank, int width, int height, int first_row, int rows, double seconds,
                           const FishPassage *passages, int count, const FishArrival *arrivals, uint16_t *pixels)
{
    render_swim(tank, width, height, first_row, rows, seconds, pixels, true, passages, count, arrivals, NULL, NULL);
}

void fish_render_world(const Tank *tank, int width, int height, int first_row, int rows, double seconds,
                       const FishPassage *passages, int count, const FishArrival *arrivals, uint16_t *pixels, FishClock clock, FishFrame *frame)
{
    render_swim(tank,width,height,first_row,rows,seconds,pixels,true,passages,count,arrivals,&clock,frame);
}

static void thumbnail(const Tank *tank, int width, int height, uint16_t *pixels, SwimPose pose, double seconds)
{
    memset(pixels, 0, (size_t)width * height * sizeof(*pixels));
    if (tank->count == 0) return;
    const Fish *fish = &tank->items[0];
    Surface surface = {width, 0, height, pixels, NULL, height};
    Point origin = {width / 2, height / 2};
    draw_fish((FishCanvas){surface, origin, 1, fish->genome[2], fish->genome[3], pose}, fish, seconds);
}

void fish_thumbnail(const Tank *tank, int width, int height, uint16_t *pixels)
{
    thumbnail(tank, width, height, pixels, (SwimPose){0}, 0);
}

void fish_thumbnail_frame(const Tank *tank, int width, int height, double seconds, uint16_t *pixels)
{
    if (tank->count == 0) {
        fish_thumbnail(tank, width, height, pixels);
        return;
    }
    const Fish *fish = &tank->items[0];
    seconds *= swim_rate;
    float tilt = (float)fmod(seconds * 1.45, cycle);
    thumbnail(tank, width, height, pixels, swim_pose(fish, fish_route(fish), seconds, cosf(tilt)), seconds / swim_rate);
}

uint16_t fish_palette_color(int index) { return palette[index]; }
