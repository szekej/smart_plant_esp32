#include "telegram.h"
#include "pump.h"

#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_log.h"

#define PUMP_GPIO GPIO_NUM_25

static const char *TAG = "PUMP";

static esp_timer_handle_t pump_timer;
static bool pump_initialized = false;

static bool pump_error_alert_active = false;

static void pump_notify(const char *message)
{
    esp_err_t err = telegram_notify(message);

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to enqueue pump notification: %s",
            esp_err_to_name(err)
        );
    }
}

static void pump_report_error(const char *message)
{
    if (!pump_error_alert_active) {
        pump_error_alert_active = true;
        pump_notify(message);
    }
}

static void pump_report_recovered(void)
{
    if (pump_error_alert_active) {
        pump_error_alert_active = false;

        pump_notify(
            "Smart Plant: Pump control has recovered and is working again."
        );
    }
}

// Automatyczne wyłączenie pompy po upływie czasu
static void pump_timer_callback(void *arg)
{
    esp_err_t err = gpio_set_level(PUMP_GPIO, 0);

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to stop pump automatically: %s",
            esp_err_to_name(err)
        );

        pump_report_error(
            "Smart Plant: Pump error! Failed to switch off the pump automatically."
        );
        return;
    }

    ESP_LOGI(TAG, "Pump automatically stopped");

    pump_report_recovered();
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
    err = gpio_set_level(PUMP_GPIO, 0);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set initial pump state: %s",
                esp_err_to_name(err));
        return err;
    }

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

    // Zatrzymujemy poprzedni timer, jeśli był aktywny.
    esp_timer_stop(pump_timer);

    // Uruchamiamy pompę.
    esp_err_t err = gpio_set_level(PUMP_GPIO, 1);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start pump: %s",
                 esp_err_to_name(err));

        pump_report_error(
            "Smart Plant: Pump error! Failed to activate the pump."
        );

        return err;
    }

    // Timer przyjmuje czas w mikrosekundach.
    err = esp_timer_start_once(
        pump_timer,
        (uint64_t)duration_ms * 1000
    );

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start pump timer: %s",
                 esp_err_to_name(err));

        esp_err_t stop_err = gpio_set_level(PUMP_GPIO, 0);

        if (stop_err != ESP_OK) {
            ESP_LOGE(
                TAG,
                "CRITICAL: Failed to switch off pump after timer error: %s",
                esp_err_to_name(stop_err)
            );

            pump_report_error(
                "Smart Plant: CRITICAL pump error! Timer failed and pump could not be switched off."
            );
        } else {
            pump_report_error(
                "Smart Plant: Pump error! Failed to start the automatic shut-off timer. Pump was switched off."
            );
        }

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

    // Timer może być już nieaktywny, np. po automatycznym wyłączeniu.
    esp_timer_stop(pump_timer);

    esp_err_t err = gpio_set_level(PUMP_GPIO, 0);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to stop pump: %s",
                 esp_err_to_name(err));

        pump_report_error(
            "Smart Plant: Pump error! Failed to switch off the pump."
        );

        return err;
    }

    ESP_LOGI(TAG, "Pump stopped manually");

    pump_report_recovered();

    return ESP_OK;
}
