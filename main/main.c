#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "driver/i2c_master.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_err.h"

/* ---------------- Pins ---------------- */
#define PIR_GPIO            GPIO_NUM_1
#define RELAY_1             GPIO_NUM_10
#define I2C_SCL             GPIO_NUM_4
#define I2C_SDA             GPIO_NUM_5

/* ---------------- BH1750 ---------------- */
#define BH1750_ADDR         0x23
#define BH1750_POWER_ON     0x01
#define BH1750_CONT_HRES    0x10

/* ---------------- Settings ---------------- */
#define LUX_THRESHOLD           10.0f
#define LIGHT_ON_TIME_US        (15LL * 1000000LL)   /* stay on 15 s after last motion */
#define LUX_READ_INTERVAL_US    (1000000LL)           /* read lux every 1 s while off  */
#define OFF_LOCKOUT_US          (3LL * 1000000LL)     /* ignore PIR 3 s after turning off */
#define PIR_WARMUP_MS           60000
#define SENSOR_RETRY_MS         5000
#define MAX_READ_FAILS          5

/* Active-low relay module */
#define RELAY_ON            0
#define RELAY_OFF           1

static const char *TAG = "SMART_LIGHT";

static i2c_master_bus_handle_t bus = NULL;
static i2c_master_dev_handle_t dev = NULL;

static bool light_on = false;
static bool sensor_ready = false;

/* ---------------- Relay ---------------- */

static void relay_init(void)
{
    gpio_reset_pin(RELAY_1);                /* clear any leftover config */
    gpio_set_level(RELAY_1, RELAY_OFF);     /* latch OFF before enabling output */

    gpio_config_t c = {
        .pin_bit_mask = (1ULL << RELAY_1),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,   /* helps keep line HIGH (OFF) */
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&c));

    gpio_set_level(RELAY_1, RELAY_OFF);
    light_on = false;

    ESP_LOGI(TAG, "Relay forced OFF at startup");
}

static void relay_control(bool state)
{
    gpio_set_level(RELAY_1, state ? RELAY_ON : RELAY_OFF);
    light_on = state;
    ESP_LOGI(TAG, "Light %s", state ? "ON" : "OFF");
}

/* ---------------- PIR ---------------- */

static void pir_init(void)
{
    gpio_config_t c = {
        .pin_bit_mask = (1ULL << PIR_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE
    };
    ESP_ERROR_CHECK(gpio_config(&c));
}

/* ---------------- BH1750 ---------------- */

/* Create I2C bus and device once */
static bool bh1750_bus_init(void)
{
    if (bus == NULL) {
        i2c_master_bus_config_t bc = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = I2C_SDA,
            .scl_io_num = I2C_SCL,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true
        };

        esp_err_t err = i2c_new_master_bus(&bc, &bus);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "I2C bus error: %s", esp_err_to_name(err));
            bus = NULL;
            return false;
        }
    }

    if (dev == NULL) {
        i2c_device_config_t dc = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = BH1750_ADDR,
            .scl_speed_hz = 100000
        };

        esp_err_t err = i2c_master_bus_add_device(bus, &dc, &dev);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "I2C device error: %s", esp_err_to_name(err));
            dev = NULL;
            return false;
        }
    }

    return true;
}

/* Power on the sensor and start continuous high-resolution mode */
static bool bh1750_start(void)
{
    esp_err_t err = i2c_master_probe(bus, BH1750_ADDR, 1000);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BH1750 not responding");
        return false;
    }

    uint8_t cmd = BH1750_POWER_ON;
    err = i2c_master_transmit(dev, &cmd, 1, 1000);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BH1750 power-on error: %s", esp_err_to_name(err));
        return false;
    }

    cmd = BH1750_CONT_HRES;
    err = i2c_master_transmit(dev, &cmd, 1, 1000);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BH1750 mode error: %s", esp_err_to_name(err));
        return false;
    }

    vTaskDelay(pdMS_TO_TICKS(180));   /* first measurement takes up to 180 ms */

    ESP_LOGI(TAG, "BH1750 initialized successfully");
    return true;
}

static bool bh1750_init(void)
{
    if (!bh1750_bus_init()) {
        return false;
    }
    return bh1750_start();
}

static float bh1750_read(void)
{
    if (!sensor_ready) {
        return -1.0f;
    }

    uint8_t d[2];
    esp_err_t err = i2c_master_receive(dev, d, 2, 1000);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "BH1750 read error: %s", esp_err_to_name(err));
        return -1.0f;
    }

    uint16_t raw = ((uint16_t)d[0] << 8) | d[1];
    return raw / 1.2f;
}

/* ---------------- Main ---------------- */

void app_main(void)
{
    /* Relay OFF first, before anything else */
    relay_init();

    ESP_LOGI(TAG, "Smart Lighting System Starting");

    light_on = false;
    sensor_ready = false;

    pir_init();

    /* Keep retrying the light sensor; relay stays OFF meanwhile */
    while (!(sensor_ready = bh1750_init())) {
        ESP_LOGE(TAG, "BH1750 init failed, retrying in %d s", SENSOR_RETRY_MS / 1000);
        vTaskDelay(pdMS_TO_TICKS(SENSOR_RETRY_MS));
    }

    ESP_LOGI(TAG, "PIR warming up for %d seconds", PIR_WARMUP_MS / 1000);
    vTaskDelay(pdMS_TO_TICKS(PIR_WARMUP_MS));

    /* Require PIR LOW before accepting fresh motion */
    if (gpio_get_level(PIR_GPIO) == 1) {
        ESP_LOGI(TAG, "Waiting for PIR to become LOW");
        while (gpio_get_level(PIR_GPIO) == 1) {
            vTaskDelay(pdMS_TO_TICKS(500));
        }
    }

    int64_t last_motion   = 0;
    int64_t last_lux_read = 0;
    int64_t light_off_at  = 0;
    float   lux           = -1.0f;
    int     read_fails    = 0;

    ESP_LOGI(TAG, "System Ready - Fresh Start (light OFF)");

    while (1)
    {
        int64_t now = esp_timer_get_time();
        bool motion = (gpio_get_level(PIR_GPIO) == 1);

        if (motion) {
            last_motion = now;
        }

        if (light_on)
        {
            /* Lux is not read while the light is on (lamp would fool the sensor) */
            if (now - last_motion >= LIGHT_ON_TIME_US)
            {
                relay_control(false);
                ESP_LOGI(TAG, "Motion timeout. Light OFF");

                lux = -1.0f;
                last_lux_read = now;
                light_off_at = now;
            }
        }
        else
        {
            if (now - last_lux_read >= LUX_READ_INTERVAL_US)
            {
                last_lux_read = now;
                lux = bh1750_read();

                if (lux >= 0) {
                    read_fails = 0;
                    ESP_LOGI(TAG, "Ambient Light: %.2f lux (%s)",
                             lux, lux < LUX_THRESHOLD ? "DARK" : "BRIGHT");
                } else {
                    read_fails++;
                    if (read_fails >= MAX_READ_FAILS) {
                        ESP_LOGW(TAG, "BH1750 not reading, restarting sensor");
                        sensor_ready = bh1750_start();
                        read_fails = 0;
                    }
                }
            }

            /* Ignore PIR briefly after switching off (relay noise can retrigger it) */
            bool locked_out = (light_off_at != 0) &&
                              (now - light_off_at < OFF_LOCKOUT_US);

            if (motion && !locked_out && lux >= 0 && lux < LUX_THRESHOLD)
            {
                last_motion = now;
                relay_control(true);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}