#include "freertos/portmacro.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "watering.h"
#include "telegram.h"
#include "pump.h"


// Zabezpieczenie developmentowe.
// 1 = tylko symulacja, 0 = fizyczne sterowanie pompą.
#define WATERING_DRY_RUN 1

// Domyślne progi wilgotności.
#define WATERING_DEFAULT_START_THRESHOLD 30
#define WATERING_DEFAULT_STOP_THRESHOLD  40

// Parametry cyklu podlewania.
#define WATERING_DURATION_MS       3000
#define WATERING_SOAKING_TIME_MS  30000
#define WATERING_COOLDOWN_MS     300000

static const char *TAG = "WATERING";
static portMUX_TYPE state_mux = portMUX_INITIALIZER_UNLOCKED;

#define NVS_NAMESPACE "smart_plant"

#define NVS_KEY_ENABLED "enabled"
#define NVS_KEY_START "start"
#define NVS_KEY_STOP "stop"

static void watering_notify(const char *message)
{
    esp_err_t err = telegram_notify(message);

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to enqueue Telegram notification: %s",
            esp_err_to_name(err)
        );
    }
}

static void watering_notify_start(bool dry_run)
{
    watering_notify(
        dry_run
            ? "Smart Plant: Automatic watering cycle started (DRY RUN). Pump was not activated."
            : "Smart Plant: Automatic watering cycle started."
    );
}

static void watering_notify_finished(bool dry_run)
{
    watering_notify(
        dry_run
            ? "Smart Plant: Watering simulation finished (DRY RUN). Pump was not activated."
            : "Smart Plant: Automatic watering finished."
    );
}

static void watering_notify_low_moisture(int moisture, int threshold)
{
    char message[192];

    snprintf(
        message,
        sizeof(message),
        "Smart Plant: Low soil moisture! Current level: %d%% (start threshold: %d%%).",
        moisture,
        threshold
    );

    watering_notify(message);
}

static void watering_notify_moisture_recovered(int moisture, int threshold)
{
    char message[192];

    snprintf(
        message,
        sizeof(message),
        "Smart Plant: Soil moisture recovered to %d%% (stop threshold: %d%%).",
        moisture,
        threshold
    );

    watering_notify(message);
}

static watering_config_t watering_config = {
    .enabled = false,
    .dry_run = WATERING_DRY_RUN,
    .start_threshold = WATERING_DEFAULT_START_THRESHOLD,
    .stop_threshold = WATERING_DEFAULT_STOP_THRESHOLD
};

static portMUX_TYPE watering_mux = portMUX_INITIALIZER_UNLOCKED;

static watering_state_t watering_state = WATERING_STATE_IDLE;
static bool low_moisture_alert_active = false;

// Czas rozpoczęcia aktualnego stanu.
static int64_t state_started_us = 0;

// ==========================================
// Odczyt konfiguracji z NVS
// ==========================================

static esp_err_t watering_load_config(void)
{
    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        NVS_NAMESPACE,
        NVS_READONLY,
        &handle
    );

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGW(TAG, "No saved configuration - using defaults");
        return ESP_OK;
    }

    if (err != ESP_OK) {
        return err;
    }

    uint8_t enabled;
    uint8_t start_threshold;
    uint8_t stop_threshold;

    err = nvs_get_u8(handle, NVS_KEY_ENABLED, &enabled);

    if (err == ESP_OK) {
        err = nvs_get_u8(handle, NVS_KEY_START, &start_threshold);
    }

    if (err == ESP_OK) {
        err = nvs_get_u8(handle, NVS_KEY_STOP, &stop_threshold);
    }

    nvs_close(handle);

    if (err == ESP_ERR_NVS_NOT_FOUND ||
        err == ESP_ERR_NVS_TYPE_MISMATCH) {

        ESP_LOGW(TAG, "Incomplete or invalid configuration - using defaults");
        return ESP_OK;
    }

    if (err != ESP_OK) {
        return err;
    }

    if (enabled > 1 ||
        start_threshold >= stop_threshold ||
        stop_threshold > 100) {

        ESP_LOGW(TAG, "Invalid saved configuration - using defaults");
        return ESP_OK;
    }

    portENTER_CRITICAL(&watering_mux);

    watering_config.enabled = enabled;
    watering_config.start_threshold = start_threshold;
    watering_config.stop_threshold = stop_threshold;

    portEXIT_CRITICAL(&watering_mux);

    ESP_LOGI(
        TAG,
        "Configuration loaded: enabled=%d, start=%d%%, stop=%d%%",
        enabled,
        start_threshold,
        stop_threshold
    );

    return ESP_OK;
}

// ==========================================
// Inicjalizacja
// ==========================================

esp_err_t watering_init(void)
{
    esp_err_t err = watering_load_config();

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to load configuration: %s",
                 esp_err_to_name(err));
        return err;
    }

    portENTER_CRITICAL(&state_mux);

    watering_state = WATERING_STATE_IDLE;
    state_started_us = 0;

    portEXIT_CRITICAL(&state_mux);

    ESP_LOGI(TAG, "Watering module initialized");

#if WATERING_DRY_RUN
    ESP_LOGW(TAG, "DRY RUN MODE - automatic pump activation disabled");
#endif

    ESP_LOGI(
        TAG,
        "Cycle settings: watering=%d ms, soaking=%d ms, cooldown=%d ms",
        WATERING_DURATION_MS,
        WATERING_SOAKING_TIME_MS,
        WATERING_COOLDOWN_MS
    );

    return ESP_OK;
}

// ==========================================
// Pobieranie konfiguracji
// ==========================================

void watering_get_config(watering_config_t *config)
{
    if (config == NULL) {
        return;
    }

    portENTER_CRITICAL(&watering_mux);
    *config = watering_config;
    portEXIT_CRITICAL(&watering_mux);
}

void watering_get_status(watering_status_t *status)
{
    if (status == NULL) {
        return;
    }

    int64_t now = esp_timer_get_time();
    int64_t started_us;
    watering_state_t current_state;

    // Bezpieczny odczyt stanu z głównego zadania.
    portENTER_CRITICAL(&state_mux);

    current_state = watering_state;
    started_us = state_started_us;

    portEXIT_CRITICAL(&state_mux);

    watering_config_t config;
    watering_get_config(&config);

    status->state = current_state;
    status->enabled = config.enabled;
    status->dry_run = config.dry_run;
    status->remaining_seconds = 0;

    int64_t duration_us = 0;

    switch (current_state) {
        case WATERING_STATE_WATERING:
            duration_us = (int64_t)WATERING_DURATION_MS * 1000;
            break;

        case WATERING_STATE_SOAKING:
            duration_us = (int64_t)WATERING_SOAKING_TIME_MS * 1000;
            break;

        case WATERING_STATE_COOLDOWN:
            duration_us = (int64_t)WATERING_COOLDOWN_MS * 1000;
            break;

        case WATERING_STATE_IDLE:
        default:
            return;
    }

    int64_t elapsed_us = now - started_us;
    int64_t remaining_us = duration_us - elapsed_us;

    if (remaining_us > 0) {
        // Zaokrąglamy w górę, żeby np. 2,3 sekundy pokazać jako 3.
        status->remaining_seconds =
            (int)((remaining_us + 999999) / 1000000);
    }
}

// ==========================================
// Zapis konfiguracji do NVS
// ==========================================

static esp_err_t watering_save_config(
    bool enabled,
    int start_threshold,
    int stop_threshold
)
{
    nvs_handle_t handle;

    esp_err_t err = nvs_open(
        NVS_NAMESPACE,
        NVS_READWRITE,
        &handle
    );

    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_u8(handle, NVS_KEY_ENABLED, enabled ? 1 : 0);

    if (err == ESP_OK) {
        err = nvs_set_u8(handle, NVS_KEY_START, (uint8_t)start_threshold);
    }

    if (err == ESP_OK) {
        err = nvs_set_u8(handle, NVS_KEY_STOP, (uint8_t)stop_threshold);
    }

    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }

    nvs_close(handle);

    return err;
}

// ==========================================
// Zmiana konfiguracji
// ==========================================

esp_err_t watering_set_config(
    bool enabled,
    int start_threshold,
    int stop_threshold
)
{
    if (start_threshold < 0 ||
        start_threshold > 100 ||
        stop_threshold < 0 ||
        stop_threshold > 100 ||
        start_threshold >= stop_threshold) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = watering_save_config(
        enabled,
        start_threshold,
        stop_threshold
    );

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to save configuration: %s",
                esp_err_to_name(err));
        return err;
    }

    portENTER_CRITICAL(&watering_mux);

    watering_config.enabled = enabled;
    watering_config.start_threshold = start_threshold;
    watering_config.stop_threshold = stop_threshold;

    portEXIT_CRITICAL(&watering_mux);

    ESP_LOGI(
        TAG,
        "Configuration updated: enabled=%d, start=%d%%, stop=%d%%",
        enabled,
        start_threshold,
        stop_threshold
    );

    return ESP_OK;
}


// ==========================================
// Pomocnicza funkcja zmiany stanu
// ==========================================

static void watering_change_state(watering_state_t new_state)
{
    portENTER_CRITICAL(&state_mux);

    watering_state = new_state;
    state_started_us = esp_timer_get_time();

    portEXIT_CRITICAL(&state_mux);
}

// ==========================================
// Główna logika automatycznego podlewania
// ==========================================

void watering_process(int moisture)
{
    watering_config_t config;

    watering_get_config(&config);

    int64_t now = esp_timer_get_time();

    // Powiadomienia o zmianach wilgotności.
    if (moisture >= 0 && moisture <= 100) {

        if (moisture < config.start_threshold &&
            !low_moisture_alert_active) {

            low_moisture_alert_active = true;

            watering_notify_low_moisture(
                moisture,
                config.start_threshold
            );
        }
        else if (moisture >= config.stop_threshold &&
                low_moisture_alert_active) {

            low_moisture_alert_active = false;

            watering_notify_moisture_recovered(
                moisture,
                config.stop_threshold
            );
        }
    }
    // Automatyka wyłączona.
    if (!config.enabled) {

        if (watering_state == WATERING_STATE_WATERING &&
            !config.dry_run) {
            pump_stop();
        }

        if (watering_state != WATERING_STATE_IDLE) {
            ESP_LOGI(TAG, "Automatic watering disabled - cycle cancelled");
        }

        if (watering_state != WATERING_STATE_IDLE) {
            watering_change_state(WATERING_STATE_IDLE);
        }

        return;
    }

    switch (watering_state) {

        // ----------------------------------
        // IDLE - oczekiwanie na suchą glebę
        // ----------------------------------

        case WATERING_STATE_IDLE:

            if (moisture < config.start_threshold) {

                ESP_LOGI(
                    TAG,
                    "Moisture below threshold: %d%%",
                    moisture
                );

#if WATERING_DRY_RUN
                ESP_LOGW(
                    TAG,
                    "DRY RUN: watering would start for %d ms",
                    WATERING_DURATION_MS
                );
#else
                if (pump_start(WATERING_DURATION_MS) != ESP_OK) {
                    ESP_LOGE(TAG, "Pump start failed");
                    break;
                }
#endif

                watering_change_state(WATERING_STATE_WATERING);
                watering_notify_start(config.dry_run);
            }

            break;


        // ----------------------------------
        // WATERING - symulacja podlewania
        // ----------------------------------

        case WATERING_STATE_WATERING:

            if (now - state_started_us >=
                (int64_t)WATERING_DURATION_MS * 1000) {

#if !WATERING_DRY_RUN
                if (pump_stop() != ESP_OK) {
                    ESP_LOGE(TAG, "Pump stop failed");
                }
#endif

                ESP_LOGI(
                    TAG,
                    "Watering finished - starting soaking period"
                );

                watering_change_state(WATERING_STATE_SOAKING);
                watering_notify_finished(config.dry_run);
            }

            break;


        // ----------------------------------
        // SOAKING - czas wchłaniania wody
        // ----------------------------------

        case WATERING_STATE_SOAKING:

            if (now - state_started_us >=
                (int64_t)WATERING_SOAKING_TIME_MS * 1000) {

                ESP_LOGI(
                    TAG,
                    "Soaking finished - starting cooldown"
                );

                watering_change_state(WATERING_STATE_COOLDOWN);
            }

            break;


        // ----------------------------------
        // COOLDOWN - przerwa między cyklami
        // ----------------------------------

        case WATERING_STATE_COOLDOWN:

            if (now - state_started_us >=
                (int64_t)WATERING_COOLDOWN_MS * 1000) {

                ESP_LOGI(
                    TAG,
                    "Cooldown finished - system ready"
                );

                watering_change_state(WATERING_STATE_IDLE);
            }

            break;
    }
}