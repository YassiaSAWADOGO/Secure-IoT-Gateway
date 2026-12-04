#include "light_sensor.h"

#define SAMPLES 8      /* averaging smooths the ADC noise */
#define ADC_MAX 4095   /* 12-bit */

static adc_oneshot_unit_handle_t s_adc;
static adc_channel_t s_channel;
static bool s_invert;

esp_err_t light_sensor_init(adc_channel_t channel, bool invert)
{
    adc_oneshot_unit_init_cfg_t unit_cfg = {
        .unit_id = ADC_UNIT_1,
    };
    esp_err_t err = adc_oneshot_new_unit(&unit_cfg, &s_adc);
    if (err != ESP_OK) {
        return err;
    }

    adc_oneshot_chan_cfg_t chan_cfg = {
        .atten = ADC_ATTEN_DB_12,      /* full 0..3.3 V range */
        .bitwidth = ADC_BITWIDTH_12,
    };
    err = adc_oneshot_config_channel(s_adc, channel, &chan_cfg);
    if (err != ESP_OK) {
        return err;
    }

    s_channel = channel;
    s_invert = invert;
    return ESP_OK;
}

esp_err_t light_sensor_read_pct(int *pct)
{
    if (s_adc == NULL || pct == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    int sum = 0;
    for (int i = 0; i < SAMPLES; i++) {
        int raw;
        esp_err_t err = adc_oneshot_read(s_adc, s_channel, &raw);
        if (err != ESP_OK) {
            return err;
        }
        sum += raw;
    }

    int value = (sum / SAMPLES) * 100 / ADC_MAX;
    *pct = s_invert ? 100 - value : value;
    return ESP_OK;
}
