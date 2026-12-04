#pragma once
#include "esp_err.h"
#include "driver/gpio.h"
#include "dht11_frame.h"

/* Reads the sensor on `pin`. Blocks about 25 ms.
 * Returns ESP_OK, ESP_ERR_TIMEOUT (no or broken answer),
 * ESP_ERR_INVALID_CRC (corrupted frame), ESP_ERR_INVALID_RESPONSE (impossible value),
 * or ESP_ERR_INVALID_STATE (called less than 1 s after the previous read). */
esp_err_t dht11_read(gpio_num_t pin, dht11_reading_t *out);
