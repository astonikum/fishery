// The high variant bit marks offspring. The last three seed bytes store
// birth hour so growth survives transport without changing packet size.
int fish_growth(const Fish *fish, uint32_t hour)
{
    const uint8_t *g = fish->genome;
    if (g[0] != 2 || !(g[5] & 128)) return 100;
    uint32_t born = (g[9] << 16) | (g[10] << 8) | g[11];
    return 40 + (hour <= born ? 0 : hour - born >= 48 ? 60 : (hour - born) * 60 / 48);
}

bool fish_sleeping(const Fish *fish, FishClock clock)
{
    int kind = fish->genome[1];
    if (fish->genome[0] == 2 && (kind == 2 || kind == 6 || kind == 20 || kind == 23)) return false;
    return clock.night && (clock.hour + fish->genome[11]) % 3 != 0;
}

int fish_mass(const Fish *fish)
{
    int d = fish->genome[3];
    return fish->genome[2] * d * d / 12;
}

void fish_discover(FishBook *book, const Fish *fish, bool caught)
{
    if (fish->genome[0] != 2 || !fish_valid(fish)) return;
    int k = fish->genome[1];
    book->colors[k] |= 1u << fish->genome[4];
    if (caught && fish_mass(fish) > book->grams[k]) book->grams[k] = fish_mass(fish);
}

void fish_book_merge(FishBook *book, const FishBook *other)
{
    for (int i = 0; i < FISH_SPECIES; ++i) {
        book->colors[i] |= other->colors[i];
        if (other->grams[i] > book->grams[i]) book->grams[i] = other->grams[i];
    }
}

static bool mature(const Fish *fish, uint32_t hour)
{
    return fish->genome[0] == 2 && fish_growth(fish, hour) == 100;
}

static int partner_for(const Tank *tank, int parent, int current, int step, uint32_t hour)
{
    for (int n = 0; n < tank->count; ++n) {
        current = (current + step + tank->count) % tank->count;
        if (current != parent && mature(&tank->items[current], hour)) return current;
    }
    return -1;
}

static FishUIChange breed(FishUI *ui, Tank *tank, double now)
{
    if (ui->fish >= tank->count || ui->partner < 0 || ui->partner >= tank->count ||
        ui->partner == ui->fish || tank->count >= FISH_MAX) return FISH_UI_NAVIGATION;
    Fish *a = &tank->items[ui->fish], *b = &tank->items[ui->partner];
    if (!mature(a, ui->clock.hour) || !mature(b, ui->clock.hour)) return FISH_UI_NAVIGATION;
    Fishing *rng = &ui->fishing;
    if (!rng->rng) rng->rng = (uint32_t)(uint64_t)(now * 1000000) | 1;
    Fish child;
    int species = (roll(rng, 2) ? a : b)->genome[1];
    fish_generate_design(&child, roll(rng, UINT32_MAX), species);
    uint8_t *g = child.genome;
    g[2] = (a->genome[2] + b->genome[2]) / 2;
    g[3] = (a->genome[3] + b->genome[3]) / 2;
    g[4] = (roll(rng, 2) ? a : b)->genome[4];
    g[5] = 128 | (a->genome[5] & 3) | (b->genome[5] & 60);
    if (!roll(rng, 16)) g[5] ^= 32;
    g[9] = ui->clock.hour >> 16;
    g[10] = ui->clock.hour >> 8;
    g[11] = ui->clock.hour;
    for (int i = 0; i < tank->count; ++i)
        if (!memcmp(tank->items[i].genome, g, FISH_GENOME)) { ++g[8]; i = -1; }
    ui->fish = tank->count;
    tank->items[tank->count++] = child;
    enter(ui, FISH_COLLECTION, now);
    return FISH_UI_SAVE_TANK;
}
