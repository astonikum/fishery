// Fishing uses the same logical pixel grid as the menu and the same clipped bands.
static void thread_line(MenuSurface s, int ax, int ay, int bx, int by, uint16_t color)
{
    int n = max_int(abs(bx - ax), abs(by - ay));
    if (!n || min_int(ay, by) >= s.bottom || max_int(ay, by) < s.top) return;
    for (int i = 0; i <= n; ++i)
        rect(s, ax + (bx - ax) * i / n, ay + (by - ay) * i / n, 1, 1, color);
}

static void ripple(MenuSurface s, int x, int y, int r, uint16_t light)
{
    for (int sign = -1; sign <= 1; sign += 2) {
        rect(s, x - r/2, y + sign * (r/3), r, 1, light);
        rect(s, x + sign * (r - 1), y - 1, 1, 3, light);
        rect(s, x + sign * (r - 3) - 1, y - 2, 3, 1, light);
    }
}

static void fishing_water(MenuSurface s, int bottom, double now)
{
    // Software water shader. Interference between two swells and wind ripples
    // drives a stepped palette. Absolute coordinates keep DMA bands in sync.
    static const int8_t swell[64] = {
        0,3,6,9,11,14,17,19,21,23,25,26,28,29,29,30,
        30,30,29,29,28,26,25,23,21,19,17,14,11,9,6,3,
        0,-3,-6,-9,-11,-14,-17,-19,-21,-23,-25,-26,-28,-29,-29,-30,
        -30,-30,-29,-29,-28,-26,-25,-23,-21,-19,-17,-14,-11,-9,-6,-3,
    };
    int tick = (int)(now * 6);
    int t = (int)(now * 24);
    for (int y = s.top; y < min_int(s.bottom, bottom); ++y) {
        uint16_t *row = s.pixels + (y - s.top) * s.width;
        int a = 4*y + t + swell[(y - t/3) & 63] / 3;
        int b = 7*y - t + swell[(2*y + t/2) & 63] / 4;
        for (int x = 0; x < s.width; ++x) {
            int flow = swell[(2*x + y + t/2) & 63];
            int z = swell[(x + a + flow/4) & 63] + swell[(b - 2*x + flow/8) & 63]
                  + swell[(x*3 + y*13 + t*2) & 63] / 2;
            row[x] = z > 69 ? 0x8e78 : z > 57 ? 0x2493 : z > 34 ? 0x030f :
                     z > 3 ? 0x024c : z > -35 ? 0x01aa : 0x0148;
        }
    }
    for (int i = 0; i < bottom / 6; ++i) {
        int x = (37 * i + 13) % s.width, y = (53 * i + 6) % bottom;
        int t = (tick + i * 7) % 21;
        if (t > 6) continue;
        rect(s, x, y, 3, 1, 0x64b2);
        if (t == 3) rect(s, x + 1, y - 1, 1, 3, 0xb71a);
    }
}

// Two reefs frame the dock. A scalloped foam line follows the submerged rocks.
static void shore(MenuSurface s, int bottom, int tick)
{
    int size = min_int(34, bottom / 4);
    if (s.bottom < bottom - size - 5) return;
    for (int side = 0; side < 2; ++side) {
        for (int i = 0; i < size; i += 3) {
            int x = side ? s.width - i - 3 : i;
            int rise = size - i + (i * 11 + side * 4) % 7;
            int y = bottom - rise;
            rect(s, x, y - 3, 3, rise + 3, 0x02ee);
            rect(s, x, y, 3, rise, 0x048e);
            if ((tick / 4 + i + side) % 5 < 3)
                rect(s, x, y - 1, 3, 1, 0xb77a);
        }
        for (int i = 0; i < 4; ++i) {
            int d = 2 + i * size / 5;
            int x = side ? s.width - d : d;
            int y = bottom - size + d + (side + i) % 3;
            rect(s, x - 5, y + 3, 10, 9, 0x1928);
            rect(s, x - 4, y + 1, 8, 7, 0x52ed);
            rect(s, x - 3, y, 6, 3, 0x94d1);
            rect(s, x - 4, y + 5, 3, 2, 0x338c);
            rect(s, x + 1, y + 2, 2, 1, 0xcd93);
        }
    }
}

static void pier(MenuSurface s, int y, int bottom)
{
    int cx = s.width / 2;
    rect(s, cx - 27, y + 3, 54, bottom - y, 0x0105);
    rect(s, cx - 24, y, 48, bottom - y, 0x2883);
    for (int j = 0; y + j < bottom; j += 6) {
        rect(s, cx - 23, y + j, 46, 5, j % 12 ? 0x9ae6 : 0xbba9);
        rect(s, cx - 23, y + j, 46, 1, 0xed6e);
        rect(s, cx - 14 + j % 19, y + j + 3, 7, 1, 0x8245);
        for (int side = -1; side <= 1; side += 2)
            rect(s, cx + 17 * side, y + j + 2, 1, 1, 0x3904);
    }
    for (int side = -1; side <= 1; side += 2) {
        int x = cx + 22 * side;
        rect(s, x - 4, y - 3, 9, 12, 0x30a2);
        rect(s, x - 3, y - 3, 7, 7, 0xddad);
        rect(s, x - 2, y - 2, 5, 5, 0x9265);
        rect(s, x - 1, y - 1, 3, 3, 0xc409);
        rect(s, x - 4, y + 5, 9, 2, 0xef17);
    }
    // Coil of rope on the left side.
    frame(s, cx - 14, y + 4, 9, 7, 0x59a4);
    frame(s, cx - 13, y + 3, 7, 7, 0xf6b3);
    frame(s, cx - 11, y + 5, 3, 3, 0xf6b3);
    rect(s, cx - 9, y + 10, 5, 1, 0xf6b3);
    // Bait pail with a wire handle.
    rect(s, cx + 7, y + 4, 8, 8, INK);
    rect(s, cx + 8, y + 4, 6, 6, 0x6412);
    frame(s, cx + 7, y + 3, 8, 6, WHITE);
    rect(s, cx + 9, y + 5, 4, 2, 0x0126);
}

static const char *catch_kind(const FishUI *ui)
{
    static const char *const species_ru[] = {
        "ТРЕСКА","РЫБА-БАБОЧКА","УДИЛЬЩИК","РЫБА-КЛОУН","КРЫЛАТКА","ПЕТУШОК",
        "МУРЕНА","ЩУКА","ТУНЕЦ","ДИСКУС","КОИ","РЫБА-ИГЛОБРЮХ","МОРСКОЙ КОНЕК",
        "РЫБА-МЕЧ","ЛЕТУЧАЯ РЫБА","РЫБА-ЛУНА"
    };
    static const char *const items[DECOR_KINDS][2] = {
        {"RIBBON KELP","ЛАМИНАРИЯ"},{"GOLDEN KELP","ЗОЛОТАЯ ТРАВА"},{"BLUE KELP","СИНЯЯ ТРАВА"},
        {"TREASURE CHEST","СУНДУК"},{"SKULL","ЧЕРЕП"},{"ROCKS","КАМНИ"},{"CORAL","КОРАЛЛ"},
        {"PEARL SHELL","ЖЕМЧУЖНИЦА"},{"TALL KELP","ДЛИННАЯ ТРАВА"},{"CRYSTAL","КРИСТАЛЛ"},
        {"AMBER","ЯНТАРЬ"},{"AMMONITE","АММОНИТ"}
    };
    const Fishing *f = &ui->fishing;
    if (f->decor >= 0) return items[f->decor][ui->language];
    int kind = f->fish.genome[1];
    return word(ui, fish_design_name(2, kind), species_ru[kind]);
}

static const char catch_art[2][16][17] = {
    { // Keep — arrow into a creel
        "..gggggggggggg..",
        ".gttttttttttttg.",
        "gtttttwwwwtttttg",
        "gtttttwwwwtttttg",
        "gtttttwwwwtttttg",
        "gtttwwwwwwwwtttg",
        "gttttwwwwwwttttg",
        "gtttttwwwwtttttg",
        "gtkkkttwwttkkktg",
        "gtkyykkkkkkyyktg",
        "gtkyyyyyyyyyyktg",
        "gttkmymymymykttg",
        "gttkymymymymkttg",
        "gtttkkkkkkkktttg",
        ".gttttttttttttg.",
        "..gggggggggggg..",
    },
    { // Release — a fish returning to the waves
        "..cccccccccccc..",
        ".cbbbbbbbbbbbbc.",
        "cbbbbbbbbbbbbbbc",
        "cbbbbbbwwwwbbbbc",
        "cbyybbwwwwwwbbbc",
        "cbbyywwwwwkkwbbc",
        "cbbbywwwwwkkwwbc",
        "cbbyywwwwwwwwbbc",
        "cbyybbbyyyybbbbc",
        "cbbbbbbbbbbbbbbc",
        "cbccbbccbbccbbbc",
        "ccttccbbccbbccbc",
        "cbttttttttttttcc",
        "cbttttccccctttbc",
        ".cbbbbbbbbbbbbc.",
        "..cccccccccccc..",
    },
};

static void catch_card(MenuSurface s, const FishUI *ui, int h, double now)
{
    const Fishing *f = &ui->fishing;
    int cx = s.width / 2, step = h >= 180 ? 16 : h < 100 ? 8 : 10;
    int base = h < 100 ? 1 : h - 4 * step - 33;
    bool item = f->decor >= 0;
    rect(s, 0, 0, s.width, h, INK);
    if (h >= 100) header(s, word(ui, "CATCH", "УЛОВ"), 12, 1);
    if (h >= 100) {
        reef(s, base - 4);
        int size = min_int(h >= 180 ? 56 : 36, base - 22);
        int mid = (base + 8) / 2;
        if (item) decor_draw(f->decor, s.width, s.top, s.bottom - s.top, cx - size/2,
                             mid + size/2, size, size, now, s.pixels);
        else {
            int a = max_int(12, s.top), b = min_int(base - 4, s.bottom);
            if (b > a) fish_draw_sprite(&f->fish, s.width, a, b-a, cx, mid,
                min_int(145, (base - 18) * 100 / (f->fish.genome[3] * 3 / 2 + 5)), now, s.pixels + (a - s.top) * s.width);
        }
    }
    centered(s, cx, base, item ? word(ui, "DECOR +1", "ДЕКОР +1") : fish_name(&f->fish), 1, SAND);
    centered(s, cx, base + step, catch_kind(ui), 1, WHITE);
    char line[48];
    if (!item) {
        int l = f->fish.genome[2], d = f->fish.genome[3];
        int grams = l * d * d / 12;
        const char *finish = fish_colorway_name(f->fish.genome[4]);
        snprintf(line, sizeof(line), "%d %s%s%s", grams, word(ui,"G","Г"), *finish ? "  " : "",
                 f->fish.genome[4] >= FISH_COLORWAY_COUNT - 2 ? "RGB" : finish);
        centered(s, cx, base + step * 2, line, 1, MUTED);
    }
    char percent[20];
    snprintf(percent, sizeof(percent), "%u.%06u", (unsigned)(f->odds / 1000000), (unsigned)(f->odds % 1000000));
    int n = strlen(percent);
    while (percent[n-1] == '0') --n;
    if (percent[n-1] == '.') --n;
    percent[n] = 0;
    snprintf(line, sizeof(line), "%s %s%%", word(ui,"CHANCE","ШАНС"), percent);
    centered(s, cx, base + step * 3, line, 1, SAGE);
    for (int i = 0; i < 2; ++i)
        menu_button(s, 16, 16, catch_art[i], cx + (i ? 14 : -14), h - 22, ui->cursor == i, false);
    centered(s, cx, h - 9, ui->cursor ? word(ui,"RELEASE","ОТПУСТИТЬ") :
             word(ui,"KEEP","ЗАБРАТЬ"), 1, ui->cursor ? WHITE : SAGE);
}

static void fishing_view(MenuSurface s, const FishUI *ui, int height, double now)
{
    const Fishing *f = &ui->fishing;
    if (f->phase == CAST_LANDED) { catch_card(s, ui, height, now); return; }
    int w = s.width, cx = w / 2, bottom = height - 12;
    int dock = bottom - min_int(32, height / 7);
    int tip = dock - min_int(18, height / 10);
    int tx = cx + (int)((f->x - 0.5) * 24);
    int x = (int)roundf(f->x * (w - 1)), y = 8 + (int)((tip - 12) * f->depth);
    int tick = (int)(now * 10);
    double elapsed = now - f->since;
    bool reel = f->phase == CAST_REEL, bite = f->phase == CAST_BITE;
    bool aiming = f->phase == CAST_AIM;
    fishing_water(s, bottom, now);
    shore(s, bottom, tick);
    pier(s, dock, bottom);
    const char *hint = word(ui,"< OK / CAST >","< OK / ЗАБРОС >");
    if (reel) {
        double t = fmin(1, elapsed / f->duration);
        y += (int)((tip - y) * t);
        rect(s, 0, 0, w, 4, INK);
        rect(s, 1, 1, (int)((w-2)*t), 2, SAND);
        bool danger = f->x < 0.19 || f->x > 0.81;
        if (f->decor < 0) {
            rect(s, 0, 4, 2, bottom - 4, danger ? RED : 0x7a48);
            rect(s, w - 2, 4, 2, bottom - 4, danger ? RED : 0x7a48);
            int sign = -f->direction;
            hint = sign < 0 ? word(ui,"<<< PULL LEFT","<<< ВЛЕВО") : word(ui,"PULL RIGHT >>>","ВПРАВО >>>");
            int dx = x + sign * 11;
            for (int j = -3; j <= 3; ++j)
                rect(s, dx - sign * abs(j), y + j, 2, 1, SAND);
            rect(s, x - 6, y + 3, 13, 4, 0x00c5);
            rect(s, x - 4, y + 2, 9, 6, 0x00c5);
            rect(s, x + sign * 7 - 2, y + 2 + tick % 2, 4, 6, 0x00c5);
        } else hint = word(ui,"REELING IN","ПОДЪЕМ");
    } else if (f->phase == CAST_WAIT || bite) {
        hint = word(ui,"OK / REEL IN","OK / СМОТАТЬ");
        double approach = f->bite - now;
        if (approach < 1.65) {
            int sign = x < cx ? 1 : -1;
            int px = x + sign * (int)(fmax(0, approach) * 26);
            int py = y + (int)(sin(now * 5) * 3);
            for (int i = 0; i < 9; ++i) {
                int age = (i * 3 + tick) % 11;
                rect(s, px + sign * age, py + (i % 2 ? 1 : -1) * (2 + age / 2),
                     age < 4 ? 2 : 1, 1, age < 6 ? 0xb77b : 0x44f3);
            }
        }
        if (bite) {
            hint = word(ui,"! OK / HOOK !","! OK / ПОДСЕЧКА !");
            y += (tick % 4 < 2) ? 5 : 1;
            centered(s, x, max_int(0, y - 16), "!", 1, 0xffe6);
        } else {
            double fly = fmin(1, elapsed / 0.38);
            x = tx + (int)((x - tx) * fly);
            y = tip + (int)((y - tip) * fly - 7 * sin(fly * 3.14159));
        }
    } else if (f->phase == CAST_RETRACT) {
        double t = fmin(1, elapsed / 0.45);
        x += (int)((tx - x) * t);
        y += (int)((tip - y) * t);
        hint = word(ui, "REELING IN", "ПОДЪЕМ");
    }
    if (aiming) {
        for (int i = 1; i < 9; ++i)
            rect(s, tx + (x-tx)*i/9, tip + (y-tip)*i/9, 1, 1, 0x9df6);
        ripple(s, x, y, 8 + tick / 4 % 2, SAND);
        rect(s, x-2, y, 5, 1, WHITE);
        rect(s, x, y-2, 1, 5, WHITE);
    } else if (f->phase <= CAST_RETRACT) {
        thread_line(s, tx, tip, x, y, 0xc6f8);
        ripple(s, x, y+1, 6 + tick % 5, bite ? WHITE : 0x44f3);
        rect(s, x-2, y-5, 5, 7, INK);
        rect(s, x-1, y-6, 3, 4, 0xfa47);
        rect(s, x-1, y-2, 3, 3, WHITE);
        rect(s, x, y-7, 1, 2, 0xff27);
    } else {
        const char *message = f->phase == CAST_MISSED ? word(ui,"MISSED","УПУЩЕНО") :
            f->phase == CAST_BROKEN ? word(ui,"LINE BROKE","ОБРЫВ ЛЕСКИ") :
            f->phase == CAST_FULL ? word(ui,"NO ROOM","НЕТ МЕСТА") :
            f->phase == CAST_SAVE_ERROR ? word(ui,"SAVE FAILED","ОШИБКА ЗАПИСИ") :
            word(ui,"RELEASED","ОТПУЩЕНО");
        rect(s, 5, tip/2 - 7, w-10, 17, INK);
        centered(s, cx, tip/2 - 2, message, 1, SAND);
        hint = word(ui,"OK / AGAIN","OK / ЕЩЕ");
    }
    thread_line(s, cx-1, dock+7, tx-1, tip, INK);
    thread_line(s, cx, dock+7, tx, tip, 0xfe28);
    rect(s, cx-2, dock+4, 5, 6, INK);
    rect(s, cx-1, dock+5, 3, 3, SAND);
    rect(s, cx + (reel && (tick & 1) ? 2 : -3), dock+6, 2, 2, WHITE);
    rect(s, 0, bottom, w, 12, bite ? 0x9165 : INK);
    centered(s, cx, bottom + 3, hint, 1, bite ? 0xffff : WHITE);
}
