int decor_placed(const Tank *tank, int kind)
{
    int count = 0;
    for (int i = 0; i < DECOR_SLOTS; ++i) count += tank->slots[i] == kind + 1;
    return count;
}

int decor_total(const Tank *tank, int kind)
{
    return (unsigned)kind < DECOR_KINDS ? tank->owned[kind] : 0;
}

bool decor_set_total(Tank *tank, int kind, int total)
{
    if ((unsigned)kind >= DECOR_KINDS || total > 9 || total < decor_placed(tank, kind)) return false;
    tank->owned[kind] = total;
    return true;
}

void decor_clear(Tank *tank, int kind)
{
    for (int i = 0; i < DECOR_SLOTS; ++i)
        if (tank->slots[i] == kind + 1) tank->slots[i] = 0;
}

// Only the dimensions depend on the hash.
void decor_bounds(int kind, int slot, int width, int height, int *x, int *w, int *h)
{
    static const int aspect[] = {270, 195, 220, 80, 105, 70, 115, 86, 460};
    unsigned hash = mix(73u + kind * 257u + slot);
    int cell = width / DECOR_SLOTS;
    *w = cell * (85 + hash % 16) / 100;
    *h = *w * aspect[kind] * (91 + (hash >> 8) % 19) / 10000;
    *h = clamp(*h, 6, height / 2);
    *x = (2 * slot + 1) * width / (2 * DECOR_SLOTS) - *w / 2;
}

typedef struct {
    Surface surface;
    int x, bottom, w, h;
    uint16_t ink, detail;
    float sway, curl;
} DecorDrawing;

// Shapes use x from -50 to 50 and y from the seabed (0) to the tip (100).
static Point decor_point(DecorDrawing d, Point p)
{
    return (Point){d.x + (p.x + 50) * (d.w - 1) / 100, d.bottom - p.y * (d.h - 1) / 100};
}

static void decor_stroke(DecorDrawing d, Point a, Point b, uint16_t color)
{
    line(d.surface, decor_point(d, a), decor_point(d, b), color);
}

static void decor_path(DecorDrawing d, const Point *points, int count, uint16_t color)
{
    for (int i = 1; i < count; ++i)
        decor_stroke(d, points[i - 1], points[i], color);
}

static void kelp_blade(DecorDrawing d, int root, int tip, int height, int spread)
{
    Point left = {root, 0}, right = left, vein = left;
    for (int i = 1; i <= 12; ++i) {
        float t = i / 12.0f;
        int y = (int)(height * t);
        int x = root + (int)((tip - root) * t + (d.sway + d.curl * (1 - t)) * t * t);
        int half = (int)(spread * 4 * t * (1 - t));
        Point a = {x - half, y}, b = {x + half, y}, c = {x, y};
        decor_stroke(d, left, a, d.ink);
        decor_stroke(d, right, b, d.ink);
        if (spread >= 8) decor_stroke(d, vein, c, d.detail);
        left = a;
        right = b;
        vein = c;
    }
}

void decor_draw(int kind, int width, int first, int rows, int x, int bottom, int w, int h,
                double seconds, uint16_t *pixels)
{
    if ((unsigned)kind >= DECOR_KINDS || w <= 0 || h <= 0 || bottom < first || bottom - h >= first + rows) return;
    static const uint16_t inks[] = {0x66af, 0xc628, 0x4edd, 0xf568, 0xdf19, 0xad97, 0xfb51, 0xf55c, 0x7ed2};
    static const uint16_t details[] = {0x248b, 0x8ce5, 0x24f2, 0xff50, 0x94b2, 0x632e, 0xfe15, 0xffff, 0x34ca};
    float phase = (float)seconds * 1.65f + x * 0.13f;
    DecorDrawing d = {{width, first, first + rows, pixels, NULL, 0}, x, bottom, w, h,
                      inks[kind], details[kind], 14 * sinf(phase), 20 * cosf(phase)};
#define PATH(color, ...) do { \
    const Point points[] = {__VA_ARGS__}; \
    decor_path(d, points, (int)(sizeof(points) / sizeof(*points)), d.color); \
} while (0)
    switch (kind) {
        case 0:
            kelp_blade(d, 0, -30, 77, 7);
            kelp_blade(d, 2, 4, 100, 8);
            kelp_blade(d, 5, 31, 59, 7);
            break;
        case 1:
            kelp_blade(d, -8, -24, 66, 14);
            kelp_blade(d, 0, 5, 100, 12);
            kelp_blade(d, 9, 25, 82, 13);
            break;
        case 2:
            kelp_blade(d, 0, -28, 91, 4);
            kelp_blade(d, 2, -13, 69, 3);
            kelp_blade(d, 4, 19, 100, 4);
            kelp_blade(d, 6, 34, 79, 3);
            break;
        case 3: {
            int lift = (int)(12 * (1 + sinf(phase * 0.6f)));
            PATH(ink, {-43,0}, {44,0}, {44,48}, {-43,48}, {-43,0});
            PATH(ink, {-43,48 + lift}, {-32,81 + lift / 2}, {32,81 + lift / 2},
                      {44,48 + lift}, {-43,48 + lift});
            PATH(detail, {-9,48}, {-9,29}, {9,29}, {9,48});
            PATH(detail, {-31,0}, {-31,48});
            PATH(detail, {32,0}, {32,48});
            break;
        }
        case 4:
            PATH(ink, {-21,0}, {21,0}, {21,22}, {35,40}, {39,66}, {26,89},
                      {0,99}, {-26,89}, {-39,66}, {-35,40}, {-21,22}, {-21,0});
            PATH(detail, {-28,63}, {-12,66}, {-8,47}, {-23,44}, {-28,63});
            PATH(detail, {28,63}, {12,66}, {8,47}, {23,44}, {28,63});
            PATH(ink, {-19,15}, {19,15});
            PATH(detail, {0,37}, {-5,26}, {5,26}, {0,37});
            break;
        case 5:
            PATH(ink, {-48,0}, {-42,38}, {-28,49}, {-14,36}, {-6,67}, {9,86},
                      {29,77}, {44,49}, {49,0}, {-48,0});
            PATH(detail, {-14,36}, {4,23}, {8,0});
            PATH(detail, {-6,67}, {14,52}, {29,77});
            PATH(detail, {14,52}, {16,26}, {35,18}, {44,49});
            break;
        case 6: {
            int tip = (int)(d.sway / 2);
            PATH(ink, {-13,0}, {15,0}, {3,23}, {7,59}, {tip,98});
            PATH(ink, {5,38}, {-24,53}, {-37 + tip,85});
            PATH(detail, {-24,53}, {-44 + tip,65});
            PATH(detail, {7,59}, {-14 + tip,88});
            PATH(ink, {4,36}, {29,52}, {38 + tip,84});
            PATH(detail, {29,52}, {44 + tip,63});
            break;
        }
        case 7: {
            int lift = (int)(10 * (1 + sinf(phase * 0.55f)));
            PATH(ink, {-46,39}, {-26,11}, {0,0}, {26,11}, {46,39}, {-46,39});
            PATH(ink, {-46,39}, {-50,58 + lift}, {-28,74 + lift}, {0,79 + lift},
                      {28,74 + lift}, {50,58 + lift}, {46,39});
            PATH(detail, {0,43}, {-9,53}, {0,65}, {9,53}, {0,43});
            PATH(detail, {-23,41}, {-30,66 + lift});
            PATH(detail, {23,41}, {30,66 + lift});
            break;
        }
        case DECOR_TALL_KELP:
            kelp_blade(d, 0, 7, 100, 20);
            break;
    }
    if (kind == 4 || kind == 5) {
        int rise = 55 + (int)(fmod(seconds + x * 0.07, 2.4) * 16);
        int drift = (int)(d.sway / 2);
        PATH(detail, {drift - 5,rise}, {drift,rise + 6}, {drift + 5,rise},
                     {drift,rise - 6}, {drift - 5,rise});
    }
#undef PATH
}
