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

static void cast(Fishing *f, double now, bool night)
{
    // One in five bites yields an object. Each row follows the corresponding
    // design, finish or inventory order. Odds are stored in millionths of 1%.
    static const uint16_t decor[DECOR_KINDS] = {250,245,245,75,60,260,235,215,250,10,75,80};
    uint16_t species[FISH_SPECIES] = {135,68,4,104,35,78,26,72,72,42,49,32,18,15,28,8,
        28,21,32,18,night ? 86 : 36,61,night ? 0 : 1,night ? 1 : 0};
    int total = 0;
    for (int i = 0; i < FISH_SPECIES; ++i) total += species[i];
    f->night = night;
    f->record = false;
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
        int kind = weighted(f, species, FISH_SPECIES, total);
        int color = weighted(f, paint, FISH_COLORWAY_COUNT, 10000);
        fish_generate_design(&f->fish, roll(f, UINT32_MAX), kind);
        f->fish.genome[4] = color;
        f->odds = (8000u * species[kind] * paint[color] + total / 2) / total;
        f->difficulty = logf(1764000.0f / f->odds) / logf(1764000.0f / 160);
    }
    if (f->decor < 0 && f->fish.genome[1] >= FISH_LEGEND) f->difficulty = 1.12f;
    if (f->decor < 0 && f->weather == 2) f->difficulty += 0.06f;
    f->window = 1.45 - 0.65 * f->difficulty;
    f->direction = roll(f, 2) ? 1 : -1;
    f->duration = f->decor >= 0 ? 2.3 : 5.2 + 7.8 * f->difficulty;
}

static void change_pull(Fishing *f, double now)
{
    f->pull_until = f->run_start = now;
    f->turn = now + 1.45 + roll(f, 901) * 0.001 - 0.45 * f->difficulty;
    f->speed = (0.32 + f->difficulty * 0.34) * (0.93 + roll(f, 16) * 0.01);
}

// Integral of the fish's speed multiplier during a new run. This gives
// the same displacement even when one slow frame spans the whole ramp.
static double run_time(double age)
{
    const double ramp = 0.24;
    return age < ramp ? age * age / (2 * ramp) : age - ramp / 2;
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
    if (f->phase == CAST_AIM) f->weather = (ui->clock.hour + (uint32_t)(now/300)) % 4;
    if (f->phase == CAST_WAIT && now >= f->bite) f->phase = CAST_BITE;
    if (f->phase == CAST_BITE && now >= f->bite + f->window)
        finish_cast(f, CAST_MISSED, now);
    if (f->phase == CAST_REEL) {
        double end = f->since + f->duration;
        // Split delayed frames at direction changes, including edge crossings.
        while (f->decor < 0 && f->last < now && f->last < end) {
            double until = fmin(end, fmin(now, f->turn));
            if (f->last < f->pull_until) {
                until = fmin(until, f->pull_until);
                f->x -= f->direction * 0.38 * (until - f->last);
            } else {
                double dt = run_time(until - f->run_start) - run_time(f->last - f->run_start);
                f->x += f->direction * f->speed * dt;
            }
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
            if (f->decor < 0) {
                f->record = fish_mass(&f->fish) > ui->book.grams[f->fish.genome[1]];
                fish_discover(&ui->book, &f->fish, true);
            }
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
        else if (f->phase == CAST_REEL && f->decor < 0 && step == -f->direction) {
            // Refresh a single tug. A batch of late taps cannot queue movement
            // or push in the fish's new direction after a turn.
            f->pull_until = now + 0.20;
        }
        return;
    }
    switch (f->phase) {
        case CAST_LANDED: finish_cast(f, CAST_RELEASED, now); break;
        case CAST_AIM: cast(f, now, ui->clock.night); break;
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
