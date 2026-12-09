// #include <stdio.h>
// #include <stdbool.h>
// #include <stdint.h>

// #include "freertos/FreeRTOS.h"
// #include "freertos/task.h"

// #include "driver/gpio.h"
// #include "driver/i2c_master.h"

// #include "esp_log.h"
// #include "esp_timer.h"
// #include "esp_err.h"

// #define PIR_GPIO GPIO_NUM_1

// #define RELAY_1 GPIO_NUM_10

// #define I2C_SCL GPIO_NUM_4
// #define I2C_SDA GPIO_NUM_5

// #define BH1750_ADDR 0x23

// #define LUX_THRESHOLD 50.0f
// #define LIGHT_ON_TIME_US (30LL * 1000000LL)

// #define RELAY_ON  0
// #define RELAY_OFF 1

// static const char *TAG = "SMART_LIGHT";

// static i2c_master_bus_handle_t bus;
// static i2c_master_dev_handle_t dev;

// static bool light_on = false;
// static bool sensor_ready = false;

// static void relay_init(void)
// {
//     gpio_config_t c = {
//         .pin_bit_mask = (1ULL << RELAY_1),
//         .mode = GPIO_MODE_OUTPUT,
//         .pull_up_en = GPIO_PULLUP_DISABLE,
//         .pull_down_en = GPIO_PULLDOWN_DISABLE,
//         .intr_type = GPIO_INTR_DISABLE
//     };

//     ESP_ERROR_CHECK(gpio_config(&c));

//     gpio_set_level(RELAY_1, RELAY_OFF);
// }

// static void relay_control(bool state)
// {
//     gpio_set_level(RELAY_1, state ? RELAY_ON : RELAY_OFF);

//     light_on = state;

//     ESP_LOGI(TAG, "Corridor light %s",
//              state ? "ON" : "OFF");
// }

// static void pir_init(void)
// {
//     gpio_config_t c = {
//         .pin_bit_mask = (1ULL << PIR_GPIO),
//         .mode = GPIO_MODE_INPUT,
//         .pull_up_en = GPIO_PULLUP_DISABLE,
//         .pull_down_en = GPIO_PULLDOWN_ENABLE,
//         .intr_type = GPIO_INTR_DISABLE
//     };

//     ESP_ERROR_CHECK(gpio_config(&c));
// }

// static bool bh1750_init(void)
// {
//     i2c_master_bus_config_t bc = {
//         .i2c_port = I2C_NUM_0,
//         .sda_io_num = I2C_SDA,
//         .scl_io_num = I2C_SCL,
//         .clk_source = I2C_CLK_SRC_DEFAULT,
//         .glitch_ignore_cnt = 7,
//         .flags.enable_internal_pullup = true
//     };

//     esp_err_t err = i2c_new_master_bus(&bc, &bus);

//     if (err != ESP_OK) {
//         ESP_LOGE(TAG, "I2C bus error: %s",
//                  esp_err_to_name(err));
//         return false;
//     }

//     i2c_device_config_t dc = {
//         .dev_addr_length = I2C_ADDR_BIT_LEN_7,
//         .device_address = BH1750_ADDR,
//         .scl_speed_hz = 100000
//     };

//     err = i2c_master_bus_add_device(bus, &dc, &dev);

//     if (err != ESP_OK) {
//         ESP_LOGE(TAG, "I2C device error: %s",
//                  esp_err_to_name(err));
//         return false;
//     }

//     err = i2c_master_probe(bus, BH1750_ADDR, 1000);

//     if (err != ESP_OK) {
//         ESP_LOGE(TAG, "BH1750 not responding: %s",
//                  esp_err_to_name(err));
//         return false;
//     }

//     uint8_t cmd = 0x10;

//     err = i2c_master_transmit(dev, &cmd, 1, 1000);

//     if (err != ESP_OK) {
//         ESP_LOGE(TAG, "BH1750 transmit error: %s",
//                  esp_err_to_name(err));
//         return false;
//     }

//     vTaskDelay(pdMS_TO_TICKS(180));

//     ESP_LOGI(TAG, "BH1750 initialized successfully");

//     return true;
// }

// static float bh1750_read(void)
// {
//     if (!sensor_ready) {
//         return -1.0f;
//     }

//     uint8_t d[2];

//     esp_err_t err = i2c_master_receive(dev, d, 2, 1000);

//     if (err != ESP_OK) {
//         ESP_LOGE(TAG, "BH1750 read error: %s",
//                  esp_err_to_name(err));
//         return -1.0f;
//     }

//     uint16_t raw = ((uint16_t)d[0] << 8) | d[1];

//     return raw / 1.2f;
// }

// void app_main(void)
// {
//     ESP_LOGI(TAG, "Smart Corridor Lighting System Starting");

//     relay_init();
//     pir_init();

//     sensor_ready = bh1750_init();

//     if (!sensor_ready) {
//         ESP_LOGE(TAG, "BH1750 initialization failed.");
//         ESP_LOGE(TAG, "Lighting automation disabled.");
//         return;
//     }

//     ESP_LOGI(TAG, "PIR warming up...");

//     vTaskDelay(pdMS_TO_TICKS(60000));

//     ESP_LOGI(TAG, "System Ready");

//     int64_t last_motion = 0;
//     int64_t last_lux_read = 0;

//     float lux = -1.0f;

//     while (1) {

//         int64_t now = esp_timer_get_time();

//         bool motion = gpio_get_level(PIR_GPIO);

//         if (motion) {
//             last_motion = now;
//         }

//         if (light_on) {

//             if (now - last_motion >= LIGHT_ON_TIME_US) {

//                 relay_control(false);

//                 lux = -1.0f;

//                 last_lux_read = now;

//                 ESP_LOGI(TAG,
//                          "Motion timeout. Returning to light sensing.");
//             }
//         }

//         else {

//             if (now - last_lux_read >= 1000000LL) {

//                 last_lux_read = now;

//                 lux = bh1750_read();

//                 if (lux >= 0) {

//                     ESP_LOGI(TAG, "Ambient Light: %.2f lux (%s)",
//                              lux,
//                              lux < LUX_THRESHOLD ? "DARK" : "BRIGHT");
//                 }
//             }

//             if (motion && lux >= 0 && lux < LUX_THRESHOLD) {

//                 relay_control(true);
//             }
//         }

//         vTaskDelay(pdMS_TO_TICKS(100));
//     }
// }

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

#define RELAY_1 GPIO_NUM_10
#define RELAY_2 GPIO_NUM_11

void app_main(void)
{
    gpio_reset_pin(RELAY_1);
    gpio_reset_pin(RELAY_2);

    gpio_set_direction(RELAY_1, GPIO_MODE_OUTPUT);
    gpio_set_direction(RELAY_2, GPIO_MODE_OUTPUT);

    while (1)
    {
        gpio_set_level(RELAY_1, 1);
        gpio_set_level(RELAY_2, 1);

        printf("RELAY 1 ON\n");
        gpio_set_level(RELAY_1, 0);
        vTaskDelay(pdMS_TO_TICKS(3000));

        gpio_set_level(RELAY_1, 1);
        printf("RELAY 1 OFF\n");

        vTaskDelay(pdMS_TO_TICKS(1000));

        printf("RELAY 2 ON\n");
        gpio_set_level(RELAY_2, 0);
        vTaskDelay(pdMS_TO_TICKS(3000));

        gpio_set_level(RELAY_2, 1);
        printf("RELAY 2 OFF\n");

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}