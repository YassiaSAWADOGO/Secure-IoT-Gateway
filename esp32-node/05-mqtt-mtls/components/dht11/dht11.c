#include "dht11.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

#define DHT11_MIN_INTERVAL_US  (1000 * 1000)  /* datasheet: at least 1 s between reads */
#define DHT11_TIMEOUT_US       100            /* longest expected level is 80 us */
#define DHT11_BIT_THRESHOLD_US 40             /* high ~27 us = 0, ~70 us = 1 */

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_last_read_us;

/* How long (us) the line stays at `level`, or -1 after `timeout_us` */
static int level_duration(gpio_num_t pin, int level, int timeout_us)
{
    int64_t start = esp_timer_get_time();
    while (gpio_get_level(pin) == level) {
        if (esp_timer_get_time() - start > timeout_us) {
            return -1;
        }
    }
    return (int)(esp_timer_get_time() - start);
}

esp_err_t dht11_read(gpio_num_t pin, dht11_reading_t *out)
{
    int64_t now = esp_timer_get_time();
    if (s_last_read_us != 0 && now - s_last_read_us < DHT11_MIN_INTERVAL_US) {
        return ESP_ERR_INVALID_STATE;
    }
    s_last_read_us = now;

    /* Open-drain: we only pull the line low; the pull-up brings it back high */
    gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD);
    gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);

    /* 1. Start signal: low for at least 18 ms (not time-critical, the task may sleep) */
    gpio_set_level(pin, 0);
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t raw[5] = {0};
    esp_err_t err = ESP_OK;

    /* 2. Time-critical part (~4 ms): no interrupt, no task switch on this core */
    portENTER_CRITICAL(&s_mux);
    gpio_set_level(pin, 1);                                    /* release the line */
    if (level_duration(pin, 1, DHT11_TIMEOUT_US) < 0 ||        /* sensor takes over */
        level_duration(pin, 0, DHT11_TIMEOUT_US) < 0 ||        /* response: 80 us low */
        level_duration(pin, 1, DHT11_TIMEOUT_US) < 0) {        /* response: 80 us high */
        err = ESP_ERR_TIMEOUT;
    }
    for (int i = 0; i < 40 && err == ESP_OK; i++) {
        if (level_duration(pin, 0, DHT11_TIMEOUT_US) < 0) {    /* 50 us low before each bit */
            err = ESP_ERR_TIMEOUT;
            break;
        }
        int high = level_duration(pin, 1, DHT11_TIMEOUT_US);   /* its length encodes the bit */
        if (high < 0) {
            err = ESP_ERR_TIMEOUT;
            break;
        }
        raw[i / 8] = (uint8_t)((raw[i / 8] << 1) | (high > DHT11_BIT_THRESHOLD_US));
    }
    portEXIT_CRITICAL(&s_mux);

    if (err != ESP_OK) {
        return err;
    }
    switch (dht11_decode(raw, out)) {
    case DHT11_FRAME_OK:           return ESP_OK;
    case DHT11_FRAME_BAD_CHECKSUM: return ESP_ERR_INVALID_CRC;
    default:                       return ESP_ERR_INVALID_RESPONSE;
    }
}
