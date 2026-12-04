/*
 * SPDX-FileCopyrightText: 2025 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
/* Secure IoT node: DHT11 + light sensor, local 16x2 LCD, MQTT over mutual TLS.
 * Based on the ESP-IDF MQTT mutual authentication example.
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_system.h"
#include "nvs_flash.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "protocol_examples_common.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "mqtt_client.h"
#include "driver/i2c_master.h"

#include "dht11.h"
#include "lcd1602.h"
#include "light_sensor.h"

#define DHT11_PIN        GPIO_NUM_4
#define LIGHT_ADC_CHAN   ADC_CHANNEL_6   /* GPIO34, ADC1 (ADC2 is unusable with Wi-Fi) */
#define LIGHT_INVERT     false            /* set to false if covering the sensor raises the value */
#define I2C_SDA_PIN      GPIO_NUM_21
#define I2C_SCL_PIN      GPIO_NUM_22
#define LCD_I2C_ADDR     0x27            /* some backpacks answer at 0x3F */
#define SENSOR_PERIOD_MS 5000

static const char *TAG = "node1";

extern const uint8_t client_cert_pem_start[] asm("_binary_client_crt_start");
extern const uint8_t client_cert_pem_end[] asm("_binary_client_crt_end");
extern const uint8_t client_key_pem_start[] asm("_binary_client_key_start");
extern const uint8_t client_key_pem_end[] asm("_binary_client_key_end");
extern const uint8_t server_cert_pem_start[] asm("_binary_ca_crt_start");
extern const uint8_t server_cert_pem_end[] asm("_binary_ca_crt_end");

/* Shared between the MQTT event handler and the sensor task */
static esp_mqtt_client_handle_t s_client;
static volatile bool s_mqtt_connected;

static void log_error_if_nonzero(const char *message, int error_code)
{
    if (error_code != 0) {
        ESP_LOGE(TAG, "Last error %s: 0x%x", message, error_code);
    }
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "MQTT_EVENT_CONNECTED");
        s_mqtt_connected = true;
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGI(TAG, "MQTT_EVENT_DISCONNECTED");
        s_mqtt_connected = false;
        break;

    case MQTT_EVENT_PUBLISHED:
        ESP_LOGI(TAG, "MQTT_EVENT_PUBLISHED, msg_id=%d", event->msg_id);
        break;

    case MQTT_EVENT_ERROR:
        ESP_LOGI(TAG, "MQTT_EVENT_ERROR");
        if (event->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            log_error_if_nonzero("reported from esp-tls", event->error_handle->esp_tls_last_esp_err);
            log_error_if_nonzero("reported from tls stack", event->error_handle->esp_tls_stack_err);
            log_error_if_nonzero("captured as transport's socket errno", event->error_handle->esp_transport_sock_errno);
            ESP_LOGI(TAG, "Last errno string (%s)", strerror(event->error_handle->esp_transport_sock_errno));
        }
        break;

    default:
        ESP_LOGD(TAG, "Other event id:%d", event->event_id);
        break;
    }
}

static void publish_int(const char *topic, int value)
{
    char payload[8];
    snprintf(payload, sizeof payload, "%d", value);
    esp_mqtt_client_publish(s_client, topic, payload, 0, 1, 0);
}

/* Reads the sensors, refreshes the LCD and publishes when MQTT is up.
 * Runs on its own, so the local display works even with no network. */
static void sensor_task(void *arg)
{
    lcd1602_t *lcd = arg;   /* NULL if no LCD was found */
    char line[17];          /* 16 characters + '\0' */

    vTaskDelay(pdMS_TO_TICKS(1000));   /* DHT11 needs 1 s after power-up */

    while (1) {
        dht11_reading_t r;
        esp_err_t dht_err = dht11_read(DHT11_PIN, &r);
        int light = 0;
        esp_err_t light_err = light_sensor_read_pct(&light);
        bool online = s_mqtt_connected;

        if (dht_err == ESP_OK) {
            snprintf(line, sizeof line, "T:%dC  H:%d%%", r.temperature_c, r.humidity_pct);
            ESP_LOGI(TAG, "T=%d C  H=%d %%", r.temperature_c, r.humidity_pct);
        } else {
            snprintf(line, sizeof line, "DHT11 error");
            ESP_LOGW(TAG, "DHT11 read failed: %s", esp_err_to_name(dht_err));
        }
        if (lcd) {
            lcd1602_write_line(lcd, 0, line);
        }

        if (light_err == ESP_OK) {
            snprintf(line, sizeof line, "L:%d%%  MQTT:%s", light, online ? "ok" : "--");
            ESP_LOGI(TAG, "L=%d %%", light);
        } else {
            snprintf(line, sizeof line, "L:err  MQTT:%s", online ? "ok" : "--");
            ESP_LOGW(TAG, "Light read failed: %s", esp_err_to_name(light_err));
        }
        if (lcd) {
            lcd1602_write_line(lcd, 1, line);
        }

        /* Publish only valid readings, and only when connected */
        if (online) {
            if (dht_err == ESP_OK) {
                publish_int("sensors/node1/temperature", r.temperature_c);
                publish_int("sensors/node1/humidity", r.humidity_pct);
            }
            if (light_err == ESP_OK) {
                publish_int("sensors/node1/light", light);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(SENSOR_PERIOD_MS));
    }
}

static void mqtt_app_start(void)
{
    const esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = "mqtts://192.168.1.187:8883",
        .broker.verification.common_name = "gateway",
        .broker.verification.certificate = (const char *)server_cert_pem_start,
        .credentials = {
            .client_id = "node1",
            .authentication = {
                .certificate = (const char *)client_cert_pem_start,
                .key = (const char *)client_key_pem_start,
            },
        }
    };
    s_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_client);
}

void app_main(void)
{
    static lcd1602_t lcd;   /* static: must outlive app_main, the task uses it */
    lcd1602_t *lcd_ptr = NULL;

    ESP_LOGI(TAG, "[APP] Startup..");
    ESP_LOGI(TAG, "[APP] IDF version: %s", esp_get_idf_version());
    esp_log_level_set("*", ESP_LOG_INFO);
    ESP_ERROR_CHECK(nvs_flash_init());

    /* 1. Local side first: display and sensors do not depend on the network */
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_SDA_PIN,
        .scl_io_num = I2C_SCL_PIN,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    i2c_master_bus_handle_t bus;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &bus));

    esp_err_t err = lcd1602_init(&lcd, bus, LCD_I2C_ADDR);
    if (err == ESP_OK) {
        lcd_ptr = &lcd;
        lcd1602_write_line(lcd_ptr, 0, "Secure IoT node");
        lcd1602_write_line(lcd_ptr, 1, "Starting...");
    } else {
        ESP_LOGW(TAG, "No LCD at 0x%02x (%s), running without display",
                 LCD_I2C_ADDR, esp_err_to_name(err));
    }

    ESP_ERROR_CHECK(light_sensor_init(LIGHT_ADC_CHAN, LIGHT_INVERT));
    xTaskCreate(sensor_task, "sensors", 4096, lcd_ptr, 5, NULL);

    /* 2. Network: example_connect() blocks until Wi-Fi is up */
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(example_connect());
    mqtt_app_start();
}
