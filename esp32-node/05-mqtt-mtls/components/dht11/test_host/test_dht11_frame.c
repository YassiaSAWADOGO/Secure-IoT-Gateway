#include <assert.h>
#include <stdio.h>
#include "dht11_frame.h"

int main(void)
{
    dht11_reading_t r;

    const uint8_t good[5] = {0x2D, 0x00, 0x17, 0x00, 0x44};        /* 45 %RH, 23 °C */
    assert(dht11_decode(good, &r) == DHT11_FRAME_OK);
    assert(r.humidity_pct == 45 && r.temperature_c == 23);

    const uint8_t corrupted[5] = {0x2D, 0x00, 0x18, 0x00, 0x44};   /* one bit flipped */
    assert(dht11_decode(corrupted, &r) == DHT11_FRAME_BAD_CHECKSUM);

    const uint8_t impossible[5] = {0x2D, 0x00, 0x63, 0x00, 0x90};  /* 99 °C, valid checksum */
    assert(dht11_decode(impossible, &r) == DHT11_FRAME_OUT_OF_RANGE);

    puts("All DHT11 frame tests passed");
    return 0;
}
