#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "esp_log.h"

#include "webserver.h"
#include "sensor.h"
#include "pump.h"
#include "wifi.h"
#include "history.h"
#include "watering.h"
#include "telegram.h"
#include "esp_wifi.h"
#include "esp_err.h"
#include <stdlib.h>

static const char *TAG = "SMART_PLANT";


static void telegram_test_task(void *pvParameters)
{
    wifi_ap_record_t ap_info;

    while (true) {

        // Czekamy na połączenie z zewnętrzną siecią Wi-Fi.
        if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) {

            // Dajemy chwilę na uzyskanie adresu IP.
            vTaskDelay(pdMS_TO_TICKS(3000));

            ESP_LOGI("TELEGRAM", "Trying to send test message");

            esp_err_t err = telegram_send_message(
                "Smart Plant: Telegram connection test successful!"
            );

            if (err == ESP_OK) {
                ESP_LOGI("TELEGRAM", "Test message delivered");
                break;
            }

            ESP_LOGW(
                "TELEGRAM",
                "Message sending failed. Retrying in 30 seconds"
            );

        } else {
            ESP_LOGI("TELEGRAM", "Waiting for external Wi-Fi connection");
        }

        vTaskDelay(pdMS_TO_TICKS(30000));
    }

    vTaskDelete(NULL);
}


void app_main(void)
{
    // Inicjalizacja pamięci NVS
    esp_err_t nvs_err = nvs_flash_init();

    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES ||
        nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {

        ESP_LOGW(TAG, "NVS partition needs to be erased");

        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }

    ESP_ERROR_CHECK(nvs_err);

    // Inicjalizacja historii pomiarów
    ESP_ERROR_CHECK(history_init());

    // Inicjalizacja czujnika
    ESP_ERROR_CHECK(sensor_init());

    // Inicjalizacja sterowania pompą
    ESP_ERROR_CHECK(pump_init());

    ESP_ERROR_CHECK(watering_init());

    // Uruchomienie Wi-Fi Access Point
    ESP_ERROR_CHECK(wifi_init());

    ESP_ERROR_CHECK(telegram_init());

    ESP_ERROR_CHECK(webserver_start());  

    BaseType_t task_result = xTaskCreate(
        telegram_test_task,
        "telegram_test",
        8192,
        NULL,
        4,
        NULL
    );

    if (task_result != pdPASS) {
        ESP_LOGE("TELEGRAM", "Failed to create Telegram test task");
    }    

    ESP_LOGI(TAG, "Smart Plant system started");

    while (1) {
        int percentage = 0;

        esp_err_t err = sensor_read_percentage(&percentage);

        if (err == ESP_OK) {
            history_add(percentage);

            history_persist_if_due(percentage);

            ESP_LOGI(TAG, "Soil moisture: %d%%", percentage);

            watering_process(percentage);
        } else {
            ESP_LOGE(TAG, "Sensor read failed");
        }

        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}