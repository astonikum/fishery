#include "aquarium.h"
#include <assert.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static uint16_t full[240 * 320], stripes[240 * 320];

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

static void check_finishes(Tank tank)
{
    enum { W = 80, H = 56 };
    uint8_t *g = tank.items[0].genome;
    g[1] = 1;
    g[11] = 0;
    uint16_t edges[8];
    for (int finish = FISH_STANDARD_COLORWAYS; finish < FISH_COLORWAY_COUNT; ++finish) {
        g[4] = finish;
        for (int step = 0; step < 8; ++step) {
            double now = step + 0.5;
            uint16_t colors[8 * 5] = {0};
            int count = 0;
            fish_thumbnail_frame(&tank, W, H, now, full);
            for (int i = 0; i < W * H; ++i) {
                uint16_t pixel = full[i];
                if (!pixel || pixel == 0xffff || pixel == 0x0842 || pixel == 0xbdf7 || pixel == 0x7bef) continue;
                int j = 0;
                while (j < count && colors[j] != pixel) ++j;
                if (j == count) {
                    assert(count < 8 * 5);
                    colors[count++] = pixel;
                }
            }
            if (finish == FISH_COLORWAY_COUNT - 1) assert(count >= 16);
            else assert(count >= 3 && count <= 5);
            if (finish == FISH_COLORWAY_COUNT - 2) {
                // All eight hue palettes retain distinct outlines and body colors.
                edges[step] = colors[0];
                for (int i = 0; i < step; ++i) assert(edges[i] != edges[step]);
            }
            memset(full, 0, W * H * sizeof(*full));
            memset(stripes, 0, W * H * sizeof(*stripes));
            fish_draw_sprite(&tank.items[0], W, 0, H, 40, 28, 100, now, full);
            for (int y = 0; y < H; y += 7)
                fish_draw_sprite(&tank.items[0], W, y, 7, 40, 28, 100, now, stripes + W * y);
            assert(!memcmp(full, stripes, W * H * sizeof(*full)));
        }
    }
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
            else if (y >= 16 && x < 36) assert(stripes[i] == 0x9db2);
            else if (x >= 36) assert(stripes[i] == stripes[36] && stripes[i] != 0);
            else if (x < 2 || y < 2 || x >= 34 || y >= 14) assert(stripes[i] == 0x0841);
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
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    fish_ui_key(&ui, &tank, FISH_RIGHT, time);
    fish_ui_key(&ui, &tank, FISH_OK, time);
    assert(ui.screen == FISH_SOCIAL);
    fish_ui_key(&ui, &tank, FISH_HOLD, time);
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
        for (int i = 0; i < W * H; ++i) visible += full[i] != 0 && full[i] != 0x0841 && full[i] != 0x1082;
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

static void check_frame_cache(void)
{
    FishUI ui = fish_ui_init(FISH_EN);
    FishFrame *frame = fish_frame_create();
    assert(frame);
    Tank tank = {.count=FISH_MAX};
    for (int i=0;i<tank.count;++i) {
        fish_generate_design(&tank.items[i], 100+i, i%FISH_SPECIES);
        tank.items[i].genome[4] = i%FISH_COLORWAY_COUNT;
    }
    for (int panel=0;panel<fish_panel_count();++panel) {
        FishPanel p=fish_panel(panel);
        for (int i=0;i<6;++i) {
            double now=7+i/5.0;
            ui.clock.night = i%2;
            FishPassage move = {.index=1, .side=1, .center=7.5, .row=.5, .start=6, .start_y=-1};
            const FishPassage *passage = i%3 ? &move : NULL;
            ui.frame = NULL;
            fish_ui_render_passage(&ui,&tank,p.width,p.height,0,p.height,now,now,98,"test",passage,full);
            ui.frame = frame;
            int band = i%2 ? 13 : 64;
            for (int y=0;y<p.height;y+=band) {
                int rows = p.height-y < band ? p.height-y : band;
                fish_ui_render_passage(&ui,&tank,p.width,p.height,y,rows,now,now,98,"test",passage,stripes+y*p.width);
            }
            assert(!memcmp(full,stripes,p.width*p.height*sizeof(*full)));
        }
    }
    free(frame);
}

static void check_life(void)
{
    Tank tank;
    fish_demo(&tank);
    FishUI ui = fish_ui_init(FISH_RU);
    ui.clock.hour = 488888;
    ui.screen = FISH_ACTIONS;
    ui.action = 3;
    fish_ui_key(&ui,&tank,FISH_OK,2);
    assert(ui.screen == FISH_BREED && ui.partner == 1);
    fish_ui_key(&ui,&tank,FISH_RIGHT,3);
    assert(ui.partner == 2);
    assert(fish_ui_key(&ui,&tank,FISH_OK,4) == FISH_UI_SAVE_TANK);
    assert(tank.count == 7 && ui.fish == 6);
    Fish *child = &tank.items[6];
    assert(fish_growth(child,ui.clock.hour)==40 && fish_growth(child,ui.clock.hour+24)==70);
    assert(fish_growth(child,ui.clock.hour+48)==100 && fish_growth(&tank.items[0],ui.clock.hour)==100);
    assert(child->genome[1]==0 || child->genome[1]==2);
    assert((child->genome[5]&3)==(tank.items[0].genome[5]&3));
    char text[FISH_SNAPSHOT_CAP];
    fish_encode(&tank,text);
    assert(fish_decode(text,&tank) && fish_growth(child,ui.clock.hour)==40);
    ui.screen = FISH_FISHING;
    ui.fishing = (Fishing){.phase=CAST_REEL,.x=.5,.last=1,.since=1,.duration=1,.turn=3,.fish=*child,.decor=-1};
    fish_ui_tick(&ui,2);
    assert(ui.fishing.record);
    ui.cursor = 1;
    fish_ui_key(&ui,&tank,FISH_OK,3);
    assert(ui.fishing.phase == CAST_RELEASED && tank.count==7);
    FishBook copy = {0};
    fish_book_merge(&copy,&ui.book);
    assert(copy.grams[child->genome[1]] == fish_mass(child));
    ui.fishing.rng = 121;
    unsigned seen = 0;
    for (int night=0;night<2;++night) {
        ui.clock.night = night;
        for (int i=0;i<20000;++i) {
            ui.fishing.phase=CAST_AIM;
            fish_ui_key(&ui,&tank,FISH_OK,10+i);
            Fishing *f = &ui.fishing;
            assert(f->odds > 0 && f->window > .5);
            if (f->decor<0) {
                int k=f->fish.genome[1];
                assert(k<FISH_SPECIES && (k<FISH_LEGEND || k==FISH_LEGEND+night));
                seen |= 1u << k;
            }
        }
    }
    assert(seen==(1u<<FISH_SPECIES)-1);
    for (int mode=0;mode<10;++mode) {
        ui.screen=mode<2 ? FISH_AQUARIUM : mode<4 ? FISH_BOOK : mode==4 ? FISH_BREED : FISH_FISHING;
        ui.clock.night=mode%2;
        ui.cursor = mode==2 ? 0 : 23;
        ui.alternate = mode%2;
        ui.fishing.phase = CAST_AIM;
        ui.fishing.weather=mode%4;
        for (int i=0;i<fish_panel_count();++i) {
            FishPanel p=fish_panel(i);
            int w=p.width,h=p.height;
            fish_ui_render(&ui,&tank,w,h,0,h,20,20,100,"test",full);
            for (int y=0;y<h;y+=13)
                fish_ui_render(&ui,&tank,w,h,y,h-y<13?h-y:13,20,20,100,"test",stripes+y*w);
            assert(!memcmp(full,stripes,w*h*sizeof(*full)));
        }
    }
}

static void check_social(void)
{
    FishUI ui = fish_ui_init(FISH_RU);
    FishSocial social = {0};
    Tank tank;
    fish_demo(&tank);
    ui.screen = FISH_SOCIAL;
    ui.social = &social;
    assert(fish_ui_key(&ui, &tank, FISH_OK, 1) == FISH_UI_CREATE);
    fish_ui_key(&ui, &tank, FISH_RIGHT, 1);
    assert(fish_ui_key(&ui, &tank, FISH_OK, 1) == FISH_UI_JOIN);
    social.active = true;
    social.friends = SOCIAL_FRIENDS;
    for (int i = 0; i <= SOCIAL_FRIENDS; ++i) fish_generate(&social.avatar[i], i + 1);
    assert(fish_ui_key(&ui, &tank, FISH_OK, 1) == FISH_UI_INVITE);
    ui.cursor = 0;
    fish_ui_key(&ui,&tank,FISH_LEFT,1);
    fish_ui_key(&ui,&tank,FISH_OK,1);
    assert(ui.editor.active && ui.editor.russian);
    fish_ui_key(&ui,&tank,FISH_OK,1);
    for (int i=0;i<3;i++) fish_ui_key(&ui,&tank,FISH_LEFT,1);
    fish_ui_key(&ui,&tank,FISH_OK,1);
    assert(!strcmp(ui.editor.text,"Ё"));
    for (int i=0;i<15;i++) {
        fish_ui_key(&ui,&tank,FISH_OK,1);
        fish_ui_key(&ui,&tank,FISH_OK,1);
    }
    assert(strlen(ui.editor.text)==NICK_BYTES-1 && fish_nick_valid(ui.editor.text));
    fish_ui_key(&ui,&tank,FISH_LEFT,1);
    fish_ui_key(&ui,&tank,FISH_LEFT,1);
    fish_ui_key(&ui,&tank,FISH_OK,1);
    assert(strlen(ui.editor.text)==NICK_BYTES-3);
    fish_ui_key(&ui,&tank,FISH_RIGHT,1);
    assert(fish_ui_key(&ui,&tank,FISH_OK,1)==FISH_UI_RENAME);
    fish_ui_key(&ui,&tank,FISH_HOLD,1);
    assert(!ui.editor.active && !social.nick[0][0]);
    ui.cursor=1;
    social.prompt = true;
    assert(fish_ui_key(&ui, &tank, FISH_OK, 1) == FISH_UI_DECLINE);
    fish_ui_key(&ui, &tank, FISH_LEFT, 1);
    assert(fish_ui_key(&ui, &tank, FISH_OK, 1) == FISH_UI_ACCEPT);
    social.prompt = false;
    fish_ui_key(&ui, &tank, FISH_RIGHT, 1);
    fish_ui_key(&ui, &tank, FISH_OK, 1);
    assert(ui.alternate && ui.social_owner == 1);
    social.catalogs[0] = (FishCatalog){.owner = 1, .count = 2, .fish = {tank.items[0], tank.items[1]}};
    fish_ui_key(&ui, &tank, FISH_RIGHT, 1);
    assert(ui.social_index == 1);
    social.visitor = social.avatar[1];
    social.nearby[1] = true;
    ui.alternate = false;
    ui.cursor = social.friends+2;
    assert(fish_ui_key(&ui,&tank,FISH_OK,2)==FISH_UI_SEARCH);
    social.search = (FishSearch){.active=true,.available=true,.count=2};
    fish_ui_key(&ui,&tank,FISH_RIGHT,2);
    assert(social.search.index==1 && fish_ui_key(&ui,&tank,FISH_OK,2)==FISH_UI_SELECT_PEER);
    social.search.review = true;
    assert(fish_ui_key(&ui,&tank,FISH_OK,2)==FISH_UI_CONFIRM_PEER);
    assert(fish_ui_key(&ui,&tank,FISH_HOLD,2)==FISH_UI_END_SEARCH);
    social.search.avatar[1]=social.avatar[1];
    for (int state = 0; state < 10; state++) {
        social.search.active = state>=6;
        social.search.count = state==6 ? 0 : 2;
        social.search.review = state>=8;
        social.search.confirmed = state==9;
        ui.editor.active = state == 5;
        ui.alternate = state == 0;
        social.prompt = state == 2 || state == 4;
        social.invite = state == 4;
        social.waiting = state == 3;
        for (int p = 0; p < fish_panel_count(); ++p) {
            FishPanel panel = fish_panel(p);
            int w = panel.width, h = panel.height;
            fish_ui_render(&ui, &tank, w, h, 0, h, 2, 2, 100, "test", full);
            if (social.prompt) ui.screen = FISH_AQUARIUM;
            for (int y = 0; y < h; y += 7)
                fish_ui_render(&ui, &tank, w, h, y, h - y < 7 ? h - y : 7, 2, 2, 100, "test", stripes + y*w);
            ui.screen = FISH_SOCIAL;
            assert(!memcmp(full, stripes, w*h*sizeof(*full)));
        }
    }
}

static void check_readers(void)
{
    FishReaders tools = {0};
    FishUI ui = fish_ui_init(FISH_EN);
    Tank tank;
    fish_demo(&tank);
    tools.snapshot = tank;
    fish_encode(&tank, tools.raw);
    ui.readers = &tools;
    ui.config_ready = true;
    const FishScreen order[] = {FISH_SERIAL, FISH_FLASH, FISH_DEVICE, FISH_SETTINGS, FISH_SOCIAL, FISH_COLLECTION, FISH_DECOR, FISH_BOOK, FISH_FISHING};
    fish_ui_key(&ui, &tank, FISH_HOLD, 1);
    for (int i = 0; i < 9; ++i) {
        fish_ui_key(&ui, &tank, FISH_OK, 1);
        assert(ui.screen == order[i]);
        if (i == 5) fish_ui_key(&ui, &tank, FISH_HOLD, 1); // Collection backs out to the aquarium.
        fish_ui_key(&ui, &tank, FISH_HOLD, 1);
        assert(ui.screen == FISH_HOME);
        fish_ui_key(&ui, &tank, FISH_RIGHT, 1);
    }
    fish_ui_log(&ui, true, "WIFI ADD home|sensitive");
    fish_ui_log(&ui, false, "WIFI SAVED 1 1234 5678");
    fish_ui_log(&ui, true, "RADIO_LINK LEFT 50 000000000001 secret");
    assert(!strcmp(tools.log[0], "< WIFI HIDDEN"));
    assert(!strcmp(tools.log[1], "> WIFI HIDDEN"));
    assert(!strcmp(tools.log[2], "< RADIO LINK HIDDE"));
    for (int i = 0; i < 80; ++i) fish_ui_log(&ui, true, "GET");
    assert(tools.count == FISH_LOG_ROWS);
    fish_ui_key(&ui, &tank, FISH_OK, 2);
    assert(ui.screen == FISH_SERIAL && ui.cursor == FISH_LOG_ROWS - 1);
    fish_ui_key(&ui, &tank, FISH_OK, 2);
    int paused = tools.head;
    fish_ui_log(&ui, false, "test");
    assert(tools.head == paused);
    fish_ui_key(&ui, &tank, FISH_OK, 2);
    fish_ui_log(&ui, false, "test");
    assert(tools.head != paused);
    for (int view = 0; view < 5; ++view) {
        ui.screen = view == 0 ? FISH_SERIAL : view < 3 ? FISH_FLASH : view == 3 ? FISH_SETTINGS : FISH_DEVICE;
        ui.cursor = 0;
        ui.alternate = view == 2;
        for (int n = 0; n < 3; ++n) {
            if (n == 1) fish_ui_key(&ui, &tank, FISH_RIGHT, 3);
            if (n == 2) for (int i = 0; i < 80; ++i) fish_ui_key(&ui, &tank, FISH_RIGHT, 3);
            for (int panel = 0; panel < 3; ++panel) {
                FishPanel f = fish_panel(panel);
                fish_ui_render(&ui, &tank, f.width, f.height, 0, f.height, 4, 4, 100, "0.9.0-dev", full);
                for (int y = 0; y < f.height; y += 17)
                    fish_ui_render(&ui, &tank, f.width, f.height, y, f.height - y < 17 ? f.height - y : 17,
                                   4, 4, 100, "0.9.0-dev", stripes + y * f.width);
                assert(!memcmp(full, stripes, f.width * f.height * sizeof(*full)));
            }
        }
        if (view >= 3) assert(fish_ui_key(&ui, &tank, FISH_OK, 4) == FISH_UI_NAVIGATION);
    }
    assert(ui.language == FISH_EN);
    ui.screen = FISH_FLASH;
    ui.cursor = 2;
    fish_ui_key(&ui, &tank, FISH_OK, 4);
    assert(ui.alternate && ui.cursor == 0);
    assert(!memcmp(&tools.snapshot, &tank, sizeof(tank)));
}

static void check_catch_cards(void)
{
    static const struct { uint32_t odds; uint16_t color; } cases[] = {
        {600000,0xbdf7}, {599999,0x674e}, {250000,0x674e}, {249999,0x5d5f},
        {100000,0x5d5f}, {99999,0xc47f}, {20000,0xc47f}, {19999,0xfe87},
        {5000,0xfe87}, {4999,0xfaeb}, {40,0xfaeb}
    };
    Tank tank = {0};
    for (int p = 0; p < fish_panel_count(); ++p) {
        FishPanel panel = fish_panel(p);
        int w = panel.width, h = panel.height;
        for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); ++i) {
            FishUI ui = fish_ui_init(i % 2 ? FISH_EN : FISH_RU);
            ui.screen = FISH_FISHING;
            ui.fishing = (Fishing){.phase=CAST_LANDED, .decor=-1, .odds=cases[i].odds};
            fish_generate_design(&ui.fishing.fish, 100+i, 21); // Sea star, long Russian label.
            fish_ui_render(&ui,&tank,w,h,0,h,1,1,100,"",full);
            int border = 0;
            for (int x = 0; x < w; ++x)
                if (full[(h-98)*w+x] == cases[i].color) ++border;
            assert(border > 20);
            for (int y=0; y<h; y+=16)
                fish_ui_render(&ui,&tank,w,h,y,h-y<16 ? h-y : 16,1,1,100,"",stripes+y*w);
            assert(!memcmp(full,stripes,w*h*sizeof(*full)));
        }
    }
}

static void check_fishing(void)
{
    Tank tank = {0}, loaded;
    FishUI ui = fish_ui_init(FISH_EN);
    ui.fishing.rng = 1;
    Fishing *f = &ui.fishing;
    char data[FISH_SNAPSHOT_CAP];
    fish_encode(&tank, data);
    assert(fish_decode(data, &loaded) && !memcmp(&tank, &loaded, sizeof(tank)));
    fish_ui_key(&ui, &tank, FISH_HOLD, 0);
    fish_ui_key(&ui, &tank, FISH_OK, 1);
    assert(ui.screen == FISH_FISHING && f->phase == CAST_AIM);
    fish_ui_key(&ui, &tank, FISH_LEFT, 1);
    assert(f->x < 0.5);
    fish_ui_key(&ui, &tank, FISH_RIGHT, 1);
    fish_ui_key(&ui, &tank, FISH_OK, 1);
    assert(f->phase == CAST_WAIT && f->decor < 0);
    fish_ui_render(&ui, &tank, 240, 240, 0, 240, 2, 0, 100, "", full);
    fish_ui_render(&ui, &tank, 240, 240, 0, 240, 2.2, 0, 100, "", stripes);
    assert(memcmp(full, stripes, 240 * 60 * sizeof(*full)));
    fish_ui_key(&ui, &tank, FISH_OK, 2);
    assert(f->phase == CAST_RETRACT);
    fish_ui_tick(&ui, 3);
    assert(f->phase == CAST_AIM);
    fish_ui_key(&ui, &tank, FISH_OK, 3);
    fish_ui_tick(&ui, 11);
    assert(f->phase == CAST_MISSED);
    double now = 12;
    int seen = 0;
    for (int attempt = 0; attempt < 100 && seen != 3; ++attempt) {
        if (f->phase != CAST_AIM) fish_ui_key(&ui, &tank, FISH_OK, now);
        fish_ui_key(&ui, &tank, FISH_OK, now);
        now = f->bite + 0.2;
        fish_ui_key(&ui, &tank, FISH_OK, now);
        assert(f->phase == CAST_REEL);
        FishUI hooked = ui;
        fish_ui_key(&ui, &tank, FISH_HOLD, now);
        assert(f->phase == CAST_RELEASED);
        ui = hooked;
        if (f->decor < 0) {
            FishKey counter = f->direction > 0 ? FISH_LEFT : FISH_RIGHT;
            for (int i = 0; i < 12; ++i) fish_ui_key(&ui, &tank, counter, now);
            assert(f->phase == CAST_REEL && f->x == hooked.fishing.x);
            fish_ui_tick(&ui, now + 0.1);
            assert(fabs(f->x - hooked.fishing.x + f->direction * 0.038) < 1e-5);
            fish_ui_tick(&ui, now + 0.3);
            assert(f->pull_until < f->last);
            ui = hooked;
            f->turn = now + 0.1;
            fish_ui_key(&ui, &tank, counter, now);
            FishUI delayed = ui;
            fish_ui_tick(&ui, now + 0.1);
            float at_turn = f->x;
            for (int i = 1; i <= 30; ++i)
                fish_ui_key(&ui, &tank, counter, now + 0.1 + i * 0.01);
            fish_ui_tick(&delayed, now + 0.4);
            assert(f->direction == -hooked.fishing.direction && f->pull_until <= now + 0.1);
            assert(fabs(f->x - delayed.fishing.x) < 1e-5);
            assert(fabs(f->x - at_turn - f->direction * f->speed * 0.18) < 1e-5);
            fish_ui_key(&ui, &tank, counter == FISH_LEFT ? FISH_RIGHT : FISH_LEFT, now + 0.41);
            assert(f->pull_until > now + 0.60);
            // Even a delayed frame must detect a crossing before the tug expires.
            f->x = f->direction > 0 ? 0.04 : 0.96;
            fish_ui_tick(&ui, now + 0.85);
            assert(f->phase == CAST_BROKEN);
            ui = hooked;
        }
        Tank before = tank;
        while (f->phase == CAST_REEL) {
            now += 0.06;
            fish_ui_tick(&ui, now);
            if (f->phase == CAST_REEL && f->decor < 0 && (f->x < 0.4 || f->x > 0.6))
                fish_ui_key(&ui, &tank, f->x < 0.4 ? FISH_RIGHT : FISH_LEFT, now);
        }
        assert(f->phase == CAST_LANDED && !memcmp(&tank, &before, sizeof(tank)));
        for (int p = 0; p < 3; ++p) {
            FishPanel panel = fish_panel(p);
            int w = panel.width, h = panel.height;
            fish_ui_render(&ui, &tank, w, h, 0, h, now, 0, 100, "", full);
            for (int y = 0; y < h; y += 9)
                fish_ui_render(&ui, &tank, w, h, y, h-y < 9 ? h-y : 9, now, 0, 100, "", stripes + y*w);
            assert(!memcmp(full, stripes, w*h*sizeof(*full)));
        }
        FishUI card = ui;
        fish_ui_key(&ui, &tank, FISH_RIGHT, now);
        assert(fish_ui_key(&ui, &tank, FISH_OK, now) == FISH_UI_NAVIGATION);
        assert(f->phase == CAST_RELEASED && !memcmp(&tank, &before, sizeof(tank)));
        ui = card;
        int kind = f->decor;
        assert(fish_ui_key(&ui, &tank, FISH_OK, now) == FISH_UI_SAVE_TANK);
        if (kind < 0) { assert(tank.count == before.count + 1); seen |= 1; }
        else { assert(tank.owned[kind] == before.owned[kind] + 1); seen |= 2; }
        assert(f->phase == CAST_AIM);
    }
    assert(seen == 3);
    assert(decor_set_total(&tank, DECOR_CRYSTAL, 99));
    assert(!decor_set_total(&tank, DECOR_CRYSTAL, 100));
    tank.slots[0] = DECOR_CRYSTAL + 1;
    fish_encode(&tank, data);
    assert(strstr(data, ":d3") && fish_decode(data, &loaded));
    assert(!memcmp(&tank, &loaded, sizeof(tank)));
}

int main(void)
{
    check_catch_cards();
    check_fishing();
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

    // Tiles must preserve transparent water, their ink palettes, and odd DMA band boundaries.
    for (int kind = 0; kind < DECOR_KINDS; ++kind) {
        enum { W = 20, H = 16 };
        memset(full, 0, W * H * sizeof(*full));
        memset(stripes, 0, W * H * sizeof(*stripes));
        decor_draw(kind, W, 0, H, 2, H - 1, 16, H, 1, full);
        for (int y = 0; y < H; y += 3)
            decor_draw(kind, W, y, y + 3 <= H ? 3 : H - y, 2, H - 1, 16, H, 1, stripes + W * y);
        assert(!memcmp(full, stripes, W * H * sizeof(*full)));
        uint16_t colors[4] = {0};
        int count = 0, filled = 0;
        for (int i = 0; i < W * H; ++i) {
            if (!full[i]) continue;
            assert(i % W >= 2 && i % W < 18);
            ++filled;
            int k = 0;
            while (k < count && colors[k] != full[i]) ++k;
            if (k == count) {
                assert(count < 4);
                colors[count++] = full[i];
            }
        }
        assert(count == (kind == DECOR_TALL_KELP ? 3 : 4) && filled >= 40 && filled < 256);
    }

    // Check that the kelp moves while its attachment point stays fixed.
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
    uint64_t fingerprints[FISH_SPECIES * FISH_VARIANT_COUNT] = {0};
    int distinct = 0;
    Tank lone = {.count = 1, .items = {tank.items[0]}};
    uint8_t *g = lone.items[0].genome;
    g[0] = 2;
    g[2] = 52;
    g[3] = 24;
    g[4] = 0;
    g[1] = 2;  // The solid body hides the water behind the anglerfish.
    g[5] = 0;
    fish_thumbnail(&lone, 80, 48, full);
    assert(full[24 * 80 + 40] != 0);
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
    check_finishes(lone);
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
    check_readers();
    check_life();
    check_frame_cache();
    check_social();
    printf("%d distinct fish designs, palette, genome, swim animation, and menu checks passed\n", distinct);
}
