#include "aquarium.h"
#include "update.h"
#include "settings.h"
#include "esp_system.h"
#include "radio.h"
#include "social.h"
#include <time.h>
#include "bootloader_random.h"
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#ifdef FISH_QEMU
#include "soc/syscon_reg.h"
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Board configuration. Build flags can override the panel and battery switches.
#ifndef FISH_PANEL
#define FISH_PANEL 0                 // ST7789: 0 = 240x240, 1 = 135x240, 2 = 172x320.
#endif
#ifndef FISH_BATTERY
#define FISH_BATTERY 0               // 1 enables the battery badge and ADC on real hardware.
#endif
enum { LCD_SPI_HOST = SPI2_HOST, LCD_BAND_ROWS = 16, LCD_TIMEOUT_MS = 500,
       KEY_DEBOUNCE_MS = 25, KEY_HOLD_MS = 550, FRAME_DELAY_MS = 10,
       SERIAL_BAUD = 115200, SERIAL_RX_BYTES = 4096 };

#ifndef FISH_QEMU
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
enum { BATTERY_DIVIDER_HIGH_OHM = 47000, BATTERY_DIVIDER_LOW_OHM = 47000,
       BATTERY_EMPTY_MV = 3300, BATTERY_FULL_MV = 4200,
       BATTERY_SAMPLE_MS = 1000, BATTERY_SAMPLES = 8, BATTERY_DEFAULT_VREF_MV = 1100,
       BATTERY_SAVE_MINUTES = 30, BATTERY_SAVE_DELTA = 5 };
#endif

static const char *tag = "fishery";
static Tank tank;
static nvs_handle_t flash;
static bool flash_open, storage_ready, config_ready, networks_ready;
static DeviceConfig active_config, saved_config;
static SavedNetworks saved_networks;
static uint8_t last_battery = 255;
static FishUI ui;
static int battery_percent = -1;
static int64_t playback_origin;
static FishBook stored_book;
static int64_t clock_offset;
static int utc_offset = 180; // Moscow default on standalone displays.
static uint32_t last_hour, fallback_hour;

static void world_clock(int64_t tick)
{
    int64_t seconds = time(NULL);
    if (clock_offset) seconds = tick/1000000 + clock_offset;
    else if (seconds < 1700000000) seconds = tick/1000000 + (int64_t)fallback_hour * 3600;
    ui.clock.hour = seconds / 3600;
    int hour = (seconds/60 + utc_offset + 1440) % 1440 / 60;
    ui.clock.night = hour < 6 || hour >= 21;
}

static void save_progress(int64_t tick)
{
    static int64_t retry;
    if (!storage_ready || tick < retry) return;
    if (ui.clock.hour != last_hour) {
        if (nvs_set_u32(flash,"hour",ui.clock.hour) == ESP_OK && nvs_commit(flash) == ESP_OK)
            last_hour = ui.clock.hour;
        else retry = tick + 30000000;
    }
    if (!memcmp(&stored_book,&ui.book,sizeof(stored_book))) return;
    if (nvs_set_blob(flash,"guide1",&ui.book,sizeof(ui.book)) == ESP_OK && nvs_commit(flash) == ESP_OK)
        stored_book = ui.book;
    else {
        ESP_LOGW(tag,"Cannot save fish guide");
        retry = tick + 30000000;
    }
}
static FishPassage passage;
static FishArrival arrivals[FISH_MAX];
typedef struct {
    int side, percent, top, bottom;
    uint8_t mac[RADIO_MAC];
} Neighbor;
static Neighbor neighbors[2] = {{.bottom=1000}};
static Neighbor *edge = neighbors;
static bool offer_second;
static bool send_edge(const RadioPacket *packet)
{
    return radio_send_to(packet,edge == neighbors+1);
}
static bool exported;
// Once the peer has saved the fish, only the trailing animation remains locally.
static bool showing_tail;
static Tank departing_tank;
static FishArrival departing_arrivals[FISH_MAX];
static bool radio_linked;

static int64_t next_radio_send;

// A query is a short-lived offer, never a change of ownership. Y reserves
// the receiving seam, F uses the existing persistent transaction and ACK.
static RadioPacket offer;
static double offer_until, next_probe;
static int probe_cursor;
static bool automatic_departure;

typedef struct {
    uint8_t peer[RADIO_MAC], id[RADIO_TX];
} RadioReceipt;

typedef struct {
    uint8_t version, next_receipt;
    uint8_t target[RADIO_MAC];
    RadioPacket outgoing;
    RadioReceipt receipts[8];
} RadioJournal;

static RadioJournal radio_journal = {.version = 1};
static char saved_blob[FISH_SNAPSHOT_CAP + sizeof(RadioJournal)];

#ifndef FISH_QEMU
static SemaphoreHandle_t transferred;
#endif

static esp_err_t save_with_radio(const Tank *next, const RadioJournal *journal)
{
    fish_encode(next, saved_blob);
    size_t size = strlen(saved_blob) + 1;
    if (journal->outgoing.kind || journal->next_receipt ||
        memcmp(journal->receipts[0].peer, (uint8_t[RADIO_MAC]){0}, RADIO_MAC)) {
        memcpy(saved_blob + size, journal, sizeof(*journal));
        size += sizeof(*journal);
    }
    esp_err_t error = nvs_set_blob(flash, "snapshot", saved_blob, size);
    if (error == ESP_ERR_NVS_NOT_ENOUGH_SPACE && ui.social) {
        social_drop_cache();
        error = nvs_set_blob(flash, "snapshot", saved_blob, size);
    }
    if (error == ESP_OK) error = nvs_commit(flash);
    if (error == ESP_OK) {
        static FishArrival routes[FISH_MAX];
        memset(routes, 0, sizeof(routes));
        for (int i = 0; i < next->count; ++i) {
            for (int j = 0; j < tank.count; ++j) {
                if (memcmp(next->items[i].genome, tank.items[j].genome, FISH_GENOME)) continue;
                routes[i] = arrivals[j];
                break;
            }
        }
        memcpy(arrivals, routes, sizeof(arrivals));
        tank = *next;
        for (int i=0;i<tank.count;++i) fish_discover(&ui.book,&tank.items[i],false);
        radio_journal = *journal;
    }
    return error;
}

static esp_err_t save(const Tank *next)
{
    return save_with_radio(next, &radio_journal);
}

static esp_err_t load(void)
{
    esp_err_t error = nvs_flash_init_partition("fishery");
    if (error != ESP_OK) return error;
    error = nvs_open_from_partition("fishery", "aquarium", NVS_READWRITE, &flash);
    if (error != ESP_OK) return error;
    flash_open = true;
    size_t size = sizeof(saved_blob);
    error = nvs_get_blob(flash, "snapshot", saved_blob, &size);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        Tank empty = {0};
        return save(&empty);
    }
    if (error != ESP_OK) return error;
    const char *end = memchr(saved_blob, 0, size);
    if (!end || end - saved_blob >= FISH_SNAPSHOT_CAP) return ESP_ERR_INVALID_STATE;
    size_t snapshot_size = end - saved_blob + 1;
    if (size != snapshot_size) {
        if (size - snapshot_size != sizeof(radio_journal)) return ESP_ERR_INVALID_STATE;
        memcpy(&radio_journal, end + 1, sizeof(radio_journal));
        if (radio_journal.version != 1 || radio_journal.next_receipt >= 8 ||
            (radio_journal.outgoing.kind && radio_journal.outgoing.kind != 'F')) return ESP_ERR_INVALID_STATE;
    }
    return fish_decode(saved_blob, &tank) ? ESP_OK : ESP_ERR_INVALID_STATE;
}

static esp_err_t read_device_id(char uuid[37])
{
    uint8_t bytes[16];
    size_t size = sizeof(bytes);
    esp_err_t error = nvs_get_blob(flash, "device_uuid", bytes, &size);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        // Enable the ESP32's hardware entropy source before initializing Wi-Fi or the ADC.
        bootloader_random_enable();
        esp_fill_random(bytes, sizeof(bytes));
        bootloader_random_disable();
        bytes[6] = (bytes[6] & 15) | 0x40;
        bytes[8] = (bytes[8] & 63) | 0x80;
        error = nvs_set_blob(flash, "device_uuid", bytes, sizeof(bytes));
        if (error == ESP_OK) error = nvs_commit(flash);
    }
    if (error != ESP_OK) return error;
    if (size != sizeof(bytes) || (bytes[6] >> 4) != 4 || (bytes[8] >> 6) != 2)
        return ESP_ERR_INVALID_STATE;
    static const char hex[] = "0123456789abcdef";
    char *out = uuid;
    for (int i = 0; i < (int)sizeof(bytes); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) *out++ = '-';
        *out++ = hex[bytes[i] >> 4];
        *out++ = hex[bytes[i] & 15];
    }
    *out = 0;
    return ESP_OK;
}

static void load_config(void)
{
#ifdef FISH_QEMU
    const bool simulated = true;
#else
    const bool simulated = false;
#endif
    saved_config = config_defaults(FISH_PANEL, FISH_BATTERY, simulated);
#ifdef BATTERY_QEMU_PERCENT
    if (simulated) saved_config.battery_value = BATTERY_QEMU_PERCENT;
#endif
    if (flash_open) {
        esp_err_t error = config_load(flash, &saved_config);
        if (error == ESP_ERR_NVS_NOT_FOUND) {
            uint8_t language = FISH_EN;
            if (nvs_get_u8(flash, "language", &language) == ESP_OK && language == FISH_RU)
                saved_config.flags |= CFG_LANG_RU;
            error = config_save(flash, &saved_config);
        }
        config_ready = error == ESP_OK;
        if (!config_ready) ESP_LOGW(tag, "Using board defaults: %s", esp_err_to_name(error));
        networks_ready = networks_load(flash, &saved_networks) == ESP_OK;
        if (networks_ready) update_set_networks(&saved_networks);
        nvs_get_u8(flash, "battery_last", &last_battery);
    }
    active_config = saved_config;
}

static void refresh_flash_stats(FishUI *info)
{
    nvs_stats_t stats;
    info->flash_used = info->flash_free = -1;
    if (nvs_get_stats("fishery", &stats) == ESP_OK) {
        // ESP32 NVS uses 32-byte entries, including entries occupied by metadata.
        info->flash_used = stats.used_entries * 32;
        info->flash_free = stats.available_entries * 32;
    }
}

static void refresh_menu_config(void)
{
    ui.config = saved_config;
    ui.config_ready = config_ready;
    ui.pending_restart = memcmp(&active_config, &saved_config, sizeof(saved_config)) != 0;
    ui.networks = networks_ready ? saved_networks.count : -1;
    ui.last_battery = last_battery <= 100 ? last_battery : -1;
}

#ifdef FISH_DEV
static FishReaders readers;

static void read_snapshot(void)
{
    // Never expose the radio journal that follows the terminated FISH1 string.
    readers.raw[0] = 0;
    size_t size = sizeof(saved_blob);
    if (!flash_open || nvs_get_blob(flash, "snapshot", saved_blob, &size) != ESP_OK) return;
    const char *end = memchr(saved_blob, 0, size);
    if (!end || end - saved_blob >= sizeof(readers.raw) || !fish_decode(saved_blob, &readers.snapshot)) return;
    memcpy(readers.raw, saved_blob, end - saved_blob + 1);
}
#endif

static void reply(const char *text)
{
#ifdef FISH_DEV
    fish_ui_log(&ui, false, text);
#endif
    uart_write_bytes(UART_NUM_0, text, strlen(text));
    uart_write_bytes(UART_NUM_0, "\r\n", 2);
}

static bool start_send(int index, bool solo)
{
    if (radio_journal.outgoing.kind) return false;
    double time = (esp_timer_get_time() - playback_origin) / 1000000.0;
    double clearance = fish_passage_clearance(&tank.items[index]);
    FishPanel panel = fish_panel(active_config.panel);
    double travel = solo ? clearance + 12 / FISH_SWIM_SPEED
                         : fish_passage_wait(&tank, index, panel.width, panel.height, edge->side, time,
                                             arrivals, false, NULL);
    if (travel < 0) return false;
    double start = time + fmax(0, travel - clearance - 2.75);
    int start_y = -1;
    if (!solo) fish_passage_wait(&tank, index, panel.width, panel.height, edge->side, start,
                                 arrivals, false, &start_y);
    automatic_departure = false;
    offer.kind = 0;
    exported = false;
    passage = (FishPassage){index, edge->side, false, time + travel, edge->percent / 100.0, solo,
                            solo ? time : start, start_y, 0};
    return true;
}

static const FishPassage *visible_passage(double time)
{
    if (!passage.side || time < passage.start) return NULL;
    if (!showing_tail && passage.solo && !passage.incoming && exported &&
        time >= passage.center + fish_passage_clearance(&tank.items[passage.index])) return NULL;
    return &passage;
}

// Only skip views whose visible state is fully represented in FishUI.
// Always finish entry fades, key animations and overlay transitions.
static bool display_changed(double now)
{
    static FishUI previous;
    static bool valid;
    if ((ui.screen != FISH_HOME && ui.screen != FISH_SETTINGS && ui.screen != FISH_DEVICE) ||
        (ui.social && ui.social->prompt) || passage.side ||
        now-ui.entered_at < 0.17 || now-ui.scrolled_at < 0.12) {
        valid = false;
        return true;
    }
    if (valid && !memcmp(&previous,&ui,sizeof(ui))) return false;
    previous = ui;
    valid = true;
    return true;
}

static void render_band(FishPanel display, int y, int rows, double now, double time, uint16_t *pixels)
{
    const FishPassage *active = visible_passage(time);
    fish_ui_render_routes(&ui, showing_tail ? &departing_tank : &tank, display.width, display.height, y, rows, now, time,
                         battery_percent, esp_app_get_description()->version, active,
                         showing_tail ? departing_arrivals : arrivals, pixels);
    if (edge->side && ui.screen == FISH_AQUARIUM && !(ui.social && ui.social->prompt) && (!active || !active->solo)) {
        for (int i=0;i<2;++i) {
            Neighbor *n = &neighbors[i];
            if (!n->side) continue;
            int top = (n->top * display.height + 500) / 1000;
            int bottom = (n->bottom * display.height + 500) / 1000;
            fish_draw_portal(display.width,display.height,y,rows,n->side,top,bottom,time,pixels);
        }
    }
}

static bool apply_key(FishKey key)
{
    // A user action may interrupt an approach or a purely visual tail.
    // Once sent, the journal remains authoritative until the ACK arrives.
    if (passage.side && !passage.solo && (key == FISH_HOLD || key == FISH_OK) &&
        (automatic_departure || showing_tail || passage.incoming)) {
        if (passage.incoming)
            arrivals[passage.index].center = (esp_timer_get_time() - playback_origin) / 1000000.0
                - fish_passage_clearance(&tank.items[passage.index]);
        passage.side = 0;
        automatic_departure = showing_tail = false;
    }
    if (passage.side) return true;
    if (offer.kind == 'Q') offer.kind = 0;
    static Tank next;
    next = tank;
    FishUI next_ui = ui;
    double now = esp_timer_get_time() / 1000000.0;
    FishUIChange change = fish_ui_key(&next_ui, &next, key, now);
    esp_err_t error = ESP_OK;
    if (change >= FISH_UI_CREATE && ui.social) {
        if (change == FISH_UI_RENAME) {
            if (social_rename(&next_ui.editor)) next_ui.editor.active = false;
            else ui.social->status = SOCIAL_ERROR;
        } else social_action(change);
        if (change == FISH_UI_CREATE) next_ui.cursor = 0;
        ui = next_ui;
        return true;
    }
    if (change == FISH_UI_TRANSPORT) {
        if (!edge->side || !storage_ready || !start_send(next_ui.fish, true)) next_ui.transport_failed_until = now + 1.5;
        ui = next_ui;
        return true;
    }
    if (change == FISH_UI_SAVE_TANK && ui.screen == FISH_FISHING &&
        (!storage_ready || radio_journal.outgoing.kind)) {
        ui.fishing.phase = CAST_SAVE_ERROR;
        return false;
    }
    if (change != FISH_UI_NAVIGATION && !storage_ready) return false;
    if (change == FISH_UI_SAVE_TANK && radio_journal.outgoing.kind) return false;
    if (change == FISH_UI_UPDATE && !radio_linked) {
        update_request(active_config.panel);
        next_ui.update = update_status();
    }
    if (next_ui.screen != ui.screen && (next_ui.screen == FISH_DEVICE || next_ui.screen == FISH_FLASH))
        refresh_flash_stats(&next_ui);
#ifdef FISH_DEV
    if (next_ui.screen == FISH_FLASH && ui.screen != FISH_FLASH) read_snapshot();
#endif
    if (change == FISH_UI_SAVE_TANK) error = save(&next);
    if (change == FISH_UI_SAVE_LANGUAGE) {
        DeviceConfig next_config = saved_config;
        next_config.flags = (next_config.flags & ~CFG_LANG_RU) | (next_ui.language == FISH_RU ? CFG_LANG_RU : 0);
        if (!config_ready) return false;
        error = config_save(flash, &next_config);
        if (error == ESP_OK) {
            saved_config = next_config;
            active_config.flags = (active_config.flags & ~CFG_LANG_RU) | (next_config.flags & CFG_LANG_RU);
        }
    }
    if (error != ESP_OK) {
        if (ui.screen == FISH_FISHING) ui.fishing.phase = CAST_SAVE_ERROR;
        ESP_LOGE(tag, "Menu write failed: %s", esp_err_to_name(error));
        storage_ready = false;
        return false;
    }
    fish_book_merge(&next_ui.book,&ui.book);
    ui = next_ui;
    if (ui.screen == FISH_SETTINGS) refresh_menu_config();
#ifdef FISH_QEMU
    if (change == FISH_UI_SAVE_TANK || change == FISH_UI_SAVE_LANGUAGE) reply("FLASH CHANGED");
#endif
    return true;
}


#ifndef FISH_QEMU
typedef struct {
    int pin;
    bool high;
    FishKey key;
    bool raw, down, held;
    int64_t changed, pressed;
} Button;

static Button buttons[] = {{.key = FISH_LEFT}, {.key = FISH_OK}, {.key = FISH_RIGHT}};

static void init_buttons(void)
{
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); ++i) {
        buttons[i].pin = active_config.key_pins[i];
        if (buttons[i].pin < 0) continue;
        int mode = (active_config.key_flags >> (2 * i)) & 3;
        buttons[i].high = (mode & 1) != 0;
        gpio_config_t input = {
            .pin_bit_mask = UINT64_C(1) << buttons[i].pin,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = mode == 0 ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
            .pull_down_en = mode == 1 ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&input));
    }
}

static void poll_buttons(int64_t now)
{
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); ++i) {
        Button *button = &buttons[i];
        if (button->pin < 0) continue;
        bool raw = gpio_get_level(button->pin) == button->high;
        if (raw != button->raw) {
            button->raw = raw;
            button->changed = now;
        }
        if (raw != button->down && now - button->changed >= KEY_DEBOUNCE_MS * 1000) {
            button->down = raw;
            if (raw) {
                button->pressed = now;
                button->held = false;
                if (button->key != FISH_OK) apply_key(button->key);
            } else if (button->key == FISH_OK && !button->held) {
                apply_key(FISH_OK);
            }
        }
        if (button->key == FISH_OK && raw && button->down && !button->held &&
            now - button->pressed >= KEY_HOLD_MS * 1000) {
            button->held = true;
            apply_key(FISH_HOLD);
        }
    }
}
#endif

#ifndef FISH_QEMU
static adc_oneshot_unit_handle_t battery_adc;
static adc_cali_handle_t battery_calibration;
static adc_channel_t battery_channel;

static void init_battery(void)
{
    if (!(active_config.flags & CFG_BATTERY) || (active_config.flags & CFG_BATTERY_FIXED)) return;
    battery_channel = battery_adc_channel(active_config.battery_pin);
    const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    const adc_oneshot_chan_cfg_t channel = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    const adc_cali_line_fitting_config_t calibration = {
        .unit_id = ADC_UNIT_1, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT,
        .default_vref = BATTERY_DEFAULT_VREF_MV,
    };
    esp_err_t error = adc_oneshot_new_unit(&unit, &battery_adc);
    if (error == ESP_OK) error = adc_oneshot_config_channel(battery_adc, battery_channel, &channel);
    if (error == ESP_OK) error = adc_cali_create_scheme_line_fitting(&calibration, &battery_calibration);
    if (error != ESP_OK) ESP_LOGW(tag, "Battery indicator unavailable: %s", esp_err_to_name(error));
}

static void poll_battery(int64_t now)
{
    static int64_t next_read;
    static int64_t next_save = (int64_t)BATTERY_SAVE_MINUTES * 60 * 1000000;
    if (!battery_calibration || now < next_read) return;
    next_read = now + BATTERY_SAMPLE_MS * 1000;
    int sum = 0, count = 0;
    for (int i = 0; i < BATTERY_SAMPLES; ++i) {
        int raw, mv;
        if (adc_oneshot_read(battery_adc, battery_channel, &raw) == ESP_OK &&
            adc_cali_raw_to_voltage(battery_calibration, raw, &mv) == ESP_OK) {
            sum += mv;
            ++count;
        }
    }
    if (!count) { battery_percent = -1; return; }
    int cell_mv = (sum / count) * (BATTERY_DIVIDER_HIGH_OHM + BATTERY_DIVIDER_LOW_OHM) / BATTERY_DIVIDER_LOW_OHM;
    int level = (cell_mv - BATTERY_EMPTY_MV) * 100 / (BATTERY_FULL_MV - BATTERY_EMPTY_MV);
    battery_percent = level < 0 ? 0 : level > 100 ? 100 : level;
    if (storage_ready && now >= next_save &&
        (last_battery == 255 || abs(battery_percent - last_battery) >= BATTERY_SAVE_DELTA)) {
        next_save = now + (int64_t)BATTERY_SAVE_MINUTES * 60 * 1000000;
        if (nvs_set_u8(flash, "battery_last", battery_percent) == ESP_OK && nvs_commit(flash) == ESP_OK)
            last_battery = battery_percent;
    }
}
#endif

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static bool decode_hex(const char *text, uint8_t *bytes, size_t count)
{
    if (strlen(text) != 2 * count) return false;
    for (size_t i = 0; i < count; ++i) {
        int a = hex_nibble(text[2 * i]), b = hex_nibble(text[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        bytes[i] = a * 16 + b;
    }
    return true;
}

static bool radio_command(const char *line)
{
    if (strcmp(line, "RADIO") == 0) {
#ifdef FISH_QEMU
        reply("CAP HOST_NETWORK");
        reply("CAP SOCIAL_LAN");
#endif
        reply("CAP CHAIN");
        reply("CAP CLOCK");
        reply("CAP PORTAL_RANGE");
        uint8_t mac[RADIO_MAC];
        char result[19];
        if (radio_address(mac)) {
            snprintf(result, sizeof(result), "RADIO %02x%02x%02x%02x%02x%02x",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            reply(result);
        } else reply("RADIO UNAVAILABLE");
        return true;
    }
    if (!strncmp(line,"PORTAL_OTHER ",13)) {
        int top, bottom;
        if (neighbors[1].side && sscanf(line+13,"%4d %4d",&top,&bottom)==2 &&
            top>=0 && top<bottom && bottom<=1000) {
            neighbors[1].top=top;
            neighbors[1].bottom=bottom;
            neighbors[1].percent=(top+bottom+10)/20;
            reply("PORTAL RANGE OK");
        } else reply("PORTAL RANGE INVALID");
        return true;
    }
    if (!strncmp(line, "PORTAL_RANGE ", 13)) {
        int top, bottom;
        char extra;
        if (!edge->side || sscanf(line + 13, "%4d %4d %c", &top, &bottom, &extra) != 2 ||
            top < 0 || bottom > 1000 || top >= bottom) {
            reply("PORTAL RANGE INVALID");
        } else {
            if (top != edge->top || bottom != edge->bottom) {
                offer.kind = 0;
                if (automatic_departure && !exported) {
                    automatic_departure = false;
                    passage.side = 0;
                }
            }
            edge->top = top;
            edge->bottom = bottom;
            edge->percent = (top + bottom + 10) / 20;
            reply("PORTAL RANGE OK");
        }
        return true;
    }
    if (!strcmp(line, "RADIO_UNLINK")) {
        if (radio_linked) {
            offer.kind = 0;
            automatic_departure = false;
            social_link(NULL);
            radio_close();
            radio_linked = false;
            edge->side = 0;
            neighbors[1] = (Neighbor){0};
            if (passage.side && !passage.incoming && !showing_tail) passage.side = 0;
        }
        reply("PORTAL CLOSED");
        return true;
    }
    bool second = !strncmp(line,"RADIO_NEXT ",11);
    bool chain = !strncmp(line,"RADIO_MAIN ",11);
    if (second || chain || !strncmp(line, "RADIO_LINK ", 11)) {
        char side[6], address[13], secret[33], extra;
        uint8_t mac[RADIO_MAC], key[RADIO_KEY], self[RADIO_MAC];
        int percent;
        if (sscanf(line + 11, "%5s %3d %12s %32s %c", side, &percent, address, secret, &extra) != 4 ||
            (strcmp(side, "LEFT") && strcmp(side, "RIGHT")) || percent < 0 || percent > 100 ||
            !decode_hex(address, mac, sizeof(mac)) || !decode_hex(secret, key, sizeof(key)) ||
            (mac[0] & 1) || !memcmp(mac, (uint8_t[RADIO_MAC]){0}, RADIO_MAC) || !radio_address(self) || !memcmp(self, mac, RADIO_MAC)) {
            reply("PORTAL ERROR FORMAT");
        } else if (second) {
            int dir = !strcmp(side,"LEFT") ? -1 : 1;
            Neighbor *n = &neighbors[1];
            if (!radio_linked || dir == edge->side || !memcmp(edge->mac,mac,RADIO_MAC) ||
                (n->side ? memcmp(n->mac,mac,RADIO_MAC) != 0 : !radio_add(mac,key))) {
                reply("PORTAL ERROR SECOND");
            } else {
                if (!n->side) {
                    *n = (Neighbor){.side=dir,.percent=percent,.bottom=1000};
                    memcpy(n->mac,mac,RADIO_MAC);
                }
                reply("PORTAL PAIRED");
            }
        } else if (radio_linked && !memcmp(edge->mac, mac, sizeof(mac))) {
            reply("PORTAL LINKED");
        } else if (!storage_ready || radio_linked || passage.side ||
                   (!chain && radio_journal.outgoing.kind && memcmp(radio_journal.target, mac, sizeof(mac))) ||
                   !radio_open(mac, key)) {
            reply("PORTAL ERROR BUSY");
        } else {
            memcpy(edge->mac, mac, sizeof(mac));
            edge->side = !strcmp(side, "LEFT") ? -1 : 1;
            edge->percent = percent;
            edge->top = 0;
            edge->bottom = 1000;
            social_link(key);
            radio_linked = true;
            next_radio_send = 0;
            reply("PORTAL LINKED");
        }
        return true;
    }
#ifdef FISH_QEMU
    if (!strcmp(line, "HOST_NETWORK 1") || !strcmp(line, "HOST_NETWORK 0")) {
        ui.online = line[13] == '1';
        reply("OK HOST_NETWORK");
        return true;
    }
    if (!strncmp(line, "LAN RX ", 7)) {
        static uint8_t bytes[512];
        size_t size = strlen(line + 7) / 2;
        if (size <= sizeof(bytes) && decode_hex(line + 7, bytes, size)) social_lan_receive(bytes, size);
        return true;
    }
    if (!strncmp(line, "AIR RX ", 7) || !strncmp(line,"AIR R2 ",7)) {
        RadioPacket packet;
        reply(decode_hex(line + 7, (uint8_t *)&packet, sizeof(packet)) && (line[5]!='2' || neighbors[1].side) && radio_inject(&packet,line[5]=='2')
              ? "OK AIR" : "ERR AIR");
        return true;
    }
#endif
    return false;
}

static bool packet_fish(const RadioPacket *packet, Fish *fish)
{
    char text[5 + RADIO_RECORD + 1] = "FISH1";
    memcpy(text + 5, packet->record, RADIO_RECORD);
    Tank single;
    if (packet->solo > 1 || !fish_decode(text, &single) || single.count != 1) return false;
    *fish = single.items[0];
    return true;
}

// The first ID byte is the relative height within the shared window segment.
// Both displays map it independently, even when their resolutions differ.
static double portal_row(uint8_t fraction)
{
    return (edge->top + (edge->bottom - edge->top) * fraction / 255.0) / 1000.0;
}

static bool fits_portal(FishPanel panel, const Fish *fish, double row)
{
    int margin = fish_passage_margin(fish);
    int y = (int)round(row * (panel.height - 1));
    int top = edge->top * panel.height / 1000;
    int bottom = edge->bottom * panel.height / 1000;
    return y >= top + margin && y < bottom - margin &&
           y < panel.height - fish_sand_height(panel.height) - margin;
}

static void probe_portal(double time)
{

    if ((ui.social && ui.social->prompt) || passage.side || radio_journal.outgoing.kind || offer.kind || !tank.count ||
        time < next_probe || ui.screen != FISH_AQUARIUM) return;

    FishPanel panel = fish_panel(active_config.panel);
    for (int n = 0; n < tank.count; ++n) {
        probe_cursor %= tank.count;
        int i = probe_cursor++;
        const Fish *fish = &tank.items[i];
        if (fish_sleeping(fish,ui.clock) || (fish->genome[0]==2 && fish->genome[1]==21)) continue;
        int y = -1;
        double wait = fish_passage_wait(&tank, i, panel.width, panel.height, edge->side,
                                        time, arrivals, true, &y);
        double lead = wait - fish_passage_clearance(fish);
        if (lead < 0.15 || y < 0) continue;
        double row = y / (double)(panel.height - 1);
        int margin = fish_passage_margin(fish) + 2;
        double low = edge->top / 1000.0 + margin / (double)(panel.height - 1);
        double high = edge->bottom / 1000.0 - margin / (double)(panel.height - 1);
        if (low > high) continue;
        double target = fmin(high, fmax(low, row));
        if (fabs(target - row) * panel.height > 2 + lead * 6) continue;
        uint8_t fraction = (uint8_t)round((target * 1000 - edge->top) * 255 / (edge->bottom - edge->top));
        if (!fits_portal(panel, fish, portal_row(fraction))) continue;
        offer = (RadioPacket){.kind = 'Q'};
        esp_fill_random(offer.id, RADIO_TX);
        offer.id[0] = fraction;
        fish_encode_record(fish, offer.record);
        offer_second = edge != neighbors;
        offer_until = time + 0.45;
        send_edge(&offer);
        break;
    }
}

static void negotiate_passage(RadioPacket packet, const Fish *fish, int index, double time)
{
    if ((ui.social && ui.social->prompt) || packet.solo || ui.screen != FISH_AQUARIUM || passage.side || radio_journal.outgoing.kind) return;
    FishPanel panel = fish_panel(active_config.panel);
    double row = portal_row(packet.id[0]);
    if (packet.kind == 'Q') {
        if (tank.count == FISH_MAX || !fits_portal(panel, fish, row)) {
            packet.kind = 'D';
            send_edge(&packet);
            return;
        }
        // A simultaneous bid is won by the left tank. Never reserve both directions.
        if (time < offer_until && (offer.kind == 'Y' || (offer.kind == 'Q' && edge->side > 0))) return;
        packet.kind = 'Y';
        offer = packet;
        offer_second = edge != neighbors;
        offer_until = time + 6.0; // Includes approach, NVS commit and a delayed UART frame.
        send_edge(&packet);
    } else if (offer.kind == 'Q' && time < offer_until && index < tank.count &&
               !memcmp(offer.id, packet.id, RADIO_TX) && !memcmp(offer.record, packet.record, RADIO_RECORD)) {
        if (packet.kind == 'D') {
            offer.kind = 0;
            return;
        }
        int y = -1;
        double wait = fish_passage_wait(&tank, index, panel.width, panel.height, edge->side,
                                        time, arrivals, true, &y);
        if (wait < fish_passage_clearance(fish) || y < 0) return;
        exported = false;
        automatic_departure = true;
        offer.kind = 0;
        passage = (FishPassage){index, edge->side, false, time + wait, row, false, time, y, 0};
    }
}

static void handle_radio(RadioPacket packet, double time)
{
    if (packet.kind >= 'a' && packet.kind <= 'z') {
        if (ui.social && edge == neighbors) {
            bool joining = !ui.social->active;
            social_receive(&packet, !passage.side && ui.screen != FISH_FISHING);
            if (joining && ui.social->active) ui.cursor = 0;
        }
        return;
    }
    Fish fish;
    if (!packet_fish(&packet, &fish)) return;
    int index = 0;
    while (index < tank.count && memcmp(tank.items[index].genome, fish.genome, FISH_GENOME)) ++index;
    if (packet.kind == 'Q' || packet.kind == 'Y' || packet.kind == 'D') {
        if (!offer.kind || offer_second == (edge != neighbors))
            negotiate_passage(packet, &fish, index, time);
        return;
    }
    RadioJournal journal = radio_journal;
    if (packet.kind == 'F') {
        for (int i = 0; i < 8; ++i) {
            RadioReceipt *receipt = &journal.receipts[i];
            if (!memcmp(receipt->peer, edge->mac, RADIO_MAC) && !memcmp(receipt->id, packet.id, RADIO_TX)) {
                packet.kind = 'A';
                send_edge(&packet);
                return;
            }
        }
        bool reserved = offer_second == (edge != neighbors) && offer.kind == 'Y' && !memcmp(offer.id, packet.id, RADIO_TX) &&
                        !memcmp(offer.record, packet.record, RADIO_RECORD);
        if ((index < tank.count && !reserved && !packet.solo) || tank.count == FISH_MAX || journal.outgoing.kind ||
            (reserved && ui.screen != FISH_AQUARIUM)) {
            packet.kind = 'N';
            send_edge(&packet);
            return;
        }
        if (passage.side || ui.screen == FISH_FISHING || (ui.screen != FISH_AQUARIUM && !packet.solo)) return;
        // Independent tanks can contain identical starter fish. After checking
        // receipts, vary only the high byte of the swim seed on a collision.
        // Leave the wire record intact so retries and ACKs match the sender.
        _Static_assert(FISH_MAX < 256, "a free route byte must exist");
        while (index < tank.count) {
            ++fish.genome[8];
            index = 0;
            while (index < tank.count && memcmp(tank.items[index].genome, fish.genome, FISH_GENOME)) ++index;
        }
        Tank next = tank;
        next.items[next.count++] = fish;
        RadioReceipt *receipt = &journal.receipts[journal.next_receipt];
        memcpy(receipt->peer, edge->mac, RADIO_MAC);
        memcpy(receipt->id, packet.id, RADIO_TX);
        journal.next_receipt = (journal.next_receipt + 1) % 8;
        if (save_with_radio(&next, &journal) != ESP_OK) return;

        double clearance = fish_passage_clearance(&tank.items[index]);
        double row = reserved ? portal_row(packet.id[0]) : edge->percent / 100.0;
        offer.kind = 0;
        passage = (FishPassage){index, edge->side, true, time + clearance, row,
                                packet.solo, time, -1, 0};
        arrivals[index] = (FishArrival){.center = passage.center, .row = passage.row, .side = passage.side};
        packet.kind = 'A';
        send_edge(&packet);
        reply("PORTAL CHANGED");
    } else if ((packet.kind == 'A' || packet.kind == 'N') && journal.outgoing.kind &&
               !memcmp(journal.target, edge->mac, RADIO_MAC) &&
               !memcmp(journal.outgoing.id, packet.id, RADIO_TX) &&
               !memcmp(journal.outgoing.record, packet.record, RADIO_RECORD)) {
        Tank next = tank;
        if (packet.kind == 'A' && index < next.count)
            memmove(&next.items[index], &next.items[index + 1], (size_t)(--next.count - index) * sizeof(Fish));
        journal.outgoing.kind = 0;
        // Commit the ACK immediately. Keep a render-only copy until the tail clears
        // the seam, so an early ACK cannot cut the fish in half or shift its neighbors.
        bool tail = packet.kind == 'A' && passage.side && !passage.incoming && index < tank.count &&
                    time < passage.center + fish_passage_clearance(&tank.items[index]);
        if (tail) {
            departing_tank = tank;
            memcpy(departing_arrivals, arrivals, sizeof(arrivals));
        }
        if (save_with_radio(&next, &journal) != ESP_OK) return;
        showing_tail = tail;
        if (!tail) passage.side = 0;
        if (packet.kind == 'A') {
            if (ui.fish >= tank.count) ui.fish = tank.count ? tank.count - 1 : 0;
            if (packet.solo) {
                ui.screen = FISH_COLLECTION;
                ui.entered_at = esp_timer_get_time() / 1000000.0;
                ui.direction = 0;
            }
            reply("PORTAL CHANGED");
        } else {
            ui.transport_failed_until = esp_timer_get_time() / 1000000.0 + 1.5;
            reply("PORTAL REJECTED");
        }
    }
}

static void poll_radio(int64_t tick, double time)
{
    if (!radio_linked || !storage_ready) return;
    RadioPacket packet;
    bool second;
    while (radio_receive(&packet,&second)) {
        edge = &neighbors[second];
        if (edge->side) handle_radio(packet,time);
    }
    if (time >= offer_until) offer.kind = 0;
    // Both portals share one transfer journal. Rotate the first candidate
    // and bind every offer, receipt and retry to its own neighbor.
    if (time >= next_probe && !offer.kind && !passage.side) {
        static unsigned turn;
        for (int i=0;i<2 && !offer.kind;++i) {
            edge = &neighbors[(turn+i)&1];
            if (edge->side) probe_portal(time);
        }
        ++turn;
        next_probe = time + 0.12;
    }
    edge = neighbors;
    if (neighbors[1].side && !memcmp(radio_journal.target,neighbors[1].mac,RADIO_MAC))
        edge = &neighbors[1];
    if (radio_journal.outgoing.kind && tick >= next_radio_send &&
        !memcmp(radio_journal.target, edge->mac, RADIO_MAC)) {
        send_edge(&radio_journal.outgoing);
        next_radio_send = tick + 500000;
    }
    edge = neighbors;
}

static bool transfer_command(const char *line)
{
    const char *args = strchr(line, ' ');
    size_t length = args ? (size_t)(args - line) : strlen(line);
    if (strcmp(line, "UNLINK") == 0) {
        if (radio_linked) radio_command("RADIO_UNLINK");
        showing_tail = false;
        passage.side = edge->side = 0;
        reply("OK UNLINKED");
        return true;
    }
    if (length == 4 && strncmp(line, "LINK", length) == 0) {
        char side[6], extra;
        int percent;
        if (passage.side || radio_linked || radio_journal.outgoing.kind) reply("ERR BUSY");
        else if (!args || sscanf(args, " %5s %3d %c", side, &percent, &extra) != 2 ||
                 percent < 0 || percent > 100 || (strcmp(side, "LEFT") != 0 && strcmp(side, "RIGHT") != 0))
            reply("ERR LINK");
        else {
            edge->side = strcmp(side, "LEFT") == 0 ? -1 : 1;
            edge->percent = percent;
            edge->top = 0;
            edge->bottom = 1000;
            reply("OK LINKED");
        }
        return true;
    }

    bool send = length == 4 && strncmp(line, "SEND", length) == 0;
    bool receive = length == 7 && strncmp(line, "RECEIVE", length) == 0;
    bool release = length == 7 && strncmp(line, "RELEASE", length) == 0;
    if (!send && !receive && !release) return false;
    if (!edge->side) { reply("ERR UNLINKED"); return true; }
    if (!args) { reply("ERR FORMAT"); return true; }
    double time = (esp_timer_get_time() - playback_origin) / 1000000.0;
    if (send) {
        int index;
        char extra;
        if (ui.screen != FISH_AQUARIUM) reply("ERR SCREEN");
        else if (passage.side) reply("ERR BUSY");
        else if (sscanf(args, " %2d %c", &index, &extra) != 1 || index < 1 || index > tank.count)
            reply("ERR FISH");
        else reply(start_send(index - 1, false) ? "OK SENDING" : "ERR PASSAGE");
        return true;
    }

    if (radio_linked || radio_journal.outgoing.kind) { reply("ERR RADIO"); return true; }
    char record[5 + 2 * FISH_GENOME + 2];
    Tank single, next = tank;
    enum { record_length = 2 * FISH_GENOME + 1 };
    size_t chars = strlen(args + 1);
    bool solo = receive && chars == record_length + 5 && strcmp(args + 1 + record_length, " FAST") == 0;
    if (chars != record_length && !solo) { reply("ERR FORMAT"); return true; }
    if (ui.screen != FISH_AQUARIUM && !solo && !(release && passage.solo)) {
        reply("ERR SCREEN");
        return true;
    }
    snprintf(record, sizeof(record), "FISH1%.*s", record_length, args + 1);
    if (!fish_decode(record, &single) || single.count != 1) { reply("ERR FORMAT"); return true; }
    int index = 0;
    while (index < tank.count && memcmp(tank.items[index].genome, single.items[0].genome, FISH_GENOME)) ++index;
    if (receive) {
        if (index < tank.count) {
            reply(tank.items[index].favorite == single.items[0].favorite ? "OK RECEIVED" : "ERR DUPLICATE");
            return true;
        }
        if (passage.side) { reply("ERR BUSY"); return true; }
        if (index == FISH_MAX) { reply("ERR FULL"); return true; }
        next.items[next.count++] = single.items[0];
    } else {
        if (index == tank.count) { reply("OK RELEASED"); return true; }
        if (!passage.side || passage.incoming || !exported || passage.index != index ||
            tank.items[index].favorite != single.items[0].favorite) {
            reply("ERR NOT_SENT");
            return true;
        }
        memmove(&next.items[index], &next.items[index + 1], (size_t)(--next.count - index) * sizeof(Fish));
    }
    if (save(&next) != ESP_OK) {
        storage_ready = false;
        reply("ERR WRITE");
        return true;
    }
    if (receive) {
        double clearance = fish_passage_clearance(&tank.items[index]);
        passage = (FishPassage){index, edge->side, true, time + clearance, edge->percent / 100.0, solo, time, -1, 0};
        arrivals[index] = (FishArrival){.center = passage.center, .row = passage.row, .side = passage.side};
        reply("OK RECEIVED");
    } else {
        passage.side = 0;
        if (passage.solo) {
            if (ui.fish >= tank.count) ui.fish = tank.count ? tank.count - 1 : 0;
            ui.screen = FISH_COLLECTION;
            ui.entered_at = esp_timer_get_time() / 1000000.0;
            ui.direction = 0;
        } else ui.fish = 0;
        reply("OK RELEASED");
    }
    return true;
}

static void advance_passage(double time)
{
    if (!passage.side) return;
    const Tank *visible = showing_tail ? &departing_tank : &tank;
    double clearance = fish_passage_clearance(&visible->items[passage.index]);
    if (passage.incoming || showing_tail) {
        if (time >= passage.center + clearance) {
            passage.side = 0;
            showing_tail = false;
        }
    // Radio peers start at center - clearance. Legacy serial export waits for full exit.
    } else if (!exported && time >= passage.center + (radio_linked ? -clearance : clearance)) {
        const Fish *fish = &tank.items[passage.index];
        _Static_assert(RADIO_RECORD == 2 * FISH_GENOME + 1, "Radio record width");
        if (radio_linked) {
            RadioJournal journal = radio_journal;
            memcpy(journal.target, neighbors[passage.side != neighbors[0].side].mac, RADIO_MAC);
            journal.outgoing = (RadioPacket){.kind = 'F', .solo = passage.solo};
            if (automatic_departure) memcpy(journal.outgoing.id, offer.id, RADIO_TX);
            else esp_fill_random(journal.outgoing.id, RADIO_TX);
            automatic_departure = false;
            fish_encode_record(fish,journal.outgoing.record);
            if (save_with_radio(&tank, &journal) != ESP_OK) {
                passage.side = 0;
                reply("PORTAL ERROR STORAGE");
                return;
            }
            next_radio_send = 0;
        } else {
            char text[5+RADIO_RECORD+1] = "FISH ";
            fish_encode_record(fish,text+5);
            reply(text);
        }
        exported = true;
    }
}

static void encode_hex(char *output, const void *value, size_t count)
{
    const uint8_t *bytes = value;
    const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < count; ++i) {
        output[2 * i] = hex[bytes[i] >> 4];
        output[2 * i + 1] = hex[bytes[i] & 15];
    }
    output[2 * count] = 0;
}

static bool settings_command(const char *line)
{
    if (!strcmp(line, "CONFIG")) {
        char status[280], encoded[2 * sizeof(DeviceConfig) + 1];
        const DeviceConfig *c = &saved_config;
        encode_hex(encoded, c, sizeof(*c));
        snprintf(status, sizeof(status),
                 "CONFIG V=%u FLAGS=%u BATT=%d,%u LAST=%d LIVE=%d LCD=%u,%d,%d,%d,%d,%d,%d,%u,%u,%u,%u DATA=%s KEYS=%d,%d,%d,%u PENDING=%d",
                 c->version, c->flags, c->battery_pin, c->battery_value,
                 last_battery <= 100 ? last_battery : -1, battery_percent, c->panel,
                 c->lcd_pins[0], c->lcd_pins[1], c->lcd_pins[2], c->lcd_pins[3], c->lcd_pins[4], c->lcd_pins[5],
                 c->spi_mhz, c->x_gap, c->y_gap, c->display_flags, encoded, c->key_pins[0], c->key_pins[1], c->key_pins[2],
                 c->key_flags, memcmp(c, &active_config, sizeof(*c)) != 0);
        reply(status);
        return true;
    }
    if (!strncmp(line, "CONFIG ", 7)) {
        const char *args = line + 7;
        if (!strcmp(args, "REBOOT")) {
            if (radio_linked || passage.side || update_busy()) { reply("ERR BUSY"); return true; }
            reply("OK REBOOT");
            uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(100));
            esp_restart();
        }
        DeviceConfig next = saved_config;
        char extra, mode[6];
        int enabled, pin, value, panel, lcd[6], mhz, x, y, flags, keys[3];
        bool reset = !strcmp(args, "RESET");
        if (!strncmp(args, "PUT ", 4)) {
            DeviceConfig baseline;
            char token[2 * sizeof(DeviceConfig) + 1];
            const char *separator = strchr(args + 4, ' ');
            if (!separator || (size_t)(separator - args - 4) != sizeof(token) - 1) {
                reply("ERR CONFIG");
                return true;
            }
            memcpy(token, args + 4, sizeof(token) - 1);
            token[sizeof(token) - 1] = 0;
            if (!decode_hex(token, (uint8_t *)&baseline, sizeof(baseline)) ||
                !decode_hex(separator + 1, (uint8_t *)&next, sizeof(next))) {
                reply("ERR CONFIG");
                return true;
            }
            if (memcmp(&baseline, &saved_config, sizeof(baseline))) {
                reply("ERR STALE");
                return true;
            }
        } else if (reset) {
#ifdef FISH_QEMU
            next = config_defaults(FISH_PANEL, FISH_BATTERY, true);
#else
            next = config_defaults(FISH_PANEL, FISH_BATTERY, false);
#endif
        } else if (sscanf(args, "BATTERY %1d %5s %3d %3d %c", &enabled, mode, &pin, &value, &extra) == 4 &&
                   enabled >= 0 && enabled <= 1 && (!strcmp(mode, "ADC") || !strcmp(mode, "FIXED")) &&
                   pin >= -1 && pin <= 39 && value >= 0 && value <= 100) {
            next.flags = (next.flags & ~(CFG_BATTERY | CFG_BATTERY_FIXED)) |
                         (enabled ? CFG_BATTERY : 0) | (!strcmp(mode, "FIXED") ? CFG_BATTERY_FIXED : 0);
            next.battery_pin = pin;
            next.battery_value = value;
        } else if (sscanf(args, "DISPLAY %1d %3d %3d %3d %3d %3d %3d %3d %4d %4d %3d %c",
                          &panel, &lcd[0], &lcd[1], &lcd[2], &lcd[3], &lcd[4], &lcd[5], &mhz, &x, &y, &flags, &extra) == 11 &&
                   panel >= 0 && panel <= 2 && mhz >= 1 && mhz <= 40 &&
                   x >= 0 && x <= 255 && y >= 0 && y <= 255 && flags >= 0 && flags <= 63) {
            for (int i = 0; i < LCD_PIN_COUNT; ++i) {
                if (lcd[i] < -1 || lcd[i] > 33) { reply("ERR CONFIG"); return true; }
                next.lcd_pins[i] = lcd[i];
            }
            next.panel = panel;
            next.spi_mhz = mhz;
            next.x_gap = x;
            next.y_gap = y;
            next.display_flags = flags;
        } else if (sscanf(args, "KEYS %3d %3d %3d %3d %c", &keys[0], &keys[1], &keys[2], &flags, &extra) == 4 &&
                   flags >= 0 && flags <= 63) {
            for (int i = 0; i < 3; ++i) {
                if (keys[i] < -1 || keys[i] > 39) { reply("ERR CONFIG"); return true; }
                next.key_pins[i] = keys[i];
            }
            next.key_flags = flags;
        } else {
            reply("ERR CONFIG");
            return true;
        }
        if ((!config_ready && !reset) || !config_valid(&next)) {
            reply("ERR CONFIG");
        } else if ((config_ready && !memcmp(&saved_config, &next, sizeof(next))) ||
                   config_save(flash, &next) == ESP_OK) {
            saved_config = next;
            config_ready = true;
            refresh_menu_config();
            refresh_flash_stats(&ui);
            reply("OK CONFIG REBOOT REQUIRED");
        } else reply("ERR WRITE");
        return true;
    }
    if (strcmp(line, "WIFI") != 0 && strncmp(line, "WIFI ", 5)) return false;
    const char *args = line[4] ? line + 5 : "LIST";
    if (!strcmp(args, "LIST")) {
        char status[50];
        snprintf(status, sizeof(status), "WIFI LIST %u", saved_networks.count);
        reply(status);
        for (int i = 0; i < saved_networks.count; ++i) {
            snprintf(status, sizeof(status), "WIFI %d %s", i + 1, saved_networks.entries[i].ssid);
            reply(status);
        }
        return true;
    }
    if (!strcmp(args, "READ")) {
        if (!networks_ready) { reply("ERR WIFI"); return true; }
        char status[220], ssid[65], password[127];
        snprintf(status, sizeof(status), "WIFI READ %u", saved_networks.count);
        reply(status);
        for (int i = 0; i < saved_networks.count; ++i) {
            const SavedNetwork *entry = &saved_networks.entries[i];
            encode_hex(ssid, entry->ssid, strlen(entry->ssid));
            encode_hex(password, entry->password, strlen(entry->password));
            snprintf(status, sizeof(status), "WIFI SAVED %d %s %s", i + 1, ssid, *password ? password : "-");
            reply(status);
        }
        return true;
    }
    if (update_busy()) { reply("ERR BUSY"); return true; }
    SavedNetworks next = saved_networks;
    int index, destination;
    char extra;
    if (!strcmp(args, "CLEAR")) {
        next.count = 0;
    } else if (!networks_ready) {
        reply("ERR WIFI");
        return true;
    } else if (sscanf(args, "DEL %1d %c", &index, &extra) == 1) {
        if (index < 1 || index > next.count) { reply("ERR WIFI"); return true; }
        memmove(&next.entries[index - 1], &next.entries[index], (next.count - index) * sizeof(SavedNetwork));
        --next.count;
    } else if (sscanf(args, "MOVE %1d %1d %c", &index, &destination, &extra) == 2) {
        if (index < 1 || index > next.count || destination < 1 || destination > next.count) {
            reply("ERR WIFI");
            return true;
        }
        SavedNetwork moved = next.entries[index - 1];
        if (index < destination)
            memmove(&next.entries[index - 1], &next.entries[index], (destination - index) * sizeof(moved));
        else if (index > destination)
            memmove(&next.entries[destination], &next.entries[destination - 1], (index - destination) * sizeof(moved));
        next.entries[destination - 1] = moved;
    } else {
        int replace = -1;
        if (!strncmp(args, "ADD ", 4)) args += 4;
        else if (!strncmp(args, "CHANGE ", 7)) {
            int position = args[7] - '0';
            if (position < 1 || position > next.count || args[8] != ' ') {
                reply("ERR WIFI");
                return true;
            }
            replace = position - 1;
            args += 9; // Consume only one separator to keep leading spaces in the SSID.
        }
        const char *separator = strchr(args, '|');
        size_t ssid = separator ? (size_t)(separator - args) : 0;
        size_t password = separator ? strlen(separator + 1) : 0;
        if (!ssid || ssid > 32 || password > 63 || (password && password < 8)) {
            reply("ERR WIFI");
            return true;
        }
        SavedNetwork entry = {0};
        memcpy(entry.ssid, args, ssid);
        memcpy(entry.password, separator + 1, password);
        for (index = 0; index < next.count && strcmp(next.entries[index].ssid, entry.ssid); ++index) {}
        if (replace >= 0) {
            if (index < next.count && index != replace) { reply("ERR WIFI DUPLICATE"); return true; }
            index = replace;
        } else if (index == next.count) {
            if (next.count == WIFI_SETTINGS_MAX) { reply("ERR WIFI FULL"); return true; }
            ++next.count;
        }
        next.entries[index] = entry;
    }
    if (networks_save(flash, &next) != ESP_OK) reply("ERR WRITE");
    else {
        saved_networks = next;
        networks_ready = true;
        update_set_networks(&saved_networks);
        refresh_menu_config();
        refresh_flash_stats(&ui);
        reply("OK WIFI");
    }
    return true;
}

static void command(char *line)
{
#ifdef FISH_DEV
    fish_ui_log(&ui, true, line);
#endif
    if (strcmp(line, "HELP") == 0) {
        reply("OK INFO, DEVICE, RADIO, RADIO_LINK <side> <row%> <MAC> <key>, RADIO_UNLINK, PORTAL_RANGE <top> <bottom>, CONFIG, CONFIG PUT|BATTERY|DISPLAY|KEYS|REBOOT|RESET, WIFI LIST|READ|ADD|CHANGE|DEL|MOVE|CLEAR, UI, GET, PUT <base> <next>, KEY LEFT|OK|RIGHT|HOLD, LINK LEFT|RIGHT <row%>, UNLINK, SEND <index>, RECEIVE <record> [FAST], RELEASE <record>, HELP");
        return;
    }
#ifdef FISH_QEMU
    if (!strncmp(line,"NICK ",5) && ui.social && line[5] >= '0' && line[5] <= '0'+ui.social->friends && !line[6]) {
        int i = line[5]-'0';
        char status[96];
        snprintf(status,sizeof(status),"NICK %d LAN=%d NAME=%s ALIAS=%s",i,ui.social->nearby[i],
                 ui.social->nick[i],ui.social->alias[i]);
        reply(status);
        return;
    }
    if (!strcmp(line, "SOCIAL") && ui.social) {
        char status[144];
        int own = tank.count, friends = 0;
        for (int i = 0; i < SOCIAL_DEVICES; i++) {
            FishCatalog *c = &ui.social->catalogs[i];
            if (c->owner) friends += c->count;
            else own += c->count;
        }
        snprintf(status, sizeof(status), "SOCIAL ACTIVE=%d WAIT=%d PROMPT=%d FRIENDS=%d OWN=%d OTHER=%d SEARCH=%d FOUND=%d CODE=%06d",
                 ui.social->active, ui.social->waiting, ui.social->prompt, ui.social->friends, own, friends, ui.social->search.active, ui.social->search.count, ui.social->search.code);
        reply(status);
        return;
    }
#endif
    if (strcmp(line, "UI") == 0) {
        char status[96];
        snprintf(status, sizeof(status), "UI %s %s FISH=%d ITEM=%d BATTERY=%d",
                 fish_ui_screen_name(ui.screen), ui.language == FISH_RU ? "RU" : "EN",
                 ui.fish, ui.screen == FISH_HOME ? ui.tab :
                 ui.screen == FISH_ACTIONS ? ui.action : ui.screen == FISH_FISHING ? (int)ui.fishing.phase : ui.cursor, battery_percent);
        reply(status);
        return;
    }
    if (strncmp(line, "KEY ", 4) == 0) {
        FishKey key;
        if (!fish_ui_parse_key(line + 4, &key)) { reply("ERR KEY"); return; }
        if (!apply_key(key)) { reply("ERR WRITE"); return; }
        char response[20];
        snprintf(response, sizeof(response), "OK KEY %.5s", line + 4);
        reply(response);
        return;
    }
    if (!strncmp(line,"CLOCK ",6)) {
        long long epoch;
        int offset;
        if (sscanf(line+6,"%lld %d",&epoch,&offset) != 2 || epoch<1700000000 || epoch>4102444800LL ||
            offset < -720 || offset > 840) reply("ERR CLOCK");
        else {
            clock_offset = epoch - esp_timer_get_time()/1000000;
            utc_offset = offset;
            reply("OK CLOCK");
        }
        return;
    }
    if (!strcmp(line,"GUIDE")) {
        char result[96];
        int count=0, best=0;
        for(int i=0;i<FISH_SPECIES;++i) {
            count += !!ui.book.colors[i];
            if (ui.book.grams[i]>best) best=ui.book.grams[i];
        }
        snprintf(result,sizeof(result),"GUIDE %d/%d BEST=%d NIGHT=%d",count,FISH_SPECIES,best,ui.clock.night);
        reply(result);
        return;
    }
    if (strcmp(line, "INFO") == 0) {
        char status[96];
        FishPanel panel = fish_panel(active_config.panel);
        snprintf(status, sizeof(status), "INFO FISHERY/1 ESP32 ST7789 %dx%d NVS=%s",
                 panel.width, panel.height, storage_ready ? "OK" : "ERROR");
        reply(status);
        return;
    }
    if (strcmp(line, "DEVICE") == 0) {
        char status[120];
        refresh_flash_stats(&ui);
        snprintf(status, sizeof(status), "DEVICE FW=%s UUID=%s USED=%d FREE=%d",
                 esp_app_get_description()->version, ui.uuid[0] ? ui.uuid : "-",
                 ui.flash_used, ui.flash_free);
        reply(status);
        return;
    }
    if (radio_command(line)) return;
    if (flash_open && settings_command(line)) return;
    if (!storage_ready) {
        reply("ERR STORAGE_UNAVAILABLE");
        return;
    }
    if (transfer_command(line)) return;
    if (strcmp(line, "GET") == 0) {
        char snapshot[FISH_SNAPSHOT_CAP];
        fish_encode(&tank, snapshot);
        reply(snapshot);
    } else if (strncmp(line, "PUT ", 4) == 0) {
        if (passage.side || radio_journal.outgoing.kind || ui.screen == FISH_FISHING) { reply("ERR BUSY"); return; }
        char *previous = line + 4;
        char *next_text = strchr(previous, ' ');
        if (!next_text) { reply("ERR FORMAT"); return; }
        *next_text++ = 0;
        Tank next;
        if (!fish_decode(next_text, &next)) { reply("ERR FORMAT"); return; }
        char current[FISH_SNAPSHOT_CAP];
        fish_encode(&tank, current);
        if (strcmp(previous, current) != 0) { reply("ERR STALE"); return; }
        if (strcmp(next_text, current) == 0) { reply("OK SAVED"); return; }
        esp_err_t error = save(&next);
        if (error != ESP_OK) {
            storage_ready = false;
            ESP_LOGE(tag, "NVS write failed: %s", esp_err_to_name(error));
            reply("ERR WRITE");
            return;
        }
        reply("OK SAVED");
    } else {
        reply("ERR COMMAND");
    }
}

static void poll_serial(void)
{
    static char line[2 * FISH_SNAPSHOT_CAP + 8];
    static size_t length;
    static bool bad;
    char chunk[128];
    int count = uart_read_bytes(UART_NUM_0, chunk, sizeof(chunk), 0);
    for (int i = 0; i < count; ++i) {
        char ch = chunk[i];
        if (ch == '\r' || ch == '\n') {
            if (bad) reply("ERR LINE");
            else if (length) { line[length] = 0; command(line); }
            length = 0;
            bad = false;
        } else if ((unsigned char)ch < 32 || (unsigned char)ch == 127 || length == sizeof(line) - 1) {
            bad = true;
        } else if (!bad) {
            line[length++] = ch;
        }
    }
}

#ifndef FISH_QEMU
static bool on_transfer(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *event, void *context)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(transferred, &woken);
    return woken == pdTRUE;
}

static esp_lcd_panel_handle_t init_display(FishPanel display)
{
    transferred = xSemaphoreCreateBinary();
    configASSERT(transferred);
    const spi_bus_config_t bus = {
        .sclk_io_num = active_config.lcd_pins[LCD_PIN_SCLK], .mosi_io_num = active_config.lcd_pins[LCD_PIN_MOSI], .miso_io_num = -1,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = display.width * LCD_BAND_ROWS * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO));
    const esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = active_config.lcd_pins[LCD_PIN_DC], .cs_gpio_num = active_config.lcd_pins[LCD_PIN_CS], .pclk_hz = active_config.spi_mhz * 1000000,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8, .spi_mode = 0, .trans_queue_depth = 1,
    };
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_SPI_HOST, &io_config, &io));
    const esp_lcd_panel_io_callbacks_t callbacks = {.on_color_trans_done = on_transfer};
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(io, &callbacks, NULL));
    const esp_lcd_panel_dev_config_t config = {
        .reset_gpio_num = active_config.lcd_pins[LCD_PIN_RST], .rgb_ele_order = active_config.display_flags & LCD_BGR ? LCD_RGB_ELEMENT_ORDER_BGR : LCD_RGB_ELEMENT_ORDER_RGB, .bits_per_pixel = 16,
    };
    esp_lcd_panel_handle_t panel;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, (active_config.display_flags & LCD_INVERT) != 0));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, display.swap_xy));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, display.mirror_x, display.mirror_y));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, display.x_gap, display.y_gap));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
    if (active_config.lcd_pins[LCD_PIN_BL] >= 0) {
        ESP_ERROR_CHECK(gpio_set_direction(active_config.lcd_pins[LCD_PIN_BL], GPIO_MODE_OUTPUT));
        ESP_ERROR_CHECK(gpio_set_level(active_config.lcd_pins[LCD_PIN_BL], (active_config.display_flags & LCD_BL_LOW) == 0));
    }
    return panel;
}
#else
// Register layout of the Espressif QEMU RGB framebuffer.
enum { QEMU_BAND_ROWS = 64 };
static volatile uint32_t *const lcd = (void *)0x21000000;
static uint32_t *const framebuffer = (void *)0x20000000;

// RGB565 channel replication has no cross-byte carries. Expand the two
// halves independently once at startup instead of shifting every pixel.
static uint32_t low_rgb[256], high_rgb[256];
static uint32_t expand_rgb(uint16_t pixel)
{
    uint32_t r = pixel >> 11, g = (pixel >> 5) & 63, b = pixel & 31;
    return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (b << 3 | b >> 2);
}

static void init_virtual_display(FishPanel display)
{
    ESP_ERROR_CHECK(REG_READ(SYSCON_DATE_REG - 4) == 0x51454d55 ? ESP_OK : ESP_ERR_NOT_SUPPORTED);
    lcd[1] = ((uint32_t)display.width << 16) | display.height;
    // QEMU's display surface requires a four-byte-aligned stride, including at 135 pixels.
    lcd[6] = 32;
    for (int i=0;i<256;++i) {
        low_rgb[i] = expand_rgb(i);
        high_rgb[i] = expand_rgb(i<<8);
    }
}

static void refresh_virtual_display(FishPanel display, double now, double time, uint16_t *pixels)
{
    if (lcd[5] || !display_changed(now)) return;
    for (int y = 0; y < display.height; y += QEMU_BAND_ROWS) {
        int rows = display.height - y < QEMU_BAND_ROWS ? display.height - y : QEMU_BAND_ROWS;
        render_band(display, y, rows, now, time, pixels);
        uint32_t *target = framebuffer + y * display.width;
        for (int i = 0; i < display.width * rows; ++i) {
            uint16_t pixel = pixels[i];
            target[i] = pixel ? low_rgb[pixel & 255] | high_rgb[pixel >> 8] : 0;
        }
    }
    lcd[2] = 0;
    lcd[3] = ((uint32_t)display.width << 16) | display.height;
    lcd[4] = (uint32_t)framebuffer;
    lcd[5] = 1;
}
#endif

void app_main(void)
{
    const uart_config_t uart = {
        .baud_rate = SERIAL_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
    };
    ESP_ERROR_CHECK(uart_param_config(UART_NUM_0, &uart));
    ESP_ERROR_CHECK(uart_driver_install(UART_NUM_0, SERIAL_RX_BYTES, 0, 0, NULL, 0));
    esp_err_t error = load();
    storage_ready = error == ESP_OK;
    if (storage_ready) ESP_LOGI(tag, "Loaded %d fish from NVS", tank.count);
    else ESP_LOGE(tag, "Collection unavailable: %s", esp_err_to_name(error));
    load_config();
    ui = fish_ui_init(active_config.flags & CFG_LANG_RU ? FISH_RU : FISH_EN);
    ui.fishing.rng = esp_random() | 1;
#ifdef FISH_DEV
    ui.readers = &readers;
#endif
    refresh_menu_config();
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *running = esp_ota_get_running_partition();
    ui.sdk = app->idf_ver;
    ui.build_date = app->date;
    ui.build_time = app->time;
    ui.active_panel = active_config.panel;
    ui.baud = SERIAL_BAUD;
    if (running) {
        ui.partition = running->label;
        ui.app_address = running->address;
        ui.app_capacity = running->size;
    }
#ifdef FISH_QEMU
    ui.virtual_device = true;
#endif
    if (storage_ready) {
        error = read_device_id(ui.uuid);
        size_t bytes = sizeof(stored_book);
        if (nvs_get_blob(flash,"guide1",&stored_book,&bytes) == ESP_OK && bytes == sizeof(stored_book))
            ui.book = stored_book;
        for (int i=0;i<tank.count;++i) fish_discover(&ui.book,&tank.items[i],false);
        if (nvs_get_u32(flash,"hour",&last_hour) != ESP_OK) last_hour = 9;
        fallback_hour = last_hour;
        if (error == ESP_OK) ui.social = social_init(flash,&ui.book);
        if (error != ESP_OK) ESP_LOGE(tag, "Device UUID unavailable: %s", esp_err_to_name(error));
        refresh_flash_stats(&ui);
        ui.update = update_status();
    }

    FishPanel display = fish_panel(active_config.panel);
    fish_assign_routes(&tank, display.width, display.height, arrivals);
#ifdef FISH_QEMU
    init_virtual_display(display);
#else
    display.x_gap = active_config.x_gap;
    display.y_gap = active_config.y_gap;
    display.swap_xy = (active_config.display_flags & LCD_SWAP) != 0;
    display.mirror_x = (active_config.display_flags & LCD_MIRROR_X) != 0;
    display.mirror_y = (active_config.display_flags & LCD_MIRROR_Y) != 0;
    esp_lcd_panel_handle_t panel = init_display(display);
    init_buttons();
#endif
    if (active_config.flags & CFG_BATTERY) {
#ifdef FISH_QEMU
        battery_percent = active_config.battery_value;
#else
        if (active_config.flags & CFG_BATTERY_FIXED) battery_percent = active_config.battery_value;
        else init_battery();
#endif
    }
#ifdef FISH_QEMU
    const int band_rows = QEMU_BAND_ROWS;
#else
    const int band_rows = LCD_BAND_ROWS;
#endif
    uint16_t *pixels = heap_caps_malloc(display.width * band_rows * sizeof(*pixels), MALLOC_CAP_DMA);
    configASSERT(pixels);
    ui.frame = fish_frame_create(); // NULL keeps the low-memory render path.
#ifndef FISH_QEMU
    // Keep a single-buffer fallback for low-memory boards.
    size_t band_bytes = display.width * band_rows * sizeof(*pixels);
    uint16_t *spare = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) > 65536 + band_bytes
        ? heap_caps_malloc(band_bytes,MALLOC_CAP_DMA) : NULL;
#endif
    playback_origin = esp_timer_get_time();
    if (storage_ready) update_confirm_boot();
    reply("READY FISHERY/1");
    while (true) {
        if (storage_ready) ui.update = update_status();
        poll_serial();
        int64_t tick = esp_timer_get_time();
#ifndef FISH_QEMU
        poll_buttons(tick);
        poll_battery(tick);
#endif
        double now = tick / 1000000.0;
        double time = (tick - playback_origin) / 1000000.0;
        update_poll(tick);
#ifndef FISH_QEMU
        ui.online = update_internet_available();
#endif
        world_clock(tick);
        fish_ui_tick(&ui, now);
        save_progress(tick);
        advance_passage(time);
        poll_radio(tick, time);
        if (ui.social) social_poll(tick, &tank);
#ifdef FISH_QEMU
        refresh_virtual_display(display, now, time, pixels);
#else
        if (display_changed(now)) {
            bool pending = false;
            for (int y = 0; y < display.height; y += LCD_BAND_ROWS) {
                int rows = display.height - y < LCD_BAND_ROWS ? display.height - y : LCD_BAND_ROWS;
                render_band(display, y, rows, now, time, pixels);
                for (int i = 0; i < display.width * rows; ++i)
                    pixels[i] = __builtin_bswap16(pixels[i]);
                // SPI owns the previous band until its completion callback.
                if (pending && !xSemaphoreTake(transferred,pdMS_TO_TICKS(LCD_TIMEOUT_MS)))
                    ESP_ERROR_CHECK(ESP_ERR_TIMEOUT);
                ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, display.width, y + rows, pixels));
                pending = spare != NULL;
                if (spare) {
                    uint16_t *sent = pixels;
                    pixels = spare;
                    spare = sent;
                } else if (!xSemaphoreTake(transferred,pdMS_TO_TICKS(LCD_TIMEOUT_MS))) {
                    ESP_ERROR_CHECK(ESP_ERR_TIMEOUT);
                }
            }
            if (pending && !xSemaphoreTake(transferred,pdMS_TO_TICKS(LCD_TIMEOUT_MS)))
                ESP_ERROR_CHECK(ESP_ERR_TIMEOUT);
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(FRAME_DELAY_MS));
    }
}
