
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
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

// =====================================================
// KONFIGURACJA
// =====================================================

// 1 = symulacja, 0 = fizyczne sterowanie pompą.
// Nie zmieniaj na 0 przed zakończeniem testów bezpieczeństwa.
#define WATERING_DRY_RUN 0

#define WATERING_DEFAULT_START_THRESHOLD 30
#define WATERING_DEFAULT_STOP_THRESHOLD  40

#define WATERING_DURATION_MS       3000
#define WATERING_SOAKING_TIME_MS  30000
#define WATERING_COOLDOWN_MS     300000

#define NVS_NAMESPACE "smart_plant"

#define NVS_KEY_ENABLED "enabled"
#define NVS_KEY_START   "start"
#define NVS_KEY_STOP    "stop"

static const char *TAG = "WATERING";

// =====================================================
// ZMIENNE GLOBALNE I SYNCHRONIZACJA
// =====================================================

static watering_config_t watering_config = {
    .enabled = false,
    .dry_run = WATERING_DRY_RUN,
    .start_threshold = WATERING_DEFAULT_START_THRESHOLD,
    .stop_threshold = WATERING_DEFAULT_STOP_THRESHOLD
};

static watering_state_t watering_state = WATERING_STATE_IDLE;

static int64_t state_started_us = 0;

static bool low_moisture_alert_active = false;

static portMUX_TYPE watering_mux = portMUX_INITIALIZER_UNLOCKED;
static portMUX_TYPE state_mux = portMUX_INITIALIZER_UNLOCKED;

// Serializuje wykonywanie watering_process() i zmian konfiguracji.
static SemaphoreHandle_t watering_process_mutex = NULL;

// =====================================================
// POWIADOMIENIA TELEGRAM
// =====================================================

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

// =====================================================
// ODCZYT I ZAPIS STANU
// =====================================================

static watering_state_t watering_get_current_state(void)
{
    watering_state_t current_state;

    portENTER_CRITICAL(&state_mux);
    current_state = watering_state;
    portEXIT_CRITICAL(&state_mux);

    return current_state;
}

static int64_t watering_get_state_started_time(void)
{
    int64_t started_us;

    portENTER_CRITICAL(&state_mux);
    started_us = state_started_us;
    portEXIT_CRITICAL(&state_mux);

    return started_us;
}

static void watering_change_state(watering_state_t new_state)
{
    portENTER_CRITICAL(&state_mux);

    watering_state = new_state;
    state_started_us = esp_timer_get_time();

    portEXIT_CRITICAL(&state_mux);

    ESP_LOGI(TAG, "Watering state changed to %d", new_state);
}

// =====================================================
// ODCZYT KONFIGURACJI Z NVS
// =====================================================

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

        ESP_LOGW(
            TAG,
            "Incomplete configuration - using defaults"
        );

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

// =====================================================
// INICJALIZACJA
// =====================================================

esp_err_t watering_init(void)
{
    esp_err_t err = watering_load_config();

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to load configuration: %s",
            esp_err_to_name(err)
        );

        return err;
    }

    watering_process_mutex = xSemaphoreCreateMutex();

    if (watering_process_mutex == NULL) {
        ESP_LOGE(TAG, "Failed to create watering mutex");
        return ESP_ERR_NO_MEM;
    }

    // Tryb DRY RUN jest kontrolowany wyłącznie przez stałą.
    portENTER_CRITICAL(&watering_mux);
    watering_config.dry_run = WATERING_DRY_RUN;
    portEXIT_CRITICAL(&watering_mux);

    portENTER_CRITICAL(&state_mux);

    watering_state = WATERING_STATE_IDLE;
    state_started_us = 0;

    portEXIT_CRITICAL(&state_mux);

    low_moisture_alert_active = false;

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

// =====================================================
// POBIERANIE KONFIGURACJI
// =====================================================

void watering_get_config(watering_config_t *config)
{
    if (config == NULL) {
        return;
    }

    portENTER_CRITICAL(&watering_mux);
    *config = watering_config;
    portEXIT_CRITICAL(&watering_mux);
}

// =====================================================
// POBIERANIE STATUSU
// =====================================================

void watering_get_status(watering_status_t *status)
{
    if (status == NULL) {
        return;
    }

    int64_t now = esp_timer_get_time();

    watering_state_t current_state = watering_get_current_state();
    int64_t started_us = watering_get_state_started_time();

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
        status->remaining_seconds =
            (int)((remaining_us + 999999) / 1000000);
    }
}

// =====================================================
// ZAPIS KONFIGURACJI DO NVS
// =====================================================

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

    err = nvs_set_u8(
        handle,
        NVS_KEY_ENABLED,
        enabled ? 1 : 0
    );

    if (err == ESP_OK) {
        err = nvs_set_u8(
            handle,
            NVS_KEY_START,
            (uint8_t)start_threshold
        );
    }

    if (err == ESP_OK) {
        err = nvs_set_u8(
            handle,
            NVS_KEY_STOP,
            (uint8_t)stop_threshold
        );
    }

    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }

    nvs_close(handle);

    return err;
}

// =====================================================
// ZMIANA KONFIGURACJI
// =====================================================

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

    if (watering_process_mutex == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    if (xSemaphoreTake(
            watering_process_mutex,
            portMAX_DELAY
        ) != pdTRUE) {

        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = watering_save_config(
        enabled,
        start_threshold,
        stop_threshold
    );

    if (err != ESP_OK) {
        ESP_LOGE(
            TAG,
            "Failed to save configuration: %s",
            esp_err_to_name(err)
        );

        xSemaphoreGive(watering_process_mutex);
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

    xSemaphoreGive(watering_process_mutex);

    return ESP_OK;
}

// =====================================================
// POWIADOMIENIA O ZMIANIE WILGOTNOŚCI
// =====================================================

static void watering_process_moisture_alerts(
    int moisture,
    const watering_config_t *config
)
{
    if (moisture < config->start_threshold &&
        !low_moisture_alert_active) {

        low_moisture_alert_active = true;

        watering_notify_low_moisture(
            moisture,
            config->start_threshold
        );
    }
    else if (moisture >= config->stop_threshold &&
             low_moisture_alert_active) {

        low_moisture_alert_active = false;

        watering_notify_moisture_recovered(
            moisture,
            config->stop_threshold
        );
    }
}

// =====================================================
// GŁÓWNA LOGIKA AUTOMATYCZNEGO PODLEWANIA
// =====================================================

void watering_process(int moisture)
{
    if (watering_process_mutex == NULL) {
        ESP_LOGE(TAG, "Watering module not initialized");
        return;
    }

    if (xSemaphoreTake(
            watering_process_mutex,
            portMAX_DELAY
        ) != pdTRUE) {

        ESP_LOGE(TAG, "Failed to acquire watering mutex");
        return;
    }

    watering_config_t config;
    watering_get_config(&config);

    watering_state_t current_state = watering_get_current_state();

    int64_t now = esp_timer_get_time();
    int64_t started_us = watering_get_state_started_time();

    // -------------------------------------------------
    // WALIDACJA ODCZYTU CZUJNIKA
    // -------------------------------------------------

    if (moisture < 0 || moisture > 100) {

        ESP_LOGW(
            TAG,
            "Invalid moisture reading: %d%% - automatic cycle paused",
            moisture
        );

        if (current_state == WATERING_STATE_WATERING) {

#if !WATERING_DRY_RUN
            if (pump_stop() != ESP_OK) {
                ESP_LOGE(
                    TAG,
                    "Failed to stop pump after invalid sensor reading"
                );

                xSemaphoreGive(watering_process_mutex);
                return;
            }
#endif

            watering_change_state(WATERING_STATE_IDLE);
        }

        xSemaphoreGive(watering_process_mutex);
        return;
    }

    // -------------------------------------------------
    // POWIADOMIENIA O WILGOTNOŚCI
    // -------------------------------------------------

    watering_process_moisture_alerts(moisture, &config);

    // -------------------------------------------------
    // AUTOMATYKA WYŁĄCZONA
    // -------------------------------------------------

    if (!config.enabled) {

        if (current_state == WATERING_STATE_WATERING &&
            !config.dry_run) {

            if (pump_stop() != ESP_OK) {

                ESP_LOGE(
                    TAG,
                    "Failed to stop pump after automatic watering was disabled"
                );

                xSemaphoreGive(watering_process_mutex);
                return;
            }
        }

        if (current_state != WATERING_STATE_IDLE) {

            ESP_LOGI(
                TAG,
                "Automatic watering disabled - cycle cancelled"
            );

            watering_change_state(WATERING_STATE_IDLE);
        }

        xSemaphoreGive(watering_process_mutex);
        return;
    }

    // -------------------------------------------------
    // MASZYNA STANÓW
    // -------------------------------------------------

    switch (current_state) {

        // ---------------------------------------------
        // IDLE
        // ---------------------------------------------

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

                    xSemaphoreGive(watering_process_mutex);
                    return;
                }
#endif

                watering_change_state(WATERING_STATE_WATERING);

                watering_notify_start(config.dry_run);
            }

            break;

        // ---------------------------------------------
        // WATERING
        // ---------------------------------------------

        case WATERING_STATE_WATERING:

            if (now - started_us >=
                (int64_t)WATERING_DURATION_MS * 1000) {

#if !WATERING_DRY_RUN
                if (pump_stop() != ESP_OK) {

                    ESP_LOGE(TAG, "Pump stop failed");

                    xSemaphoreGive(watering_process_mutex);
                    return;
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

        // ---------------------------------------------
        // SOAKING
        // ---------------------------------------------

        case WATERING_STATE_SOAKING:

            if (now - started_us >=
                (int64_t)WATERING_SOAKING_TIME_MS * 1000) {

                ESP_LOGI(
                    TAG,
                    "Soaking finished - starting cooldown"
                );

                watering_change_state(WATERING_STATE_COOLDOWN);
            }

            break;

        // ---------------------------------------------
        // COOLDOWN
        // ---------------------------------------------

        case WATERING_STATE_COOLDOWN:

            if (now - started_us >=
                (int64_t)WATERING_COOLDOWN_MS * 1000) {

                ESP_LOGI(
                    TAG,
                    "Cooldown finished - system ready"
                );

                watering_change_state(WATERING_STATE_IDLE);
            }

            break;

        default:

            ESP_LOGE(
                TAG,
                "Unknown watering state: %d - resetting to IDLE",
                current_state
            );

            watering_change_state(WATERING_STATE_IDLE);
            break;
    }

    xSemaphoreGive(watering_process_mutex);
}
