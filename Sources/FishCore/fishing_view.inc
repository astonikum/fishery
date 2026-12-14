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

static void fishing_water(MenuSurface s, int bottom, double now, int weather, bool night)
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
    int t = (int)(now * (weather==2 ? 40 : weather==0 ? 15 : 24));
    for (int y = s.top; y < min_int(s.bottom, bottom); ++y) {
        uint16_t *row = s.pixels + (y - s.top) * s.width;
        int a = 4*y + t + swell[(y - t/3) & 63] / 3;
        int b = 7*y - t + swell[(2*y + t/2) & 63] / 4;
        // The three waves repeat every 64 pixels. Fog has its own period.
        int8_t wave[64];
        for (int x = 0; x < min_int(64, s.width); ++x) {
            int flow = swell[(2*x + y + t/2) & 63];
            int z = swell[(x + a + flow/4) & 63] + swell[(b - 2*x + flow/8) & 63]
                  + swell[(x*3 + y*13 + t*2) & 63] / 2;
            if (weather == 3) wave[x] = z;
            if (night) row[x] = z>64 ? 0x6bb2 : z>40 ? 0x21cd : z>8 ? 0x10e8 : z>-30 ? 0x0865 : 0x0023;
            else row[x] = z > 69 ? 0x8e78 : z > 57 ? 0x2493 : z > 34 ? 0x030f :
                     z > 3 ? 0x024c : z > -35 ? 0x01aa : 0x0148;
        }
        for (int x = 64; x < s.width; x += 64)
            memcpy(row + x, row, min_int(64, s.width - x) * sizeof(*row));
        if (weather == 3) {
            for (int x = 0; x < s.width; ++x) {
                if (swell[(y*3 + x/6 - t/5)&63] + swell[(x/2 + t/7)&63]/3 <= 12) continue;
                bool bright = wave[x & 63] > 20;
                row[x] = night ? (bright ? 0x52cf : 0x31eb) : (bright ? 0x8575 : 0x54b2);
            }
        }
    }
    if (weather == 3) {
        for (int i=0; i<bottom/4; ++i) {
            int x = (tick/2 + i*47) % (s.width+64) - 48;
            int y = i*23 % bottom;
            rect(s,x,y,32+i%15,2,night ? 0x2129 : 0x6472);
            rect(s,x+7,y-1,15,1,night ? 0x31aa : 0x8555);
        }
    } else if (weather) {
        bool storm = weather==2;
        for (int i=0; i<(storm ? 58 : 25); ++i) {
            int y = (i*37 + tick*9) % bottom;
            int x = (i*71 + tick*(storm ? 5 : 1)) % s.width;
            if ((tick+i)%9==0) ripple(s,x,y,3,0x8515);
            else thread_line(s,x,y,x+(storm ? 4 : 1),y+5,night ? 0x4270 : 0x9618);
        }
        if (storm && tick%73<2) {
            thread_line(s, s.width/3,0,s.width/3-6,9,WHITE);
            thread_line(s, s.width/3-6,9,s.width/3+1,8,WHITE);
            thread_line(s, s.width/3+1,8,s.width/3-5,20,WHITE);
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

static const char *species_name(const FishUI *ui, int kind)
{
    static const char *const species_ru[] = {
        "ТРЕСКА","РЫБА-БАБОЧКА","УДИЛЬЩИК","РЫБА-КЛОУН","КРЫЛАТКА","ПЕТУШОК",
        "МУРЕНА","ЩУКА","ТУНЕЦ","ДИСКУС","КОИ","РЫБА-ИГЛОБРЮХ","МОРСКОЙ КОНЕК",
        "РЫБА-МЕЧ","ЛЕТУЧАЯ РЫБА","РЫБА-ЛУНА","РИФОВАЯ АКУЛА","ПАРУСНИК","МАНДАРИНКА",
        "МАНТА","МЕДУЗА","МОРСКАЯ ЗВЕЗДА","ДРАКОН СОЛНЦА","КОРОНА БЕЗДНЫ"
    };
    return word(ui, fish_design_name(2, kind), species_ru[kind]);
}

static const char *catch_kind(const FishUI *ui)
{
    static const char *const items[DECOR_KINDS][2] = {
        {"RIBBON KELP","ЛАМИНАРИЯ"},{"GOLDEN KELP","ЗОЛОТАЯ ТРАВА"},{"BLUE KELP","СИНЯЯ ТРАВА"},
        {"TREASURE CHEST","СУНДУК"},{"SKULL","ЧЕРЕП"},{"ROCKS","КАМНИ"},{"CORAL","КОРАЛЛ"},
        {"PEARL SHELL","ЖЕМЧУЖНИЦА"},{"TALL KELP","ДЛИННАЯ ТРАВА"},{"CRYSTAL","КРИСТАЛЛ"},
        {"AMBER","ЯНТАРЬ"},{"AMMONITE","АММОНИТ"}
    };
    const Fishing *f = &ui->fishing;
    if (f->decor >= 0) return items[f->decor][ui->language];
    return species_name(ui, f->fish.genome[1]);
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
    { // Release
        "..rrrrrrrrrrrr..",
        ".rkkkkkkkkkkkkr.",
        "rkkkkkkkkkkkkkkr",
        "rkkRRkkkkkkRRkkr",
        "rkkRRRkkkkRRRkkr",
        "rkkkRRRkkRRRkkkr",
        "rkkkkRRRRRRkkkkr",
        "rkkkkkRRRRkkkkkr",
        "rkkkkkRRRRkkkkkr",
        "rkkkkRRRRRRkkkkr",
        "rkkkRRRkkRRRkkkr",
        "rkkRRRkkkkRRRkkr",
        "rkkRRkkkkkkRRkkr",
        "rkkkkkkkkkkkkkkr",
        ".rkkkkkkkkkkkkr.",
        "..rrrrrrrrrrrr..",
    },
};

typedef struct {
    uint32_t minimum; // Millionths of a percent, before display rounding.
    uint16_t color;
    const char *label[2];
} CatchRank;

static const CatchRank *catch_rank(uint32_t odds)
{
    static const CatchRank ranks[] = {
        {600000, 0xbdf7, {"COMMON", "ОБЫЧНЫЙ"}},
        {250000, 0x674e, {"UNCOMMON", "НЕОБЫЧНЫЙ"}},
        {100000, 0x5d5f, {"RARE", "РЕДКИЙ"}},
        { 20000, 0xc47f, {"SPECIAL", "ОСОБЫЙ"}},
        {  5000, 0xfe87, {"LEGENDARY", "ЛЕГЕНДАРНЫЙ"}},
        {     0, 0xfaeb, {"SUPREME", "SUPREME"}},
    };
    const CatchRank *rank = ranks;
    while (odds < rank->minimum) ++rank;
    return rank;
}

// A condensed 8x12 pixel face keeps long species names and both numbers
// legible on the 135-pixel panel. Keep all five columns of the source glyph.
static int catch_width(const char *text, int scale, bool narrow)
{
    int width = text_width(text,1);
    return narrow ? (width+1)/6*9-1 : width*scale;
}

static void catch_text(MenuSurface s, int x, int y, const char *text, int scale, bool narrow, uint16_t color)
{
    if (!narrow) {
        text_at(s,x,y,text,scale,color);
        return;
    }
    static const int dx[] = {0,2,3,5,6,8}, dy[] = {0,2,3,5,7,9,10,12};
    if (y+12 <= s.top || y >= s.bottom) return;
    while (*text) {
        const uint8_t *rows = glyph(next_code(&text));
        for (int j=0;j<7;++j)
            for (int i=0;i<5;++i)
                if (rows[j] & (16 >> i))
                    rect(s,x+dx[i],y+dy[j],dx[i+1]-dx[i],dy[j+1]-dy[j],color);
        x += 9;
    }
}

static void catch_card(MenuSurface s, const FishUI *ui, int h, double now)
{
    const Fishing *f = &ui->fishing;
    bool item = f->decor >= 0;
    const CatchRank *rank = catch_rank(f->odds);
    const char *kind = catch_kind(ui), *label = rank->label[ui->language];
    int scale = s.width >= 135 && h >= 200 ? 2 : 1;
    bool narrow = scale == 2 && s.width < 172;
    int title_scale = h >= 180 ? 2 : 1;
    int cx = s.width/2, top = 12*title_scale;
    int kind_w = catch_width(kind,scale,narrow), badge_w = catch_width(label,scale,narrow) + 8*scale;
    int total = kind_w + 5*scale + badge_w;
    bool wrap = total > s.width - 4*scale;
    int button_scale = h >= 180 ? 2 : 1;
    int button_y = h - 13*button_scale;
    int stats = button_y - 8*button_scale - 12*scale - (button_scale-scale)*5;
    int badge = stats - 16*scale;
    int base = badge - (wrap ? 14 : 4)*scale;
    int left = wrap ? cx-badge_w/2 : (s.width-total)/2 + kind_w + 5*scale;
    if (s.top < base) {
        const char *title = !item && f->record ? word(ui,"NEW RECORD","РЕКОРД") : word(ui,"CATCH","УЛОВ");
        const char *finish = item ? "" : f->fish.genome[4] >= FISH_COLORWAY_COUNT - 2 ? "RGB" :
                             fish_colorway_name(f->fish.genome[4]);
        char heading[40];
        snprintf(heading, sizeof(heading), "%s%s%s", title, *finish ? " / " : "", finish);
        reef(s, base);
        if (text_width(heading,title_scale) > s.width-4 && *finish) {
            header(s,title,top, title_scale);
            centered(s,cx,top+3,finish,1,SAND);
        } else header(s,heading,top,title_scale);
        int mid = (base + top) / 2;
        if (item) {
            int size = min_int(s.width / 2, base - top - 8);
            decor_draw(f->decor, s.width, s.top, s.bottom - s.top, cx - size/2,
                       mid + size/2, size, size, now, s.pixels);
        } else {
            int a = max_int(top, s.top), b = min_int(base, s.bottom);
            if (b > a) fish_draw_portrait(&f->fish, s.width, a, b-a, mid, base-top,
                                          now, s.pixels + (a-s.top)*s.width);
        }
    }
    if (s.bottom <= base) return;
    rect(s, 0, base, s.width, 1, BORDER);
    catch_text(s, wrap ? cx - kind_w/2 : (s.width-total)/2, (wrap ? badge-10*scale : badge+3*scale) + narrow, kind, scale, narrow, WHITE);
    frame(s, left, badge, badge_w, 13*scale, rank->color);
    catch_text(s, left+4*scale, badge+3*scale+narrow, label, scale, narrow, rank->color);

    char amount[20], chance[20];
    char sep = ui->language == FISH_RU ? ',' : '.';
    if (item) snprintf(amount, sizeof(amount), "%s", word(ui,"DECOR +1","ДЕКОР +1"));
    else format_mass(amount, sizeof(amount), ui, fish_mass(&f->fish));
    unsigned pct100 = (f->odds + 5000) / 10000;
    if (pct100 == 0) snprintf(chance, sizeof(chance), "<0%c01%%", sep);
    else snprintf(chance, sizeof(chance), "%u%c%02u%%", pct100/100, sep, pct100%100);
    bool condensed = narrow || text_width(amount,scale) + text_width(chance,scale) + 10*scale > s.width;
    int space = s.width - catch_width(amount,scale,condensed) - catch_width(chance,scale,condensed);
    int gap = min_int(13*scale, space-4);
    int x = (space-gap)/2;
    catch_text(s, x, stats, amount, scale, condensed, WHITE);
    x += catch_width(amount,scale,condensed);
    rect(s, x+(gap-scale)/2, stats, scale, 7*scale, BORDER);
    catch_text(s, x+gap, stats, chance, scale, condensed, SAGE);
    for (int i = 0; i < 2; ++i)
        scaled_button(s, 16, 16, catch_art[i], button_scale, cx + (i ? 14 : -14)*button_scale, button_y, ui->cursor == i, false);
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
    bool night = aiming ? ui->clock.night : f->night;
    fishing_water(s, bottom, now,f->weather,night);
    shore(s, bottom, tick);
    pier(s, dock, bottom);
    if (aiming) {
        static const char *const sky[][2] = {{"CALM","ШТИЛЬ"},{"RAIN","ДОЖДЬ"},{"STORM","ШТОРМ"},{"FOG","ТУМАН"}};
        rect(s,2,2,15+text_width(sky[f->weather][ui->language],1),11,INK);
        rect(s,5,4,6,6,SAND);
        if (night) rect(s,7,3,5,5,INK);
        text_at(s,14,4,sky[f->weather][ui->language],1,WHITE);
    }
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
            hint = sign < 0 ? word(ui,"< LEFT","< ВЛЕВО") : word(ui,"RIGHT >","ВПРАВО >");
            int dx = x + sign * 11;
            for (int j = -3; j <= 3; ++j)
                rect(s, dx - sign * abs(j), y + j, 2, 1, now < f->pull_until ? WHITE : SAND);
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
        int box = text_width(message,1) + 14;
        rect(s, cx-box/2, tip/2 - 7, box, 17, INK);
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
