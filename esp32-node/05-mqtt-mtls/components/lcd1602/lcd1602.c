#include "lcd1602.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_rom_sys.h"

/* PCF8574 pin mapping used by most backpacks:
 * P0=RS, P1=RW (kept low: write only), P2=E, P3=backlight, P4..P7=D4..D7 */
#define LCD_RS 0x01
#define LCD_EN 0x04
#define LCD_BL 0x08

#define LCD_COLS       16
#define I2C_TIMEOUT_MS 50

/* HD44780 commands */
#define CMD_CLEAR        0x01
#define CMD_ENTRY_MODE   0x06  /* cursor moves right, no display shift */
#define CMD_DISPLAY_OFF  0x08
#define CMD_DISPLAY_ON   0x0C  /* display on, cursor off, blink off */
#define CMD_FUNCTION_SET 0x28  /* 4-bit bus, 2 lines, 5x8 font */
#define CMD_SET_DDRAM    0x80  /* row 0 starts at 0x00, row 1 at 0x40 */

#define TRY(x) do { esp_err_t err_ = (x); if (err_ != ESP_OK) return err_; } while (0)

static esp_err_t pcf_write(lcd1602_t *lcd, uint8_t data)
{
    data |= lcd->backlight;
    return i2c_master_transmit(lcd->dev, &data, 1, I2C_TIMEOUT_MS);
}

/* Puts 4 bits on D4..D7 and pulses E: the LCD latches on the falling edge. */
static esp_err_t write_nibble(lcd1602_t *lcd, uint8_t nibble, uint8_t rs)
{
    uint8_t data = (uint8_t)((nibble << 4) | rs);
    TRY(pcf_write(lcd, data | LCD_EN));
    esp_rom_delay_us(1);   /* E pulse width >= 450 ns */
    TRY(pcf_write(lcd, data));
    esp_rom_delay_us(50);  /* most instructions take 37 us */
    return ESP_OK;
}

/* In 4-bit mode a byte is sent as two nibbles, high first. */
static esp_err_t send(lcd1602_t *lcd, uint8_t value, uint8_t rs)
{
    TRY(write_nibble(lcd, value >> 4, rs));
    return write_nibble(lcd, value & 0x0F, rs);
}

esp_err_t lcd1602_init(lcd1602_t *lcd, i2c_master_bus_handle_t bus, uint8_t addr)
{
    TRY(i2c_master_probe(bus, addr, I2C_TIMEOUT_MS));

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 100000,
    };
    TRY(i2c_master_bus_add_device(bus, &cfg, &lcd->dev));
    lcd->backlight = LCD_BL;

    /* Datasheet "initializing by instruction", 4-bit interface */
    vTaskDelay(pdMS_TO_TICKS(50));     /* > 40 ms after Vcc rises */
    TRY(pcf_write(lcd, 0));
    TRY(write_nibble(lcd, 0x03, 0));
    esp_rom_delay_us(4500);            /* > 4.1 ms */
    TRY(write_nibble(lcd, 0x03, 0));
    esp_rom_delay_us(150);             /* > 100 us */
    TRY(write_nibble(lcd, 0x03, 0));
    TRY(write_nibble(lcd, 0x02, 0));   /* switch to 4-bit */

    TRY(send(lcd, CMD_FUNCTION_SET, 0));
    TRY(send(lcd, CMD_DISPLAY_OFF, 0));
    TRY(send(lcd, CMD_CLEAR, 0));
    esp_rom_delay_us(2000);            /* clear takes 1.52 ms */
    TRY(send(lcd, CMD_ENTRY_MODE, 0));
    return send(lcd, CMD_DISPLAY_ON, 0);
}

esp_err_t lcd1602_write_line(lcd1602_t *lcd, uint8_t row, const char *text)
{
    if (lcd == NULL || text == NULL || row > 1) {
        return ESP_ERR_INVALID_ARG;
    }
    TRY(send(lcd, CMD_SET_DDRAM | (row ? 0x40 : 0x00), 0));
    for (int i = 0; i < LCD_COLS; i++) {
        char c = *text ? *text++ : ' ';
        TRY(send(lcd, (uint8_t)c, LCD_RS));
    }
    return ESP_OK;
}
