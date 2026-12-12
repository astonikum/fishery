// The simulation runs once per frame, independently of display size and DMA bands.
static uint32_t roll(Fishing *f, uint32_t limit)
{
    uint32_t x = f->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    f->rng = x;
    return (uint32_t)(((uint64_t)x * limit) >> 32);
}

static void aim(Fishing *f, double now)
{
    if (!f->rng) f->rng = (uint32_t)((uint64_t)(now * 1000000) ^ 0x7f4a7c15u) | 1;
    f->phase = CAST_AIM;
    f->x = 0.5;
    f->depth = 0.22 + roll(f, 51) / 100.0;
    f->since = now;
}

static int weighted(Fishing *f, const uint16_t *weights, int count, int total)
{
    int n = (int)roll(f, total);
    for (int i = 0; i < count; ++i) {
        n -= weights[i];
        if (n < 0) return i;
    }
    return count - 1;
}

static void cast(Fishing *f, double now)
{
    // One in five bites yields an object. Each row follows the corresponding
    // design, finish or inventory order. Odds are stored in millionths of 1%.
    static const uint16_t decor[DECOR_KINDS] = {250,245,245,75,60,260,235,215,250,10,75,80};
    static const uint16_t species[] = {180,90,4,125,45,95,36,95,90,50,62,43,22,18,35,10};
    static const uint16_t paint[FISH_COLORWAY_COUNT] = {
        1225,1225,1225,1225,1225,1225,1225,1225, 16,45,46,43,35,10,5
    };
    f->phase = CAST_WAIT;
    f->since = now;
    f->bite = now + 2.4 + roll(f, 3201) * 0.001;
    f->decor = -1;
    if (roll(f, 5) == 0) {
        f->decor = weighted(f, decor, DECOR_KINDS, 2000);
        f->odds = decor[f->decor] * 10000u;
        f->difficulty = 0;
    } else {
        int kind = weighted(f, species, sizeof(species) / sizeof(*species), 1000);
        int color = weighted(f, paint, FISH_COLORWAY_COUNT, 10000);
        fish_generate_design(&f->fish, roll(f, UINT32_MAX), kind);
        f->fish.genome[4] = color;
        f->odds = 8u * species[kind] * paint[color];
        f->difficulty = logf(1764000.0f / f->odds) / logf(1764000.0f / 160);
    }
    f->window = 1.45 - 0.65 * f->difficulty;
    f->direction = roll(f, 2) ? 1 : -1;
    f->duration = f->decor >= 0 ? 2.3 : 5.2 + 7.8 * f->difficulty;
}

static void change_pull(Fishing *f, double now)
{
    f->turn = now + 1.45 + roll(f, 901) * 0.001 - 0.45 * f->difficulty;
    f->speed = (0.32 + f->difficulty * 0.34) * (0.93 + roll(f, 16) * 0.01);
}

static void finish_cast(Fishing *f, CastPhase phase, double now)
{
    f->phase = phase;
    f->since = now;
}

static FishUIChange land(FishUI *ui, Tank *tank, double now)
{
    Fishing *f = &ui->fishing;
    if (f->decor >= 0) {
        if (tank->owned[f->decor] >= DECOR_LIMIT) {
            finish_cast(f, CAST_FULL, now);
            return FISH_UI_NAVIGATION;
        }
        ++tank->owned[f->decor];
        ui->decor = f->decor;
    } else {
        if (tank->count >= FISH_MAX) {
            finish_cast(f, CAST_FULL, now);
            return FISH_UI_NAVIGATION;
        }
        for (int i = 0; i < tank->count; ++i)
            if (!memcmp(f->fish.genome, tank->items[i].genome, FISH_GENOME)) {
                finish_cast(f, CAST_RELEASED, now);
                return FISH_UI_NAVIGATION;
            }
        ui->fish = tank->count;
        tank->items[tank->count++] = f->fish;
    }
    aim(f, now);
    return FISH_UI_SAVE_TANK;
}

void fish_ui_tick(FishUI *ui, double now)
{
    if (ui->screen != FISH_FISHING) return;
    Fishing *f = &ui->fishing;
    if (f->phase == CAST_WAIT && now >= f->bite) f->phase = CAST_BITE;
    if (f->phase == CAST_BITE && now >= f->bite + f->window)
        finish_cast(f, CAST_MISSED, now);
    if (f->phase == CAST_REEL) {
        double end = f->since + f->duration;
        // Split delayed frames at direction changes, including edge crossings.
        while (f->decor < 0 && f->last < now && f->last < end) {
            double until = fmin(end, fmin(now, f->turn));
            f->x += f->direction * f->speed * (until - f->last);
            f->last = until;
            if (f->x <= 0.025 || f->x >= 0.975) {
                finish_cast(f, CAST_BROKEN, now);
                return;
            }
            if (until >= f->turn) {
                f->direction = -f->direction;
                change_pull(f, until);
            }
        }
        if (now >= end) {
            ui->cursor = 0;
            finish_cast(f, CAST_LANDED, now);
        }
    }
    if (f->phase == CAST_RETRACT && now > f->since + 0.45) aim(f, now);
}

static void fishing_key(FishUI *ui, FishKey key, double now)
{
    Fishing *f = &ui->fishing;
    if (key == FISH_HOLD) {
        if (f->phase == CAST_REEL || f->phase == CAST_LANDED) finish_cast(f, CAST_RELEASED, now);
        else enter(ui, FISH_HOME, now);
        return;
    }
    if (key != FISH_OK) {
        int step = key == FISH_LEFT ? -1 : 1;
        if (f->phase == CAST_LANDED) ui->cursor ^= 1;
        else if (f->phase == CAST_AIM) f->x = fmax(0.1, fmin(0.9, f->x + step * 0.05));
        else if (f->phase == CAST_REEL && f->decor < 0) {
            f->x += step * 0.135;
            if (f->x <= 0.025 || f->x >= 0.975) finish_cast(f, CAST_BROKEN, now);
        }
        return;
    }
    switch (f->phase) {
        case CAST_LANDED: finish_cast(f, CAST_RELEASED, now); break;
        case CAST_AIM: cast(f, now); break;
        case CAST_WAIT: finish_cast(f, CAST_RETRACT, now); break;
        case CAST_BITE:
            finish_cast(f, CAST_REEL, now);
            f->last = now;
            if (f->x < 0.25) f->direction = 1;
            if (f->x > 0.75) f->direction = -1;
            change_pull(f, now);
            break;
        case CAST_REEL: case CAST_RETRACT: break;
        default: aim(f, now); break;
    }
}
