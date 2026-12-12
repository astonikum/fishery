#ifndef FISHERY_BOARD_H
#define FISHERY_BOARD_H

#include <stdint.h>

enum {
    CFG_LANG_RU = 1 << 0,
    CFG_BATTERY = 1 << 1,
    CFG_BATTERY_FIXED = 1 << 2,
    LCD_SWAP = 1 << 0,
    LCD_MIRROR_X = 1 << 1,
    LCD_MIRROR_Y = 1 << 2,
    LCD_INVERT = 1 << 3,
    LCD_BGR = 1 << 4,
    LCD_BL_LOW = 1 << 5,
};
enum { LCD_PIN_SCLK, LCD_PIN_MOSI, LCD_PIN_CS, LCD_PIN_DC, LCD_PIN_RST, LCD_PIN_BL, LCD_PIN_COUNT };

typedef struct {
    uint8_t version, flags, panel, display_flags, key_flags;
    int8_t battery_pin;
    uint8_t battery_value, spi_mhz, x_gap, y_gap;
    int8_t lcd_pins[LCD_PIN_COUNT], key_pins[3];
} DeviceConfig;

#endif
