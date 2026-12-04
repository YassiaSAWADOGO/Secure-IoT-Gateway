#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "esp_adc/adc_oneshot.h"

/* Analog light sensor (LDR module, AO pin) on ADC1.
 * ADC2 cannot be used while Wi-Fi is running.
 * invert: true if the output voltage drops when light increases
 * (the case of most LM393 LDR modules). */
esp_err_t light_sensor_init(adc_channel_t channel, bool invert);

/* Relative brightness from 0 (dark) to 100 (bright). Not calibrated in lux. */
esp_err_t light_sensor_read_pct(int *pct);
