#pragma once
#include <stdint.h>

/* DHT11 resolution is 1 °C and 1 %RH: integers are enough */
typedef struct {
    int temperature_c;
    int humidity_pct;
} dht11_reading_t;

typedef enum {
    DHT11_FRAME_OK = 0,
    DHT11_FRAME_BAD_CHECKSUM,
    DHT11_FRAME_OUT_OF_RANGE,
} dht11_frame_status_t;

/* Checks and decodes the 5 bytes sent by the sensor.
 * No hardware access: this function is unit-tested on a PC. */
dht11_frame_status_t dht11_decode(const uint8_t raw[5], dht11_reading_t *out);
