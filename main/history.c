
#include "history.h"

#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include <time.h>
#include <stdbool.h>

#include "esp_timer.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/portmacro.h"

#define HISTORY_NVS_NAMESPACE "plant_history"
#define HISTORY_SAVE_INTERVAL_US (60LL * 1000000LL)

typedef struct __attribute__((packed)) {
    int32_t moisture;
    int64_t timestamp;
} history_record_t;

typedef struct {
    uint32_t write_index;
    uint32_t count;
} history_metadata_t;

/* Historia bieżąca w RAM */
static int history_values[HISTORY_CAPACITY];
static int64_t history_timestamps[HISTORY_CAPACITY];

static size_t write_index = 0;
static size_t stored_count = 0;

/* Historia trwała odczytana z NVS */
static history_record_t persistent_history[HISTORY_CAPACITY];

static uint32_t persistent_write_index = 0;
static uint32_t persistent_count = 0;

static int64_t last_persist_us = 0;

static nvs_handle_t history_nvs_handle;
static bool history_initialized = false;

static portMUX_TYPE history_lock = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t persistent_mutex = NULL;

static const char *TAG = "HISTORY";

static bool get_valid_timestamp(int64_t *timestamp)
{
    time_t current_time = time(NULL);

    if (current_time < 1767225600) {
        return false;
    }

    *timestamp = (int64_t)current_time;
    return true;
}

static void make_record_key(char *key, size_t size, uint32_t index)
{
    snprintf(key, size, "r%02lu", (unsigned long)index);
}

esp_err_t history_init(void)
{
    ESP_LOGE(TAG, "history_init() started");
    persistent_mutex = xSemaphoreCreateMutex();

    if (persistent_mutex == NULL) {
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = nvs_open(
        HISTORY_NVS_NAMESPACE,
        NVS_READWRITE,
        &history_nvs_handle
    );

    if (err != ESP_OK) {
        return err;
    }

    history_metadata_t metadata = {0};
    size_t metadata_size = sizeof(metadata);

    err = nvs_get_blob(
        history_nvs_handle,
        "meta",
        &metadata,
        &metadata_size
    );

    if (err == ESP_ERR_NVS_NOT_FOUND) {
        persistent_write_index = 0;
        persistent_count = 0;
    } else if (err == ESP_OK &&
               metadata_size == sizeof(metadata) &&
               metadata.write_index < HISTORY_CAPACITY &&
               metadata.count <= HISTORY_CAPACITY) {

        persistent_write_index = metadata.write_index;
        persistent_count = metadata.count;
    } else {
        return err == ESP_OK ? ESP_ERR_INVALID_SIZE : err;
    }

    for (uint32_t i = 0; i < persistent_count; i++) {
        uint32_t index =
            (persistent_write_index + HISTORY_CAPACITY
             - persistent_count + i) % HISTORY_CAPACITY;

        char key[8];
        make_record_key(key, sizeof(key), index);

        history_record_t record;
        size_t record_size = sizeof(record);

        err = nvs_get_blob(
            history_nvs_handle,
            key,
            &record,
            &record_size
        );

        if (err != ESP_OK || record_size != sizeof(record)) {
            return err == ESP_OK ? ESP_ERR_INVALID_SIZE : err;
        }

        persistent_history[index] = record;
    }

    ESP_LOGI(
        TAG,
        "Loaded persistent history: %lu/%d records",
        (unsigned long)persistent_count,
        HISTORY_CAPACITY
    );
    ESP_LOGE(
        TAG,
        "Persistent history loaded: %lu records",
        (unsigned long)persistent_count
    );
    history_initialized = true;

    return ESP_OK;
}

void history_add(int percentage)
{
    int64_t timestamp = 0;
    get_valid_timestamp(&timestamp);

    portENTER_CRITICAL(&history_lock);

    history_values[write_index] = percentage;
    history_timestamps[write_index] = timestamp;

    write_index = (write_index + 1) % HISTORY_CAPACITY;

    if (stored_count < HISTORY_CAPACITY) {
        stored_count++;
    }

    portEXIT_CRITICAL(&history_lock);
}

void history_persist_if_due(int percentage)
{
    ESP_LOGI(TAG, "history_persist_if_due() called");

    if (!history_initialized) {
        return;
    }

    int64_t timestamp = 0;

    if (!get_valid_timestamp(&timestamp)) {
        ESP_LOGW(TAG, "Timestamp is not valid - waiting for time sync");
        return;
    }

    int64_t now_us = esp_timer_get_time();

    if (last_persist_us != 0 &&
        now_us - last_persist_us < HISTORY_SAVE_INTERVAL_US) {
        return;
    }

    history_record_t record = {
        .moisture = percentage,
        .timestamp = timestamp
    };

    xSemaphoreTake(persistent_mutex, portMAX_DELAY);

    uint32_t index = persistent_write_index;

    history_metadata_t metadata = {
        .write_index = (index + 1) % HISTORY_CAPACITY,
        .count = persistent_count < HISTORY_CAPACITY
            ? persistent_count + 1
            : HISTORY_CAPACITY
    };

    char key[8];
    make_record_key(key, sizeof(key), index);

    esp_err_t err = nvs_set_blob(
        history_nvs_handle,
        key,
        &record,
        sizeof(record)
    );

    if (err == ESP_OK) {
        err = nvs_set_blob(
            history_nvs_handle,
            "meta",
            &metadata,
            sizeof(metadata)
        );
    }

    if (err == ESP_OK) {
        err = nvs_commit(history_nvs_handle);
    }

    if (err == ESP_OK) {
        persistent_history[index] = record;
        persistent_write_index = metadata.write_index;
        persistent_count = metadata.count;
        last_persist_us = now_us;

        ESP_LOGI(
            TAG,
            "Saved record: moisture=%ld%%, timestamp=%lld, total=%lu/%d",
            (long)record.moisture,
            (long long)record.timestamp,
            (unsigned long)persistent_count,
            HISTORY_CAPACITY
        );
    } else {
        ESP_LOGE(TAG, "NVS save failed: %s", esp_err_to_name(err));
    }

    xSemaphoreGive(persistent_mutex);
}

size_t history_get(
    int *values,
    int64_t *timestamps,
    size_t max_count
)
{
    portENTER_CRITICAL(&history_lock);

    size_t count = stored_count;

    if (count > max_count) {
        count = max_count;
    }

    size_t start_index =
        (write_index + HISTORY_CAPACITY - count) % HISTORY_CAPACITY;

    for (size_t i = 0; i < count; i++) {
        size_t index = (start_index + i) % HISTORY_CAPACITY;

        values[i] = history_values[index];
        timestamps[i] = history_timestamps[index];
    }

    portEXIT_CRITICAL(&history_lock);

    return count;
}

size_t history_get_persistent(
    int *values,
    int64_t *timestamps,
    size_t max_count
)
{
    xSemaphoreTake(persistent_mutex, portMAX_DELAY);

    size_t count = persistent_count;

    if (count > max_count) {
        count = max_count;
    }

    size_t start_index =
        (persistent_write_index + HISTORY_CAPACITY - count)
        % HISTORY_CAPACITY;

    for (size_t i = 0; i < count; i++) {
        size_t index = (start_index + i) % HISTORY_CAPACITY;

        values[i] = persistent_history[index].moisture;
        timestamps[i] = persistent_history[index].timestamp;
    }

    xSemaphoreGive(persistent_mutex);

    return count;
}

esp_err_t history_clear(void)
{
    if (!history_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    xSemaphoreTake(persistent_mutex, portMAX_DELAY);

    esp_err_t err = ESP_OK;
    char key[8];

    // Usuwanie wszystkich zapisanych rekordów
    for (uint32_t i = 0; i < HISTORY_CAPACITY; i++) {
        make_record_key(key, sizeof(key), i);

        err = nvs_erase_key(history_nvs_handle, key);

        if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) {
            ESP_LOGE(TAG, "Failed to erase %s: %s",
                     key, esp_err_to_name(err));
            break;
        }
    }

    // Usunięcie metadanych
    if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) {
        err = nvs_erase_key(history_nvs_handle, "meta");

        if (err == ESP_ERR_NVS_NOT_FOUND) {
            err = ESP_OK;
        }
    }

    // Zapis zmian w pamięci NVS
    if (err == ESP_OK) {
        err = nvs_commit(history_nvs_handle);
    }

    if (err == ESP_OK) {
        persistent_write_index = 0;
        persistent_count = 0;
        last_persist_us = 0;

        memset(persistent_history, 0, sizeof(persistent_history));

        // Wyczyszczenie historii RAM
        portENTER_CRITICAL(&history_lock);

        memset(history_values, 0, sizeof(history_values));
        memset(history_timestamps, 0, sizeof(history_timestamps));

        write_index = 0;
        stored_count = 0;

        portEXIT_CRITICAL(&history_lock);

        ESP_LOGI(TAG, "Persistent history cleared successfully");
    } else {
        ESP_LOGE(TAG, "History clearing failed: %s",
                 esp_err_to_name(err));
    }

    xSemaphoreGive(persistent_mutex);

    return err;
}