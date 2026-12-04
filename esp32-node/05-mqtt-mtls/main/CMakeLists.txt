idf_component_register(SRCS "app_main.c"
                    PRIV_REQUIRES mqtt esp_wifi nvs_flash dht11 lcd1602 light_sensor esp_driver_i2c
                    INCLUDE_DIRS ".")
