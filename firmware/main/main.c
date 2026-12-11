#include "aquarium.h"
#include "update.h"
#include "bootloader_random.h"
#include "esp_app_desc.h"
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
#include <string.h>

// Board configuration. Build flags can override the panel and battery switches.
#ifndef FISH_PANEL
#define FISH_PANEL 0                 // ST7789: 0 = 240x240, 1 = 135x240, 2 = 172x320.
#endif
#ifndef FISH_BATTERY
#define FISH_BATTERY 0               // 1 enables the battery badge and ADC on real hardware.
#endif
#define FISH_INITIAL_LANGUAGE FISH_EN  // Used until a language is saved in NVS.

// SPI display wiring and timing. Set backlight GPIO to -1 when controlled externally.
enum { PIN_SCLK = 18, PIN_MOSI = 23, PIN_CS = 5, PIN_DC = 16, PIN_RST = 17,
       PIN_BL = 21, LCD_BL_ON = 1, LCD_INVERT = 1, LCD_SPI_HOST = SPI2_HOST,
       LCD_SPI_HZ = 24000000, LCD_BAND_ROWS = 16, LCD_TIMEOUT_MS = 500 };
#define LCD_COLOR_ORDER LCD_RGB_ELEMENT_ORDER_RGB  // Select BGR if the module swaps red and blue.
// Set an offset or orientation to override the panel profile. -1 keeps its default.
enum { LCD_X_GAP = -1, LCD_Y_GAP = -1, LCD_SWAP_XY = -1, LCD_MIRROR_X = -1, LCD_MIRROR_Y = -1 };

// Connect these active-low buttons to ground. Use -1 for an unused input.
enum { PIN_LEFT = 25, PIN_OK = 26, PIN_RIGHT = 27,
       KEY_DEBOUNCE_MS = 25, KEY_HOLD_MS = 550, FRAME_DELAY_MS = 10,
       SERIAL_BAUD = 115200, SERIAL_RX_BYTES = 4096 };

// 1S Li-ion estimate. Never wire the cell directly to an ADC pin.
// Set the actual resistor values and empty/full cell voltages for your board.
// Default input: GPIO34 / ADC1_CH6 with a 1:1 divider. For QEMU, use a fixed sample.
#if FISH_BATTERY && !defined(FISH_QEMU)
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
enum { BATTERY_ADC_CHANNEL = ADC_CHANNEL_6, BATTERY_DIVIDER_HIGH_OHM = 47000,
       BATTERY_DIVIDER_LOW_OHM = 47000, BATTERY_EMPTY_MV = 3300, BATTERY_FULL_MV = 4200,
       BATTERY_SAMPLE_MS = 1000, BATTERY_SAMPLES = 8, BATTERY_DEFAULT_VREF_MV = 1100 };
#endif
#ifndef BATTERY_QEMU_PERCENT
#define BATTERY_QEMU_PERCENT FISH_VIRTUAL_BATTERY_PERCENT  // Simulated charge, independent of the physical ADC.
#endif

static const char *tag = "fishery";
static Tank tank;
static nvs_handle_t flash;
static bool storage_ready;
static FishUI ui;
static int battery_percent = -1;
static int64_t playback_origin;
static FishPassage passage;
static FishArrival arrivals[FISH_MAX];
static int link_side, link_percent;
static bool exported;
#ifndef FISH_QEMU
static SemaphoreHandle_t transferred;
#endif

static esp_err_t save(const Tank *next)
{
    char snapshot[FISH_SNAPSHOT_CAP];
    fish_encode(next, snapshot);
    esp_err_t error = nvs_set_blob(flash, "snapshot", snapshot, strlen(snapshot) + 1);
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
    }
    return error;
}

static esp_err_t load(void)
{
    esp_err_t error = nvs_flash_init_partition("fishery");
    if (error != ESP_OK) return error;
    error = nvs_open_from_partition("fishery", "aquarium", NVS_READWRITE, &flash);
    if (error != ESP_OK) return error;
    char snapshot[FISH_SNAPSHOT_CAP];
    size_t size = sizeof(snapshot);
    error = nvs_get_blob(flash, "snapshot", snapshot, &size);
    if (error == ESP_ERR_NVS_NOT_FOUND) {
        Tank demo;
        fish_demo(&demo);
        return save(&demo);
    }
    if (error != ESP_OK) return error;
    if (size == 0 || snapshot[size - 1] != '\0' ||
        strlen(snapshot) + 1 != size || !fish_decode(snapshot, &tank)) return ESP_ERR_INVALID_STATE;
    return ESP_OK;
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

static void reply(const char *text)
{
    uart_write_bytes(UART_NUM_0, text, strlen(text));
    uart_write_bytes(UART_NUM_0, "\r\n", 2);
}

static bool start_send(int index, bool solo)
{
    double time = (esp_timer_get_time() - playback_origin) / 1000000.0;
    double clearance = fish_passage_clearance(&tank.items[index]);
    FishPanel panel = fish_panel(FISH_PANEL);
    double travel = solo ? clearance + 12 / FISH_SWIM_SPEED
                         : fish_passage_wait(&tank, index, panel.width, panel.height, link_side, time,
                                             arrivals, false, NULL);
    if (travel < 0) return false;
    double start = time + fmax(0, travel - clearance - 2.75);
    int start_y = -1;
    if (!solo) fish_passage_wait(&tank, index, panel.width, panel.height, link_side, start,
                                 arrivals, false, &start_y);
    exported = false;
    passage = (FishPassage){index, link_side, false, time + travel, link_percent / 100.0, solo,
                            solo ? time : start, start_y, 0};
    return true;
}

static const FishPassage *visible_passage(double time)
{
    return passage.side && time >= passage.start && !(passage.solo && !passage.incoming && exported)
        ? &passage : NULL;
}

static void render_band(FishPanel display, int y, int rows, double now, double time, uint16_t *pixels)
{
    const FishPassage *active = visible_passage(time);
    fish_ui_render_routes(&ui, &tank, display.width, display.height, y, rows, now, time,
                         battery_percent, esp_app_get_description()->version, active, arrivals, pixels);
    if (link_side && ui.screen == FISH_AQUARIUM && (!active || !active->solo)) {
        int center = (link_percent * (display.height - 1) + 50) / 100;
        fish_draw_portal(display.width, display.height, y, rows, link_side, center - 10, center + 11, time, pixels);
    }
}

static bool apply_key(FishKey key)
{
    if (passage.side) return true;
    static Tank next;
    next = tank;
    FishUI next_ui = ui;
    double now = esp_timer_get_time() / 1000000.0;
    FishUIChange change = fish_ui_key(&next_ui, &next, key, now);
    esp_err_t error = ESP_OK;
    if (change == FISH_UI_TRANSPORT) {
        if (!link_side || !storage_ready || !start_send(next_ui.fish, true)) next_ui.transport_failed_until = now + 1.5;
        ui = next_ui;
        return true;
    }
    if (change != FISH_UI_NAVIGATION && !storage_ready) return false;
    if (change == FISH_UI_UPDATE) {
        update_request(flash);
        next_ui.update = update_status();
    }
    if (next_ui.screen == FISH_DEVICE && ui.screen != FISH_DEVICE) refresh_flash_stats(&next_ui);
    if (change == FISH_UI_SAVE_TANK) error = save(&next);
    if (change == FISH_UI_SAVE_LANGUAGE) {
        error = nvs_set_u8(flash, "language", next_ui.language);
        if (error == ESP_OK) error = nvs_commit(flash);
    }
    if (error != ESP_OK) {
        ESP_LOGE(tag, "Menu write failed: %s", esp_err_to_name(error));
        storage_ready = false;
        return false;
    }
    ui = next_ui;
    return true;
}

#ifndef FISH_QEMU
typedef struct {
    int pin;
    FishKey key;
    bool raw, down, held;
    int64_t changed, pressed;
} Button;

static Button buttons[] = {{.pin = PIN_LEFT, .key = FISH_LEFT},
                           {.pin = PIN_OK, .key = FISH_OK},
                           {.pin = PIN_RIGHT, .key = FISH_RIGHT}};

static void init_buttons(void)
{
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); ++i) {
        if (buttons[i].pin < 0) continue;
        gpio_config_t input = {
            .pin_bit_mask = UINT64_C(1) << buttons[i].pin,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&input));
    }
}

static void poll_buttons(int64_t now)
{
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(*buttons); ++i) {
        Button *button = &buttons[i];
        if (button->pin < 0) continue;
        bool raw = gpio_get_level(button->pin) == 0;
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

#if FISH_BATTERY && !defined(FISH_QEMU)
static adc_oneshot_unit_handle_t battery_adc;
static adc_cali_handle_t battery_calibration;

static void init_battery(void)
{
    const adc_oneshot_unit_init_cfg_t unit = {.unit_id = ADC_UNIT_1};
    const adc_oneshot_chan_cfg_t channel = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    const adc_cali_line_fitting_config_t calibration = {
        .unit_id = ADC_UNIT_1, .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT,
        .default_vref = BATTERY_DEFAULT_VREF_MV,
    };
    esp_err_t error = adc_oneshot_new_unit(&unit, &battery_adc);
    if (error == ESP_OK) error = adc_oneshot_config_channel(battery_adc, BATTERY_ADC_CHANNEL, &channel);
    if (error == ESP_OK) error = adc_cali_create_scheme_line_fitting(&calibration, &battery_calibration);
    if (error != ESP_OK) ESP_LOGW(tag, "Battery indicator unavailable: %s", esp_err_to_name(error));
}

static void poll_battery(int64_t now)
{
    static int64_t next_read;
    if (!battery_calibration || now < next_read) return;
    next_read = now + BATTERY_SAMPLE_MS * 1000;
    int sum = 0, count = 0;
    for (int i = 0; i < BATTERY_SAMPLES; ++i) {
        int raw, mv;
        if (adc_oneshot_read(battery_adc, BATTERY_ADC_CHANNEL, &raw) == ESP_OK &&
            adc_cali_raw_to_voltage(battery_calibration, raw, &mv) == ESP_OK) {
            sum += mv;
            ++count;
        }
    }
    if (!count) { battery_percent = -1; return; }
    int cell_mv = (sum / count) * (BATTERY_DIVIDER_HIGH_OHM + BATTERY_DIVIDER_LOW_OHM) / BATTERY_DIVIDER_LOW_OHM;
    int level = (cell_mv - BATTERY_EMPTY_MV) * 100 / (BATTERY_FULL_MV - BATTERY_EMPTY_MV);
    battery_percent = level < 0 ? 0 : level > 100 ? 100 : level;
}
#endif

static bool transfer_command(const char *line)
{
    const char *args = strchr(line, ' ');
    size_t length = args ? (size_t)(args - line) : strlen(line);
    if (strcmp(line, "UNLINK") == 0) {
        passage.side = link_side = 0;
        reply("OK UNLINKED");
        return true;
    }
    if (length == 4 && strncmp(line, "LINK", length) == 0) {
        char side[6], extra;
        int percent;
        if (passage.side) reply("ERR BUSY");
        else if (!args || sscanf(args, " %5s %3d %c", side, &percent, &extra) != 2 ||
                 percent < 0 || percent > 100 || (strcmp(side, "LEFT") != 0 && strcmp(side, "RIGHT") != 0))
            reply("ERR LINK");
        else {
            link_side = strcmp(side, "LEFT") == 0 ? -1 : 1;
            link_percent = percent;
            reply("OK LINKED");
        }
        return true;
    }

    bool send = length == 4 && strncmp(line, "SEND", length) == 0;
    bool receive = length == 7 && strncmp(line, "RECEIVE", length) == 0;
    bool release = length == 7 && strncmp(line, "RELEASE", length) == 0;
    if (!send && !receive && !release) return false;
    if (!link_side) { reply("ERR UNLINKED"); return true; }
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
        passage = (FishPassage){index, link_side, true, time + clearance, link_percent / 100.0, solo, time, -1, 0};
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
    double clearance = fish_passage_clearance(&tank.items[passage.index]);
    if (passage.incoming) {
        if (time >= passage.center + clearance) passage.side = 0;
    } else if (!exported && time >= passage.center + clearance) {
        Tank single = {.count = 1, .items = {tank.items[passage.index]}};
        char text[FISH_SNAPSHOT_CAP];
        fish_encode(&single, text);
        text[5 + 2 * FISH_GENOME + 1] = 0;
        memcpy(text, "FISH ", 5);
        exported = true;
        reply(text);
    }
}

static void command(char *line)
{
    if (strcmp(line, "HELP") == 0) {
        reply("OK INFO, DEVICE, WIFI <SSID>|<password>, UI, GET, PUT <base> <next>, KEY LEFT|OK|RIGHT|HOLD, LINK LEFT|RIGHT <row%>, UNLINK, SEND <index>, RECEIVE <record> [FAST], RELEASE <record>, HELP");
        return;
    }
    if (strcmp(line, "UI") == 0) {
        char status[96];
        snprintf(status, sizeof(status), "UI %s %s FISH=%d ITEM=%d BATTERY=%d",
                 fish_ui_screen_name(ui.screen), ui.language == FISH_RU ? "RU" : "EN",
                 ui.fish, ui.screen == FISH_HOME ? ui.tab : ui.action, battery_percent);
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
    if (strcmp(line, "INFO") == 0) {
        char status[96];
        FishPanel panel = fish_panel(FISH_PANEL);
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
    if (!storage_ready) {
        reply("ERR STORAGE_UNAVAILABLE");
        return;
    }
    if (strncmp(line, "WIFI ", 5) == 0) {
        if (update_wifi_config(flash, line + 5)) {
            refresh_flash_stats(&ui);
            reply("OK WIFI");
        } else reply("ERR WIFI");
        return;
    }
    if (transfer_command(line)) return;
    if (strcmp(line, "GET") == 0) {
        char snapshot[FISH_SNAPSHOT_CAP];
        fish_encode(&tank, snapshot);
        reply(snapshot);
    } else if (strncmp(line, "PUT ", 4) == 0) {
        if (passage.side) { reply("ERR BUSY"); return; }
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
        } else if (ch < 32 || ch > 126 || length == sizeof(line) - 1) {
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
        .sclk_io_num = PIN_SCLK, .mosi_io_num = PIN_MOSI, .miso_io_num = -1,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = display.width * LCD_BAND_ROWS * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO));
    const esp_lcd_panel_io_spi_config_t io_config = {
        .dc_gpio_num = PIN_DC, .cs_gpio_num = PIN_CS, .pclk_hz = LCD_SPI_HZ,
        .lcd_cmd_bits = 8, .lcd_param_bits = 8, .spi_mode = 0, .trans_queue_depth = 1,
    };
    esp_lcd_panel_io_handle_t io;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_SPI_HOST, &io_config, &io));
    const esp_lcd_panel_io_callbacks_t callbacks = {.on_color_trans_done = on_transfer};
    ESP_ERROR_CHECK(esp_lcd_panel_io_register_event_callbacks(io, &callbacks, NULL));
    const esp_lcd_panel_dev_config_t config = {
        .reset_gpio_num = PIN_RST, .rgb_ele_order = LCD_COLOR_ORDER, .bits_per_pixel = 16,
    };
    esp_lcd_panel_handle_t panel;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &config, &panel));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, LCD_INVERT));
    ESP_ERROR_CHECK(esp_lcd_panel_swap_xy(panel, display.swap_xy));
    ESP_ERROR_CHECK(esp_lcd_panel_mirror(panel, display.mirror_x, display.mirror_y));
    ESP_ERROR_CHECK(esp_lcd_panel_set_gap(panel, display.x_gap, display.y_gap));
    ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
    if (PIN_BL >= 0) {
        ESP_ERROR_CHECK(gpio_set_direction(PIN_BL, GPIO_MODE_OUTPUT));
        ESP_ERROR_CHECK(gpio_set_level(PIN_BL, LCD_BL_ON));
    }
    return panel;
}
#else
// Register layout of the Espressif QEMU RGB framebuffer.
static volatile uint32_t *const lcd = (void *)0x21000000;
static uint32_t *const framebuffer = (void *)0x20000000;

static void init_virtual_display(FishPanel display)
{
    ESP_ERROR_CHECK(REG_READ(SYSCON_DATE_REG - 4) == 0x51454d55 ? ESP_OK : ESP_ERR_NOT_SUPPORTED);
    lcd[1] = ((uint32_t)display.width << 16) | display.height;
    // QEMU's display surface requires a four-byte-aligned stride, including at 135 pixels.
    lcd[6] = 32;
}

static void refresh_virtual_display(FishPanel display, double now, double time, uint16_t *pixels)
{
    if (lcd[5]) return;
    for (int y = 0; y < display.height; y += LCD_BAND_ROWS) {
        int rows = display.height - y < LCD_BAND_ROWS ? display.height - y : LCD_BAND_ROWS;
        render_band(display, y, rows, now, time, pixels);
        uint32_t *target = framebuffer + y * display.width;
        for (int i = 0; i < display.width * rows; ++i) {
            uint32_t red = pixels[i] >> 11;
            uint32_t green = (pixels[i] >> 5) & 63;
            uint32_t blue = pixels[i] & 31;
            target[i] = ((red << 3 | red >> 2) << 16) |
                        ((green << 2 | green >> 4) << 8) | (blue << 3 | blue >> 2);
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
    uint8_t language = FISH_INITIAL_LANGUAGE;
    if (storage_ready) nvs_get_u8(flash, "language", &language);
    ui = fish_ui_init(language);
    if (storage_ready) {
        error = read_device_id(ui.uuid);
        if (error != ESP_OK) ESP_LOGE(tag, "Device UUID unavailable: %s", esp_err_to_name(error));
        refresh_flash_stats(&ui);
        ui.update = update_status();
    }

    FishPanel display = fish_panel(FISH_PANEL);
    fish_assign_routes(&tank, display.width, display.height, arrivals);
#ifdef FISH_QEMU
    init_virtual_display(display);
#else
    if (LCD_X_GAP >= 0) display.x_gap = LCD_X_GAP;
    if (LCD_Y_GAP >= 0) display.y_gap = LCD_Y_GAP;
    if (LCD_SWAP_XY >= 0) display.swap_xy = LCD_SWAP_XY != 0;
    if (LCD_MIRROR_X >= 0) display.mirror_x = LCD_MIRROR_X != 0;
    if (LCD_MIRROR_Y >= 0) display.mirror_y = LCD_MIRROR_Y != 0;
    esp_lcd_panel_handle_t panel = init_display(display);
    init_buttons();
#endif
#ifdef FISH_QEMU
    battery_percent = BATTERY_QEMU_PERCENT;
#elif FISH_BATTERY
    init_battery();
#endif
    uint16_t *pixels = heap_caps_malloc(display.width * LCD_BAND_ROWS * sizeof(*pixels), MALLOC_CAP_DMA);
    configASSERT(pixels);
    playback_origin = esp_timer_get_time();
    if (storage_ready) update_confirm_boot();
    reply("READY FISHERY/1");
    while (true) {
        if (storage_ready) ui.update = update_status();
        poll_serial();
        int64_t tick = esp_timer_get_time();
#ifndef FISH_QEMU
        poll_buttons(tick);
#if FISH_BATTERY
        poll_battery(tick);
#endif
#endif
        double now = tick / 1000000.0;
        double time = (tick - playback_origin) / 1000000.0;
        advance_passage(time);
#ifdef FISH_QEMU
        refresh_virtual_display(display, now, time, pixels);
#else
        for (int y = 0; y < display.height; y += LCD_BAND_ROWS) {
            int rows = display.height - y < LCD_BAND_ROWS ? display.height - y : LCD_BAND_ROWS;
            render_band(display, y, rows, now, time, pixels);
            for (int i = 0; i < display.width * rows; ++i)
                pixels[i] = __builtin_bswap16(pixels[i]);
            ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(panel, 0, y, display.width, y + rows, pixels));
            if (!xSemaphoreTake(transferred, pdMS_TO_TICKS(LCD_TIMEOUT_MS))) ESP_ERROR_CHECK(ESP_ERR_TIMEOUT);
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(FRAME_DELAY_MS));
    }
}
