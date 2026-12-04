#pragma once

#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

/* 16x2 HD44780 character LCD behind a PCF8574 I2C backpack (4-bit mode). */
typedef struct {
    i2c_master_dev_handle_t dev;
    uint8_t backlight;
} lcd1602_t;

/* Probes the address, then runs the HD44780 4-bit init sequence.
 * Returns ESP_ERR_NOT_FOUND if nothing answers at addr. */
esp_err_t lcd1602_init(lcd1602_t *lcd, i2c_master_bus_handle_t bus, uint8_t addr);

/* Writes text on row 0 or 1, padded with spaces; never more than 16 chars. */
esp_err_t lcd1602_write_line(lcd1602_t *lcd, uint8_t row, const char *text);
