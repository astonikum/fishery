// Fixed-width telemetry fits the 120-pixel logical display, including its scroll track.
static void settings_line(const FishUI *ui, int row, char out[64])
{
    const DeviceConfig *c = &ui->config;
    static const char *modes[] = {"PULLUP", "PULLDOWN", "LOW", "HIGH"};
    static const char *keys[] = {"LEFT", "OK", "RIGHT"};
    const char *on = word(ui, "ON", "ВКЛ"), *off = word(ui, "OFF", "ВЫКЛ");
    FishPanel panel = fish_panel(c->panel);
    switch (row) {
        case 0: case 1:
            snprintf(out, 64, "%s %s", (int)ui->language == row ? "*" : " ", row ? "РУССКИЙ" : "ENGLISH");
            break;
        case 2: strcpy(out, word(ui, "FLASH / READ ONLY", "FLASH / ЧТЕНИЕ")); break;
        case 3: strcpy(out, !ui->config_ready ? word(ui, "NO CONFIG", "НЕТ ДАННЫХ") :
                       ui->pending_restart ? word(ui, "RESTART REQUIRED", "НУЖЕН ПЕРЕЗАПУСК") :
                       word(ui, "IN USE", "АКТИВНО")); break;
        case 4: snprintf(out, 64, "LCD %dX%d", panel.width, panel.height); break;
        case 5: snprintf(out, 64, "SPI %u MHZ", c->spi_mhz); break;
        case 6: snprintf(out, 64, "X %u  Y %u", c->x_gap, c->y_gap); break;
        case 7: snprintf(out, 64, "CLK %d MOSI %d", c->lcd_pins[0], c->lcd_pins[1]); break;
        case 8: snprintf(out, 64, "CS %d DC %d", c->lcd_pins[2], c->lcd_pins[3]); break;
        case 9: snprintf(out, 64, "RST %d BL %d", c->lcd_pins[4], c->lcd_pins[5]); break;
        case 10: snprintf(out, 64, "SWAP XY %s", c->display_flags & LCD_SWAP ? on : off); break;
        case 11: snprintf(out, 64, "MIRROR X %u Y %u", !!(c->display_flags & LCD_MIRROR_X), !!(c->display_flags & LCD_MIRROR_Y)); break;
        case 12: snprintf(out, 64, "%s INVERT %s", c->display_flags & LCD_BGR ? "BGR" : "RGB", c->display_flags & LCD_INVERT ? on : off); break;
        case 13: snprintf(out, 64, "BL ACTIVE %s", c->display_flags & LCD_BL_LOW ? "LOW" : "HIGH"); break;
        case 14: case 15: case 16: {
            int k = row - 14;
            snprintf(out, 64, "%s %d %s", keys[k], c->key_pins[k], modes[(c->key_flags >> (2 * k)) & 3]);
            break;
        }
        case 17: snprintf(out, 64, "%s %s", word(ui, "BATTERY", "ЗАРЯД"), c->flags & CFG_BATTERY ? on : off); break;
        case 18: snprintf(out, 64, "%s %u%%", c->flags & CFG_BATTERY_FIXED ? "FIXED" : "FALLBACK", c->battery_value); break;
        case 19: snprintf(out, 64, "ADC GPIO %d", c->battery_pin); break;
        case 20:
            if (ui->last_battery < 0) strcpy(out, "LAST -");
            else snprintf(out, 64, "LAST %d%%", ui->last_battery);
            break;
        case 21:
            if (ui->networks < 0) strcpy(out, "WI-FI -");
            else snprintf(out, 64, "WI-FI %d/4", ui->networks);
            break;
    }
}

static void firmware_line(const FishUI *ui, int row, const char *version, char out[64])
{
    FishPanel panel = fish_panel(ui->active_panel);
    switch (row) {
        case 0: strcpy(out, update_label(ui)); break;
        case 1: snprintf(out, 64, "FW %.15s", version); break;
        case 2: snprintf(out, 64, "%s / %s", ui->virtual_device ? "QEMU" : "ESP32", ui->readers ? "DEV" : "STANDARD"); break;
        case 3: snprintf(out, 64, "IDF %.14s", ui->sdk ? ui->sdk : "-"); break;
        case 4: snprintf(out, 64, "BUILD %.11s", ui->build_date ? ui->build_date : "-"); break;
        case 5: snprintf(out, 64, "TIME %.8s", ui->build_time ? ui->build_time : "-"); break;
        case 6: snprintf(out, 64, "LCD %dX%d", panel.width, panel.height); break;
        case 7: snprintf(out, 64, "UART %d", ui->baud); break;
        case 8: snprintf(out, 64, "SLOT %.10s", ui->partition ? ui->partition : "-"); break;
        case 9: snprintf(out, 64, "APP 0X%06X", ui->app_address); break;
        case 10: snprintf(out, 64, "SLOT %u KB", ui->app_capacity / 1024); break;
        case 11: snprintf(out, 64, "NVS USED %d B", ui->flash_used); break;
        case 12: snprintf(out, 64, "NVS FREE %d B", ui->flash_free); break;
        case 13: strcpy(out, "UUID"); break;
        case 14: snprintf(out, 64, "%.18s", *ui->uuid ? ui->uuid : "-"); break;
        case 15: snprintf(out, 64, "%.18s", ui->uuid + 18); break;
    }
}

static void flash_card(MenuSurface s, const FishUI *ui, int height, double now)
{
    const Tank *tank = &ui->readers->snapshot;
    int count = line_count(ui), i = ui->cursor - 1, center = (s.width - 4) / 2;
    int mid = (height + 12) / 2;
    char line[48];
    if (i < 0) {
        snprintf(line, sizeof(line), "FISH1  %u B", (unsigned)strlen(ui->readers->raw));
        centered(s, center, mid - 20, line, 1, WHITE);
        snprintf(line, sizeof(line), "%s %d/%d", word(ui, "FISH", "РЫБЫ"), tank->count, FISH_MAX);
        centered(s, center, mid - 10, line, 1, SAND);
        int total = ui->flash_used + ui->flash_free;
        if (ui->flash_used >= 0 && total > 0) {
            rect(s, 6, mid, s.width - 16, 4, BORDER);
            if (ui->flash_used) rect(s, 6, mid, max_int(1, (s.width - 16) * ui->flash_used / total), 4, SAGE);
            snprintf(line, sizeof(line), "NVS %d/%d", ui->flash_used, total);
            centered(s, center, mid + 7, line, 1, MUTED);
        }
    } else {
        int top = 25, bottom = height - 25;
        rect(s,0,top,s.width-5,bottom-top,PANEL);
        if (i < tank->count) {
            const Fish *fish = &tank->items[i];
            centered(s, center, 15, fish_name(fish), 1, fish->favorite ? SAND : WHITE);
            int start = max_int(s.top, top), end = min_int(s.bottom, bottom);
            if (end > start) fish_draw_sprite(fish, s.width, start, end - start, center, (top+bottom)/2,
                min_int(105, (bottom - top) * 100 / 56), now, s.pixels + (start - s.top) * s.width);
            snprintf(line, sizeof(line), "%d/%d  %uX%u", i + 1, tank->count, fish->genome[2], fish->genome[3]);
        } else {
            int kind = i - tank->count, size = min_int(36, bottom - top);
            snprintf(line, sizeof(line), "%s %d", word(ui, "DECOR", "ДЕКОР"), kind + 1);
            centered(s, center, 15, line, 1, WHITE);
            decor_draw(kind, s.width, s.top, s.bottom - s.top, center - size / 2, (top+bottom+size)/2, size, size, now, s.pixels);
            snprintf(line, sizeof(line), "%s %d/%d", word(ui, "PLACED", "НА ДНЕ"), decor_placed(tank, kind), tank->owned[kind]);
        }
        centered(s, center, height - 21, line, 1, MUTED);
    }
    centered(s, center, height - 9, "OK / FISH1", 1, WHITE);
    scrollbar(s, height, true, ui->cursor, count, 1);
}

static void reader(MenuSurface s, const FishUI *ui, int height, const char *version, double now)
{
    int count = line_count(ui);
    bool serial = ui->screen == FISH_SERIAL, flash = ui->screen == FISH_FLASH;
    if (flash && count && !ui->alternate) {
        flash_card(s, ui, height, now);
        return;
    }
    int step = height >= 300 ? 18 : height >= 180 ? 15 : 12;
    int rows = (height - 14 - (serial || flash ? 11 : 0)) / step;
    int first = max_int(0, min_int(ui->cursor - rows / 2, count - rows));
    if (!count) centered(s, s.width / 2, height / 2, serial ? word(ui,"NO DATA","НЕТ ДАННЫХ") : "NVS ERROR", 1, MUTED);
    for (int i = first; i < min_int(count, first + rows); ++i) {
        int y = 14 + (i - first) * step;
        if (y >= s.bottom || y + step <= s.top) continue;
        char line[64] = {0};
        uint16_t color = WHITE;
        if (serial) {
            const FishReaders *r = ui->readers;
            int idx = (r->head + FISH_LOG_ROWS - r->count + i) % FISH_LOG_ROWS;
            strcpy(line, r->log[idx]);
            color = line[0] == '<' ? SAGE : SAND;
        } else if (flash) {
            snprintf(line, sizeof(line), "%.*s", RAW_COLS, ui->readers->raw + i * RAW_COLS);
        } else if (ui->screen == FISH_SETTINGS) {
            settings_line(ui, i, line);
            if (i == 2) color = SAND;
            else if (i == 3) color = ui->pending_restart ? SAND : SAGE;
            else if (i > 3) color = MUTED;
        } else {
            firmware_line(ui, i, version, line);
            if (i == 0 || i == 13) color = SAND;
        }
        bool selected = ui->cursor == i;
        if (selected) list_focus(s, y, step);
        int baseline = y + (step - 7) / 2;
        bool value = (ui->screen == FISH_DEVICE && i > 0 && i < 13 && i != 2) ||
                     (ui->screen == FISH_SETTINGS && i > 3 && (i < 6 || i > 9) && i != 11 && i != 12);
        char *space = value ? strchr(line, ' ') : NULL;
        if (space && ui->screen == FISH_DEVICE && (i == 11 || i == 12)) space = strchr(space+1,' ');
        if (space) {
            *space++ = 0;
            text_at(s, 5, baseline, line, 1, selected ? WHITE : MUTED);
            text_at(s, s.width-8-text_width(space,1), baseline, space, 1, WHITE);
        } else text_at(s, 5, baseline, line, 1, selected && color == MUTED ? WHITE : color);
    }
    if (serial || flash) centered(s, s.width / 2, height - 9, flash ? word(ui, "OK / VIEW", "OK / ВИД") :
        ui->alternate ? word(ui, "OK / RESUME", "OK / ПРОДОЛЖИТЬ") : word(ui, "OK / PAUSE", "OK / ПАУЗА"), 1, MUTED);
    scrollbar(s, height, true, first, count, rows);
}
