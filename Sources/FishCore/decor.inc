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
    if ((unsigned)kind >= DECOR_KINDS || total > DECOR_LIMIT || total < decor_placed(tank, kind)) return false;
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
    static const int aspect[] = {270, 195, 220, 80, 105, 70, 115, 86, 460, 125, 92, 100};
    unsigned hash = mix(73u + kind * 257u + slot);
    int cell = width / DECOR_SLOTS;
    *w = cell * (85 + hash % 16) / 100;
    *h = *w * aspect[kind] * (91 + (hash >> 8) % 19) / 10000;
    *h = clamp(*h, 6, height / 2);
    *x = (2 * slot + 1) * width / (2 * DECOR_SLOTS) - *w / 2;
}

// The same tiles are sampled directly in the tank, menus and desktop editor.
// Dots preserve the water behind the sprite. Each tile has four local inks.
static const char decor_tiles[DECOR_KINDS][16][17] = {
    { // Ribbon kelp
        "........h.......",
        ".......hl.......",
        "......hlm.......",
        "..h...hlm.......",
        "..lh...lm.......",
        "..mlh..mlm...h..",
        "...mlh..mlm.hl..",
        "...mlm..hlm.hl..",
        "..hlm...hlm.lm..",
        "..hlm..hlm.lm...",
        "...lm..lm.hlm...",
        "...mlm.lm.lm....",
        "....mlmlmlm.....",
        ".....mlmlm......",
        "...kmmmlmmk.....",
        "..mmmkkkkmmm....",
    },
    { // Golden kelp
        ".......hh.......",
        "......hllm......",
        "......hlmm......",
        ".......mm...hh..",
        "..hh...m...hllm.",
        ".hllm..m..hllmm.",
        ".hlmm..mh.mmm...",
        "..mmm.hllmm.....",
        "....mmhlmm..hh..",
        ".hh..mmmmm.hllm.",
        ".hllm.m.mmhllmm.",
        "..hlmm.m.mmmm...",
        "...mmmmmlm......",
        ".....mmmlm......",
        "....kmmmllmk....",
        "...mmkkkkkkmm...",
    },
    { // Blue kelp
        ".........h......",
        "....h...hl......",
        "....lh..hlm.....",
        "....ml..hlm..h..",
        ".h..hlm.lm..hl..",
        ".lh..lm.lm..hl..",
        ".mlh.lm.lm.hlm..",
        "..lm.mlmml.hl...",
        "..ml..lmml.lm.h.",
        "...lh.lmmlml.hl.",
        "...mlm.lmlml.lm.",
        "....mlmlmmmlmlm.",
        ".....mmllmmlmm..",
        "......mmlmmm....",
        ".....mmmlmmk....",
        "...mmmkkkkmmm...",
    },
    { // Treasure chest
        "...kkkkkkkkkk...",
        "..khlhhhhhhllk..",
        ".khllmllllmlllk.",
        ".klmlmmmmmmmllk.",
        ".kllllllllllllk.",
        ".kkkkkkkkkkkkkk.",
        ".k..hh..hl.hh.k.",
        ".klhlhlhlhllhlk.",
        "khlllllllllllllk",
        "klmmmlhhhhllmmlk",
        "klmmmlhkkhlmmmlk",
        "klkkklhkkhlkkklk",
        "klmmmlhllhlmmmlk",
        "klmmmlmmmmlmmmlk",
        "kllllllllllllllk",
        ".kkkkkkkkkkkkkk.",
    },
    { // Skull
        ".....kkkkkk.....",
        "...kkhhhhhlkk...",
        "..khhhhhmllllk..",
        ".khhhhhhlmmllmk.",
        ".khhhhhhllmllmk.",
        ".khhhllllllllmk.",
        ".klkkkllllkkkmk.",
        ".kmkkkkllkkkkmk.",
        ".kmkkkkllkkkkmk.",
        ".kllkkllllkklmk.",
        "..klllmkkmllmk..",
        "...kmllkkllmk...",
        "....khllllmk....",
        "....khlklklk....",
        "....klmkmkmk....",
        ".....kkkkkk.....",
    },
    { // Rocks with a turquoise mineral seam
        "........kkk.....",
        ".......khhlk....",
        "......khhlllk...",
        ".....khlllmllk..",
        ".....klllmmlmk..",
        "....klllmmlmmmk.",
        "..kkkllmmmlmmmk.",
        ".khhlkmmmlmmmlk.",
        ".khlmlkmmhmmhlk.",
        "khllmmkmmmmhllmk",
        "kllmmmklmmllmmmk",
        "klmmmkhlkmlmmmmk",
        "kmmmkhlmlkmmmmmk",
        "kmmkllmmmkmmmkkk",
        ".kkkmmmmmmkkk...",
        "...kkkkkkk......",
    },
    { // Staghorn coral
        ".......hh.......",
        "....h..hl...h...",
        "...hlm.lm..hlm..",
        ".h.lm..lm..lm...",
        ".hlmlm.lm..lm.h.",
        ".lm.mlmlm.hlmlm.",
        "..lm.mlmm.lmlm..",
        "h.lm..mlm.lm..h.",
        "hlmlm..lm.hlmlm.",
        ".mlllm.lm.lmlm..",
        "...mllmlmlmm....",
        ".....mlmlm......",
        "......mlm.......",
        "......hlmm......",
        "....mllmlmm.....",
        "...mmkkkkmmm....",
    },
    { // Pearl shell
        "......hhhh......",
        "...hhhlmmlhhh...",
        "..hllhlmmlhllh..",
        ".hmlmlhllhlmlmh.",
        "hlmlmlhllhlmlmlh",
        "hllmlmhllhmlmllh",
        "hlmlmmhhhhmmlmlh",
        "khmmmhhhhhhlmmhk",
        "kmmmkhhhhhlkmmmk",
        ".kkkklhhhllkkkk.",
        "kllllkllllkllllk",
        ".khllmkkkkmllhk.",
        "..khlmlmlmlmhk..",
        "...kmlmlmlmlk...",
        "....kmmmmmmk....",
        ".....kkkkkk.....",
    },
    { // Tall kelp
        ".......hh.......",
        "......hllm......",
        ".....hllmm......",
        ".....hllmm......",
        "......hllmm.....",
        "......hlllmm....",
        ".....hllmlmm....",
        "....hllmlmm.....",
        "....hllmmm......",
        ".....hllmm......",
        "......hlmmm.....",
        ".......hlmmm....",
        "......hllmm.....",
        "......hlmm......",
        "......mlmm......",
        ".....mmllmm.....",
    },
    { // Crystal cluster
        "........h.......",
        ".......hhl......",
        "......hhllm.....",
        "......hlmlm..h..",
        "..h...hlmlm.hlm.",
        ".hhl..hlmlmhlmm.",
        ".hllm.hlmlhlmmk.",
        ".hlmlmhlmlhlmmk.",
        "..hlmlhlmlhlmk..",
        "..hlmlhlmlhlmk..",
        "...hlmhlmlhmk...",
        "...hlmhlmlhmk...",
        "..kkhmhlmlmkk...",
        ".kmmlmlmlmlmmk..",
        "kmmmkmmkkmmkmmk.",
        ".kkkkkkkkkkkkk..",
    },
    { // Amber with a trapped fern
        "......kkkk......",
        "....kkhhllkk....",
        "...khhhlllllk...",
        "..khhllllllmmk..",
        ".khhllllkllmmmk.",
        ".khlllklkllmmmk.",
        ".klllkklkkllmmk.",
        ".kllllkkkllmmmk.",
        ".klllklkllkmmmk.",
        ".kmllkkklkkmmmk.",
        "..kmlllkklmmmk..",
        "..kmmmlkllmmmk..",
        "...kkmmlmmmkk...",
        "....kkmmmmkk....",
        "......kkkk......",
        "................",
    },
    { // Ammonite
        ".....kkkkkk.....",
        "...kkhhlhhlkk...",
        "..khhlhlhlhhlk..",
        ".khllkkkkkllhlk.",
        ".khlkmmllmklhlk.",
        "kllkmhhhlmlkllmk",
        "khlklhkkhlmkhlmk",
        "kllklhkmhlmkllmk",
        "khlklhllhlmkhlmk",
        "klmlkmllmmkllmmk",
        ".klmlkkkkkllmmk.",
        ".kmmlllllllmmmk.",
        "..kkmmmmmmmmkk..",
        "....kkkkkkkmllk.",
        "..........kmmmk.",
        "...........kkk..",
    },
};

static const uint16_t decor_colors[][4] = {
    {0x0948,0x04ac,0x4f51,0xdfee}, {0x59e5,0xc3c4,0xfe44,0xfffc},
    {0x18b0,0x22db,0x1e7f,0xefff}, {0x40a5,0xb244,0xfe05,0xfffb},
    {0x1886,0x7bfa,0xff15,0xffff}, {0x18aa,0x4251,0x7c9a,0x67fe},
    {0x400c,0xc0ad,0xfb4c,0xff32}, {0x300c,0x9017,0xfc37,0xffff},
    {0x08a6,0x03eb,0x27d5,0xdfee}, {0x2010,0x885e,0x56ff,0xffff},
    {0x58a1,0xd245,0xfe26,0xfffa}, {0x39a9,0x8bcd,0xde55,0xffba},
};

void decor_draw(int kind, int width, int first, int rows, int x, int bottom, int w, int h,
                double seconds, uint16_t *pixels)
{
    if ((unsigned)kind >= DECOR_KINDS || w <= 0 || h <= 0 || bottom < first || bottom - h >= first + rows) return;
    float phase = (float)seconds * 1.65f + x * 0.13f;
    bool plant = kind < 3 || kind == DECOR_TALL_KELP;
    float sway = sinf(phase), curl = cosf(phase);
    int lid = (kind == 3 || kind == 7) ? (int)(1.5f * (1 + sinf(phase * 0.6f))) : 0;
    int top = bottom - h + 1;
    for (int y = top < first ? first : top; y <= bottom && y < first + rows; ++y) {
        int v = (2 * (y - top) + 1) * 8 / h;
        int offset = 0;
        if (plant || kind == 6) {
            float t = (bottom - y) / (float)h;
            offset = (int)roundf(w * t * (sway * t + curl * (1 - t)) * (plant ? 0.12f : 0.05f));
        }
        // Move only the hinged lid, keeping the lock and pearl stationary.
        if (kind == 3 && v < 8) {
            if (v < lid) continue;
            if (v < lid + 6) v -= lid;
        } else if (kind == 7 && v < 6) {
            if (v < lid) continue;
            v -= lid;
        }
        uint16_t *row = pixels + (y - first) * width;
        for (int col = 0; col < w; ++col) {
            int dst = x + col + offset;
            if (dst < x || dst >= x + w || dst < 0 || dst >= width) continue;
            int u = (2 * col + 1) * 8 / w;
            char ch = decor_tiles[kind][v][u];
            if (ch == '.') continue;
            int ink = ch == 'k' ? 0 : ch == 'm' ? 1 : ch == 'l' ? 2 : 3;
            if ((kind == 4 || kind == 5 || kind == DECOR_CRYSTAL) && ink == 2 && u + v == (int)(seconds * 7) % 38) ink = 3;
            row[dst] = decor_colors[kind][ink];
        }
    }
}
