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

#define PIR_GPIO GPIO_NUM_1

#define RELAY_1 GPIO_NUM_10
#define RELAY_2 GPIO_NUM_11

#define I2C_SCL GPIO_NUM_4
#define I2C_SDA GPIO_NUM_5

#define BH1750_ADDR 0x23

#define LUX_THRESHOLD 50.0
#define LIGHT_ON_TIME_US (120LL * 1000000LL)

#define RELAY_ON  0
#define RELAY_OFF 1

static const char *TAG = "SMART_LIGHT";

static i2c_master_bus_handle_t bus;
static i2c_master_dev_handle_t dev;

static volatile int64_t last_motion_time = 0;
static volatile bool motion_event = false;

static bool lights_on = false;

static void relay_init(void)
{
    gpio_config_t c = {
        .pin_bit_mask = (1ULL << RELAY_1) | (1ULL << RELAY_2),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };

    ESP_ERROR_CHECK(gpio_config(&c));

    gpio_set_level(RELAY_1, RELAY_OFF);
    gpio_set_level(RELAY_2, RELAY_OFF);
}

static void relay_control(bool state)
{
    gpio_set_level(RELAY_1, state ? RELAY_ON : RELAY_OFF);
    gpio_set_level(RELAY_2, state ? RELAY_ON : RELAY_OFF);

    lights_on = state;

    ESP_LOGI(TAG, "Both corridor lights %s",
             state ? "ON" : "OFF");
}

static void IRAM_ATTR pir_isr_handler(void *arg)
{
    int64_t now = esp_timer_get_time();

    last_motion_time = now;
    motion_event = true;
}

static void pir_init(void)
{
    gpio_config_t c = {
        .pin_bit_mask = (1ULL << PIR_GPIO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_POSEDGE
    };

    ESP_ERROR_CHECK(gpio_config(&c));

    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(
        gpio_isr_handler_add(PIR_GPIO, pir_isr_handler, NULL)
    );
}

static void bh1750_init(void)
{
    i2c_master_bus_config_t bc = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_SDA,
        .scl_io_num = I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true
    };

    ESP_ERROR_CHECK(i2c_new_master_bus(&bc, &bus));

    i2c_device_config_t dc = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BH1750_ADDR,
        .scl_speed_hz = 100000
    };

    ESP_ERROR_CHECK(
        i2c_master_bus_add_device(bus, &dc, &dev)
    );

    uint8_t cmd = 0x10;

    ESP_ERROR_CHECK(
        i2c_master_transmit(dev, &cmd, 1, 1000)
    );

    vTaskDelay(pdMS_TO_TICKS(180));

    ESP_LOGI(TAG, "BH1750 initialized");
}

static float bh1750_read(void)
{
    uint8_t d[2];

    esp_err_t r = i2c_master_receive(dev, d, 2, 1000);

    if (r != ESP_OK) {
        ESP_LOGE(TAG, "BH1750 read failed");
        return -1.0;
    }

    uint16_t raw = ((uint16_t)d[0] << 8) | d[1];

    return raw / 1.2f;
}

void app_main(void)
{
    ESP_LOGI(TAG, "Smart Corridor Lighting System Starting");

    relay_init();
    pir_init();
    bh1750_init();

    vTaskDelay(pdMS_TO_TICKS(30000));

    ESP_LOGI(TAG, "System Ready");

    while (1) {

        int64_t now = esp_timer_get_time();

        if (motion_event) {

            motion_event = false;

            if (!lights_on) {

                float lux = bh1750_read();

                if (lux >= 0 && lux < LUX_THRESHOLD) {

                    ESP_LOGI(TAG,
                             "Dark environment: %.2f lux", lux);

                    relay_control(true);
                }
            }
        }

        if (lights_on) {

            now = esp_timer_get_time();

            int64_t elapsed = now - last_motion_time;

            if (elapsed >= LIGHT_ON_TIME_US) {

                relay_control(false);

                ESP_LOGI(TAG,
                         "Motion timeout. Returning to light sensing.");
            }
        }

        else {

            float lux = bh1750_read();

            if (lux >= 0) {

                ESP_LOGI(TAG, "Ambient Light: %.2f lux", lux);

                if (lux < LUX_THRESHOLD) {
                    ESP_LOGI(TAG, "Environment: DARK");
                } else {
                    ESP_LOGI(TAG, "Environment: BRIGHT");
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }
}



