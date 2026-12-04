#include "dht11_frame.h"

dht11_frame_status_t dht11_decode(const uint8_t raw[5], dht11_reading_t *out)
{
    /* Checksum: low 8 bits of the sum of the first four bytes */
    uint8_t sum = (uint8_t)(raw[0] + raw[1] + raw[2] + raw[3]);
    if (sum != raw[4]) {
        return DHT11_FRAME_BAD_CHECKSUM;
    }
    /* DHT11 measures 0-50 °C: reject anything physically impossible */
    if (raw[2] > 60 || raw[0] > 100) {
        return DHT11_FRAME_OUT_OF_RANGE;
    }
    out->humidity_pct = raw[0];
    out->temperature_c = raw[2];
    return DHT11_FRAME_OK;
}
