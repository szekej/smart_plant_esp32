#include "pump.h"

#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"

#define PUMP_GPIO GPIO_NUM_25

static const char *TAG = "PUMP";

static esp_timer_handle_t pump_timer;
static bool pump_initialized = false;

// Automatyczne wyłączenie pompy po upływie czasu
static void pump_timer_callback(void *arg)
{
    gpio_set_level(PUMP_GPIO, 0);

    ESP_LOGI(TAG, "Pump automatically stopped");
}

esp_err_t pump_init(void)
{
    gpio_config_t config = {
        .pin_bit_mask = (1ULL << PUMP_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };

    esp_err_t err = gpio_config(&config);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "GPIO configuration failed");
        return err;
    }

    // Domyślnie pompa wyłączona
    gpio_set_level(PUMP_GPIO, 0);

    esp_timer_create_args_t timer_args = {
        .callback = pump_timer_callback,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "pump_timer"
    };

    err = esp_timer_create(&timer_args, &pump_timer);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Timer initialization failed");
        return err;
    }

    pump_initialized = true;

    ESP_LOGI(TAG, "Pump initialized. GPIO25");

    return ESP_OK;
}

esp_err_t pump_start(uint32_t duration_ms)
{
    if (!pump_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    if (duration_ms == 0 ||
        duration_ms > PUMP_MAX_RUNTIME_MS) {
        ESP_LOGW(TAG, "Invalid pump duration: %lu ms",
                 (unsigned long)duration_ms);

        return ESP_ERR_INVALID_ARG;
    }

    // Zatrzymujemy poprzedni timer, jeśli był aktywny
    esp_timer_stop(pump_timer);

    // Uruchamiamy pompę
    gpio_set_level(PUMP_GPIO, 1);

    // Timer przyjmuje czas w mikrosekundach
    esp_err_t err = esp_timer_start_once(
        pump_timer,
        (uint64_t)duration_ms * 1000
    );

    if (err != ESP_OK) {
        gpio_set_level(PUMP_GPIO, 0);

        ESP_LOGE(TAG, "Failed to start pump timer");

        return err;
    }

    ESP_LOGI(TAG, "Pump started for %lu ms",
             (unsigned long)duration_ms);

    return ESP_OK;
}

esp_err_t pump_stop(void)
{
    if (!pump_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    esp_timer_stop(pump_timer);

    gpio_set_level(PUMP_GPIO, 0);

    ESP_LOGI(TAG, "Pump stopped manually");

    return ESP_OK;
}